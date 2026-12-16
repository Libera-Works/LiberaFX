// The shared effect world and the GDExtension entry point.
#include "LiberaFxGodotPlayer.h"
#include "LiberaFxGodotLibrary.h"
#include <godot_cpp/classes/project_settings.hpp>
#include "LiberaFxGodotLiveGame.h"
#include "LiberaFxGodotPreviewDiscovery.h"
#include "LiberaFxGodotGpuFieldReadback.h"
#include "LiberaFxGodotSceneDepth.h"
#include "LiberaFxGodotPostProcess.h"
#include "LiberaFxGodotFluid3D.h"
#include "LiberaFxGodotFluidPool.h"
#include "LiberaFxGodotGpuDetail.h"
#include "LiberaFxGodotSprites.h"
#include "LiberaFxGodotMetaballShaders.h"
#include "LiberaFxGodotRenderTargetLayers.h"
#include "LiberaFxGodotQuality.h"
#include "LiberaFxGodotThreads.h"

namespace liberafx::godot_adapter {

EffectWorldOptions LiberaSharedEffectWorld::worldOptions()
{
    auto options = EffectWorldOptions{};
    options.threads = godotThreads();
    return options;
}

bool LiberaSharedEffectWorld::queue(LiberaEffectPlayer& player, uint64_t generation, double time, double delta)
{
    if (pending_.size() == 1024) { return false; }
    if (!world_) {
        const auto result = EffectWorld::create(worldOptions(), world_);
        if (result != Result::Ok) { return false; }
    }
    const auto id = static_cast<uint64_t>(player.get_instance_id());
    for (const auto& pending : pending_) { if (pending.player == id) { return false; } }
    pending_.push_back({id, generation, time, delta, player.shared_revision()});
    return true;
}
void LiberaSharedEffectWorld::_process(double)
{
    // #153: automatic shrinking of grown pools (off unless the profile sets preparedPoolIdleTrimSeconds).
    (void)prepared.update();
    if (pending_.empty()) { return; }
    pending_.swap(ready_);
    auto count = std::size_t{};
    for (auto entry = std::size_t{}; entry < ready_.size(); ++entry) {
        const auto& next = ready_[entry];
        frameIndices_[entry] = SIZE_MAX;
        auto* player = godot::Object::cast_to<LiberaEffectPlayer>(godot::ObjectDB::get_instance(next.player));
        auto* host = player && player->is_inside_tree() ? player->shared_host(next.generation, next.revision) : nullptr;
        if (host) {
            if (count == 0) basis_ = player->coordinate_basis();
            else if (!mixedBasisWarned_ && !sameCoordinateBasis(basis_, player->coordinate_basis())) {
                // #162: Fields, queries and physics events of the world use the first effect's basis.
                mixedBasisWarned_ = true;
                godot::UtilityFunctions::push_warning("LIBERA FX: effects with different coordinate bases share one "
                    "world; its Fields and physics use the first effect's. Give them the same basis.");
            }
            frameIndices_[entry] = count; frames_[count++] = {host, next.time, next.delta};
        }
    }
    auto* firstPlayer = ready_.empty() ? nullptr : godot::Object::cast_to<LiberaEffectPlayer>(godot::ObjectDB::get_instance(ready_[0].player));
    updateSceneDepth(frames_.data(), count, firstPlayer && firstPlayer->is_inside_tree() ? firstPlayer->get_viewport() : nullptr);
    beforeBudget(firstPlayer); // #233
    const auto status = world_->advance(frames_.data(), count);
    physics_.clear();
    if (status == Result::Ok) {
        applyPhysicsEvents();
        reportDanglingReads(); // #203 stage C
        prepares_.clear();
        for (auto entry = std::size_t{}; entry < ready_.size(); ++entry) {
            const auto& next = ready_[entry];
            const auto index = frameIndices_[entry];
            auto* player = godot::Object::cast_to<LiberaEffectPlayer>(godot::ObjectDB::get_instance(next.player));
            auto* host = player && player->is_inside_tree() ? player->shared_host(next.generation, next.revision) : nullptr;
            if (host && index < count && frames_[index].host == host && frames_[index].result == Result::Ok)
                prepares_.push_back({player, next.generation});
        }
        prepareRender();
    }
    for (auto entry = std::size_t{}; entry < ready_.size(); ++entry) {
        const auto& next = ready_[entry];
        const auto index = frameIndices_[entry];
        auto* player = godot::Object::cast_to<LiberaEffectPlayer>(godot::ObjectDB::get_instance(next.player));
        auto* host = player && player->is_inside_tree() ? player->shared_host(next.generation, next.revision) : nullptr;
        // Event handlers may stop/free/restart another player after the join.
        if (host && index < count && frames_[index].host == host) {
            player->record_shared_frame(count, world_->stats());
            const auto result = status == Result::Ok ? frames_[index].result : host->advance(next.time, next.delta);
            player->apply_budget_visibility(host->budgetHidden()); // #233
            player->complete_shared(next.generation, next.time, result);
        }
    }
    ready_.clear();
}

// #256: the players' CPU sprite particles read at once on the game's threads (#251); then each completes on the main
// thread (events, then its render update draws from what was read). libera_fx/threads/prepare_render false reads them
// one player after another while each completes (the reference the thread provider smoke compares against).
void LiberaSharedEffectWorld::prepareRender()
{
    auto* settings = godot::ProjectSettings::get_singleton();
    if (prepares_.empty() || (settings && !static_cast<bool>(settings->get_setting("libera_fx/threads/prepare_render", true))))
    {
        prepares_.clear();
        return;
    }
    parallelFor(godotThreads(), static_cast<std::uint32_t>(prepares_.size()), [](void* context, std::uint32_t index) noexcept {
        const auto& item = (*static_cast<std::vector<Prepare>*>(context))[index];
        item.player->prepare_shared_render(item.generation);
    }, &prepares_);
    prepares_.clear();
}

int LiberaSharedEffectWorld::advance_now(const std::vector<LiberaEffectPlayer*>& players, double delta)
{
    if (!world_ && EffectWorld::create(worldOptions(), world_) != Result::Ok) { return static_cast<int>(Result::NotReady); }
    struct Entry { uint64_t player = 0, generation = 0, revision = 0; double time = 0; std::size_t frame = SIZE_MAX; };
    auto entries = std::vector<Entry>{};
    auto frames = std::vector<EffectFrame>{};
    auto alone = std::vector<uint64_t>{};
    entries.reserve(players.size()); frames.reserve(players.size());
    for (auto* player : players) {
        auto entry = Entry{static_cast<uint64_t>(player->get_instance_id())};
        auto input = Result::Ok;
        auto* host = player->begin_shared_step(delta, entry.generation, entry.revision, entry.time, input);
        if (input != Result::Ok) { return static_cast<int>(input); }
        if (!host || frames.size() == 1024) { alone.push_back(entry.player); continue; }
        if (frames.empty()) basis_ = player->coordinate_basis();
        else if (!mixedBasisWarned_ && !sameCoordinateBasis(basis_, player->coordinate_basis())) {
            mixedBasisWarned_ = true;
            godot::UtilityFunctions::push_warning("LIBERA FX: effects with different coordinate bases share one "
                "world; its Fields and physics use the first effect's. Give them the same basis.");
        }
        entry.frame = frames.size();
        frames.push_back({host, entry.time, delta});
        entries.push_back(entry);
    }
    updateSceneDepth(frames.data(), frames.size(), players.empty() || !players[0]->is_inside_tree() ? nullptr : players[0]->get_viewport());
    beforeBudget(players.empty() ? nullptr : players[0]); // #233
    const auto status = world_->advance(frames.data(), frames.size());
    physics_.clear();
    if (status == Result::Ok) {
        applyPhysicsEvents();
        reportDanglingReads(); // #203 stage C
        prepares_.clear();
        for (const auto& entry : entries) {
            auto* player = godot::Object::cast_to<LiberaEffectPlayer>(godot::ObjectDB::get_instance(entry.player));
            auto* host = player ? player->shared_host(entry.generation, entry.revision) : nullptr;
            if (host && frames[entry.frame].host == host && frames[entry.frame].result == Result::Ok)
                prepares_.push_back({player, entry.generation});
        }
        prepareRender();
    }
    auto first = 0;
    for (const auto& entry : entries) {
        // Event handlers may stop/free/restart another player after the join.
        auto* player = godot::Object::cast_to<LiberaEffectPlayer>(godot::ObjectDB::get_instance(entry.player));
        auto* host = player ? player->shared_host(entry.generation, entry.revision) : nullptr;
        if (!host || frames[entry.frame].host != host) { continue; }
        player->record_shared_frame(frames.size(), world_->stats());
        const auto result = status == Result::Ok ? frames[entry.frame].result : host->advance(entry.time, delta);
        player->apply_budget_visibility(host->budgetHidden()); // #233
        const auto completed = player->complete_shared(entry.generation, entry.time, result);
        if (first == 0) first = completed;
    }
    for (const auto id : alone) {
        auto* player = godot::Object::cast_to<LiberaEffectPlayer>(godot::ObjectDB::get_instance(id));
        const auto result = player ? player->advance(delta) : 0;
        if (first == 0) first = result;
    }
    return first;
}

void LiberaSharedEffectWorld::updateSceneDepth(const EffectFrame* frames, std::size_t count, godot::Viewport* viewport)
{
    auto uses = false;
    for (auto i = std::size_t{}; i < count && !uses; ++i) uses = frames[i].host->usesSceneDepth();
    setCpuSceneDepthWanted(uses && !sceneDepthTest_);
    if (!uses) {
        if (sceneDepthSet_) (void)world_->setSceneDepth({}, basis_);
        sceneDepthSet_ = false;
        return;
    }
    if (!sceneDepthTest_) {
        ensureSceneDepthCapture(viewport);
        if (!consumeCpuSceneDepth(sceneDepth_)) return;
    }
    auto image = SceneDepthImage{};
    std::copy_n(sceneDepth_.camera, 16, image.cameraTransform);
    image.p00 = sceneDepth_.p00;
    image.p11 = sceneDepth_.p11;
    image.width = static_cast<std::uint32_t>(sceneDepth_.width);
    image.height = static_cast<std::uint32_t>(sceneDepth_.height);
    image.depth = sceneDepth_.depth.data();
    sceneDepthSet_ = world_->setSceneDepth(image, basis_) == Result::Ok;
}

void LiberaSharedEffectWorld::set_scene_depth_for_test(const CpuSceneDepthImage& image)
{
    sceneDepth_ = image;
    sceneDepthTest_ = image.width > 0 && image.height > 0;
}

void initialize(godot::ModuleInitializationLevel level)
{
    if (level == godot::MODULE_INITIALIZATION_LEVEL_SCENE) {
        godot::ClassDB::register_internal_class<LiberaRenderScopeNode>();
        registerFluid2DClasses();
        registerFluid3DClasses();
        fluid_pool::registerClasses();
        godot::ClassDB::register_internal_class<LiberaSharedEffectWorld>();
        godot::ClassDB::register_class<LiberaEffectPlayer>();
        registerQualityClass();
        registerFieldNodes();
        registerPointSourceNodes();
        registerSceneDepthClasses();
        registerPostProcessClasses();
        registerGodotDebugPlayback();
        registerLiveGameClasses();
        godot::ClassDB::register_class<LiberaPreviewDiscovery>(); // #237 one-button connect
        registerLibraryClasses(); // #215/#244 soft Point Set libraries (.lfxpts)
        // #88: Project Settings > Libera Fx > Runtime > Topology Backend (read when an effect starts playing).
        if (auto* settings = godot::ProjectSettings::get_singleton())
        {
            if (!settings->has_setting(kLbTopologyBackendSetting)) settings->set_setting(kLbTopologyBackendSetting, 0);
            settings->set_initial_value(kLbTopologyBackendSetting, 0);
            auto info = godot::Dictionary{};
            info["name"] = kLbTopologyBackendSetting;
            info["type"] = godot::Variant::INT;
            info["hint"] = godot::PROPERTY_HINT_ENUM;
            info["hint_string"] = "Parent,ComputeOnly";
            settings->add_property_info(info);
        }
        registerThreadSettings(); // #251
    }
}

void uninitialize(godot::ModuleInitializationLevel level)
{
    // Cached built-in shaders must go while the RenderingServer still exists (not at DLL unload).
    if (level == godot::MODULE_INITIALIZATION_LEVEL_SCENE) {
        sprites::releaseShaders();
        gpu_runtime_detail::releaseSpriteShaders();
        metaball_shaders::releaseShaders();
        render_targets::shutdownLayers();
        fluid_pool::shutdown(); // idle fluid grids and the shared fluid pipelines (#123)
        unregisterLibraryLoader();
    }
}

}

extern "C" GDExtensionBool GDE_EXPORT liberafx_godot_init(
    GDExtensionInterfaceGetProcAddress getProcAddress, GDExtensionClassLibraryPtr library,
    GDExtensionInitialization* initialization)
{
    auto init = godot::GDExtensionBinding::InitObject(getProcAddress, library, initialization);
    init.register_initializer(liberafx::godot_adapter::initialize);
    init.register_terminator(liberafx::godot_adapter::uninitialize);
    init.set_minimum_library_initialization_level(godot::MODULE_INITIALIZATION_LEVEL_SCENE);
    return init.init();
}

