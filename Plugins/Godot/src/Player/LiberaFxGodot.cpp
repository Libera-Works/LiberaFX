// The shared effect world and the GDExtension entry point.
#include <optional>
#include <utility>
#include "LiberaFxGodotGpuWorldBatch.h"
#include "LiberaFxGodotMaterialParameters.h"
#include "LiberaFxGodotSharedMaterials.h"
#include "LiberaFxGodotGpuPool.h"
#include "../Gpu/LiberaFxGodotProjectShader.h"
#include "../Gpu/LiberaFxGodotShaderCache.h"
#include "../Gpu/LiberaFxGodotComputeFiles.h"
#include "LiberaFxGodotPlayer.h"
#include "LiberaFxGodotGameIoEvent.h"
#include "../Host/LiberaFxGodotGraphics.h"
#include "LiberaFxGodotGlobals.h"
#include "LiberaFxGodotRandom.h"
#include "LiberaFxGodotViewPlace.h"
#include "LiberaFxGodotLibrary.h"
#include <godot_cpp/classes/engine.hpp>
#include <godot_cpp/classes/project_settings.hpp>
#include "LiberaFxGodotLiveGame.h"
#include "LiberaFxGodotPreviewDiscovery.h"
#include "LiberaFxGodotGpuFieldReadback.h"
#include "LiberaFxGodotSceneDepth.h"
#include "LiberaFxGodotPostProcess.h"
#include "LiberaFxGodotFakeLights.h"
#include "LiberaFxGodotFluid3D.h"
#include "LiberaFxGodotCpuSpriteBatches.h"
#include "LiberaFxGodotFluidPool.h"
#include "LiberaFxGodotGpuDetail.h"
#include "LiberaFxGodotSprites.h"
#include "../Renderer/LiberaFxGodotLodFadeMaterial.h"
#include "../Renderer/Decal/LiberaFxGodotDecalBox.h"
#include "LiberaFxGodotMetaballShaders.h"
#include "LiberaFxGodotRibbonMaterial.h"
#include "LiberaFxGodotRenderTargetLayers.h"
#include "LiberaFxGodotQuality.h"
#include "LiberaFxGodotWaterExtent.h"
#include "LiberaFxGodotThreads.h"

namespace liberafx::godot_adapter {

EffectWorldOptions LiberaSharedEffectWorld::worldOptions()
{
    auto options = EffectWorldOptions{};
    options.threads = godotThreads();
    return options;
}

bool LiberaSharedEffectWorld::ensure_world()
{
    if (world_) { return true; }
    if (EffectWorld::create(worldOptions(), world_) != Result::Ok) { return false; }
    return !globals_ || world_->setGlobalGameIo(globals_) == Result::Ok;
}

bool LiberaSharedEffectWorld::use_globals(const std::shared_ptr<GlobalGameIo>& globals)
{
    if (globals_ == globals) { return true; }
    globals_ = globals;
    return !world_ || world_->setGlobalGameIo(globals) == Result::Ok;
}

bool LiberaSharedEffectWorld::queue(LiberaFxEffect& player, uint64_t generation, double time, double delta)
{
    if (pending_.size() == 1024) { return false; }
    if (!ensure_world()) { return false; }
    // #256: once per pass, by the player's stamp (searching pending_ was O(n^2) with 1,000 players).
    if (player.shared_queued(this, queuePass_)) { return false; }
    player.mark_shared_queued(this, queuePass_);
    const auto id = static_cast<uint64_t>(player.get_instance_id());
    pending_.push_back({id, generation, time, delta, player.shared_revision()});
    return true;
}
LiberaSharedEffectWorld::~LiberaSharedEffectWorld()
{
    cpu_sprite_batches::release(this); // #265: its batches' instances and chains
}

void LiberaSharedEffectWorld::left_tree(LiberaFxEffect& player)
{
    leftTree_.push_back(static_cast<uint64_t>(player.get_instance_id()));
    // This node processes last: before that, a node that left in a physics step can still come back in _process.
    if (processedFrame_ == godot::Engine::get_singleton()->get_process_frames()) askLeftTree();
}

void LiberaSharedEffectWorld::askLeftTree()
{
    for (const auto id : std::exchange(leftTree_, {}))
        if (auto* player = godot::Object::cast_to<LiberaFxEffect>(godot::ObjectDB::get_instance(id)))
            callable_mp(player, &LiberaFxEffect::stopUnlessBack).call_deferred(false);
}

// The tree ends: nobody asks them any more.
void LiberaSharedEffectWorld::_exit_tree()
{
    for (const auto id : std::exchange(leftTree_, {}))
        if (auto* player = godot::Object::cast_to<LiberaFxEffect>(godot::ObjectDB::get_instance(id))) player->stopUnlessBack(true);
}

void LiberaSharedEffectWorld::_process(double delta)
{
    processedFrame_ = godot::Engine::get_singleton()->get_process_frames();
    askLeftTree();
    // #153: automatic shrinking of grown pools (off unless the profile sets preparedPoolIdleTrimSeconds).
    (void)prepared.update();
    gpu_runtime_detail::requestGpuPoolTrim(); // #278: emptied pool chunks go after their hold
    if (pending_.empty()) {
        // #265: a batched draw that left (stopped, hidden) still changes its batch.
        if (cpu_sprite_batches::dirty(this)) cpu_sprite_batches::flush(this);
        // #290: an effect that starts later does not hear what the game sent in this frame.
        if (world_ && globals_) world_->skipGlobalSignals();
        // #562: the wind that effects left ages without them, in the time that effects have. A caller that steps effects itself
        // (_advance_together) has its own time.
        if (world_ && !steppedByCaller_ && !get_tree()->is_paused()) (void)world_->passTime(delta);
        LiberaFxGlobals::get_singleton()->deliver(); // what effects sent that advanced on their own, or that are gone
        return;
    }
    pending_.swap(ready_);
    steppedByCaller_ = false;
    // #125: a place that wakes this frame draws, and counts as a camera, from this frame on. Before the hosts are collected: a
    // place takes the screen's size, and a handler of `resized` may stop, restart or free any effect.
    LiberaFxViewPlace::updateAll();
    queuePass_ = ++nextQueuePass_;
    auto count = std::size_t{};
    for (auto entry = std::size_t{}; entry < ready_.size(); ++entry) {
        auto& next = ready_[entry];
        frameIndices_[entry] = SIZE_MAX;
        auto* player = godot::Object::cast_to<LiberaFxEffect>(godot::ObjectDB::get_instance(next.player));
        // Paused after it was queued: this frame has not run, so the pause drops it.
        auto* host = player && !player->get_paused() && player->is_inside_tree() ? player->shared_host(next.generation, next.revision) : nullptr;
        if (host) {
#ifdef LIBERAFX_GODOT_TEST_HOOKS
            auto inputSpan = SpanTimer{spanTimes().process};
#endif
            next.input = player->updateCurrentCamera(*host);
        }
        if (host && next.input == Result::Ok) {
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
    auto* firstPlayer = ready_.empty() ? nullptr : godot::Object::cast_to<LiberaFxEffect>(godot::ObjectDB::get_instance(ready_[0].player));
    updateSceneDepth(frames_.data(), count, firstPlayer && firstPlayer->is_inside_tree()
        ? LiberaFxViewPlace::gameViewport(firstPlayer->get_viewport()) : nullptr);
    if (beforeBudget(firstPlayer)) // #233
        for (auto entry = std::size_t{}; entry < ready_.size(); ++entry)
            if (frameIndices_[entry] < count)
                if (auto* player = godot::Object::cast_to<LiberaFxEffect>(godot::ObjectDB::get_instance(ready_[entry].player)))
                    frames_[frameIndices_[entry]].scene = sceneOf(*player);
#ifdef LIBERAFX_GODOT_TEST_HOOKS
    ++spanTimes().frames;
    auto worldSpan = std::optional<SpanTimer>(SpanTimer{spanTimes().world});
#endif
    auto worldDelta = 0.0; // #290: the largest delta, until the engine's own frame delta is passed here.
    for (auto index = std::size_t{}; index < count; ++index)
        if (frames_[index].delta > worldDelta) { worldDelta = frames_[index].delta; }
    const auto status = world_->advance(frames_.data(), count, worldDelta);
#ifdef LIBERAFX_GODOT_TEST_HOOKS
    worldSpan.reset();
    auto completeSpan = SpanTimer{spanTimes().complete};
#endif
    physics_.clear();
    if (status == Result::Ok) {
        applyPhysicsEvents();
        reportDanglingReads(); // #203 stage C
    }
    // #265: the CPU sprites the completions draw join batches, built once after them (when collect ends).
    // One effect has nothing to batch with: it draws as with batching off, and pays nothing for it.
    auto collect = std::optional<cpu_sprite_batches::Collect>{};
    collect.emplace(this, ready_.size() > 1);
    // #278: the GPU systems these completions step share their pools across players: one world scope records them
    // together (one dispatch per kernel and pool chunk) when it closes.
    gpu_runtime_detail::beginGpuWorldBatch();
    for (auto entry = std::size_t{}; entry < ready_.size(); ++entry) {
        const auto& next = ready_[entry];
        const auto index = frameIndices_[entry];
        auto* player = godot::Object::cast_to<LiberaFxEffect>(godot::ObjectDB::get_instance(next.player));
        auto* host = player && player->is_inside_tree() ? player->shared_host(next.generation, next.revision) : nullptr;
        // Event handlers may stop/free/restart another player after the join.
        if (host && index < count && frames_[index].host == host) {
            player->record_shared_frame(count, world_->stats());
            const auto result = status == Result::Ok ? frames_[index].result : host->advance(next.time, next.delta);
            player->apply_budget_visibility(host->displayHidden()); // #233, #289
            player->complete_shared_frame(next.generation, next.time, result);
        }
        else if (host && next.input != Result::Ok) player->complete_shared_frame(next.generation, next.time, next.input);
    }
    (void)gpu_runtime_detail::endGpuWorldBatch();
    collect.reset();
    ready_.clear();
    LiberaFxGlobals::get_singleton()->deliver();
}

int LiberaSharedEffectWorld::advance_now(const std::vector<LiberaFxEffect*>& players, double delta)
{
    if (!ensure_world()) { return static_cast<int>(Result::NotReady); }
    struct Entry { uint64_t player = 0, generation = 0, revision = 0; double time = 0; std::size_t frame = SIZE_MAX; };
    auto entries = std::vector<Entry>{};
    auto frames = std::vector<EffectFrame>{};
    auto alone = std::vector<uint64_t>{};
    entries.reserve(players.size()); frames.reserve(players.size());
    auto ids = std::vector<std::pair<uint64_t, bool>>{}; // and whether it plays
    for (const auto* player : players) ids.emplace_back(static_cast<uint64_t>(player->get_instance_id()), player->is_playing());
    LiberaFxViewPlace::updateAll(); // #125, as in _process; its handlers may stop or free any of the players
    auto* firstPlayer = static_cast<LiberaFxEffect*>(nullptr);
    for (const auto& [id, played] : ids) {
        auto* player = godot::Object::cast_to<LiberaFxEffect>(godot::ObjectDB::get_instance(id));
        if (!player || (played && !player->is_playing())) continue; // no error of the caller
        if (!firstPlayer) firstPlayer = player;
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
    updateSceneDepth(frames.data(), frames.size(), !firstPlayer || !firstPlayer->is_inside_tree() ? nullptr
        : LiberaFxViewPlace::gameViewport(firstPlayer->get_viewport()));
    if (beforeBudget(firstPlayer)) // #233
        for (const auto& entry : entries)
            if (auto* player = godot::Object::cast_to<LiberaFxEffect>(godot::ObjectDB::get_instance(entry.player)))
                frames[entry.frame].scene = sceneOf(*player);
    steppedByCaller_ = true;
    const auto status = world_->advance(frames.data(), frames.size(), frames.empty() ? 0 : delta);
    physics_.clear();
    if (status == Result::Ok) {
        applyPhysicsEvents();
        reportDanglingReads(); // #203 stage C
    }
    auto first = 0;
    auto collect = std::optional<cpu_sprite_batches::Collect>{}; // #265, as _process
    collect.emplace(this, entries.size() > 1);
    gpu_runtime_detail::beginGpuWorldBatch(); // #278, as in _process
    for (const auto& entry : entries) {
        // Event handlers may stop/free/restart another player after the join.
        auto* player = godot::Object::cast_to<LiberaFxEffect>(godot::ObjectDB::get_instance(entry.player));
        auto* host = player ? player->shared_host(entry.generation, entry.revision) : nullptr;
        if (!host || frames[entry.frame].host != host) { continue; }
        player->record_shared_frame(frames.size(), world_->stats());
        const auto result = status == Result::Ok ? frames[entry.frame].result : host->advance(entry.time, delta);
        player->apply_budget_visibility(host->displayHidden()); // #233, #289
        const auto completed = player->complete_shared(entry.generation, entry.time, result);
        if (first == 0) first = completed;
    }
    if (const auto batch = static_cast<int>(gpu_runtime_detail::endGpuWorldBatch()); first == 0) first = batch;
    collect.reset();
    for (const auto id : alone) {
        auto* player = godot::Object::cast_to<LiberaFxEffect>(godot::ObjectDB::get_instance(id));
        const auto result = player ? player->advance(delta) : 0;
        if (first == 0) first = result;
    }
    LiberaFxGlobals::get_singleton()->deliver();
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
        if (withoutPicture()) return; // #390: no camera has a depth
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
        godot::ClassDB::register_internal_class<LiberaFxHeldPlan>(); // #394
        godot::ClassDB::register_class<LiberaFxGameIoEvent>(); // before the signals that carry it
        godot::ClassDB::register_class<LiberaFxEffect>();
        LiberaFxGlobals::initialize(); // #290
        LiberaFxRandom::initialize(); // #416
        godot::ClassDB::register_class<LiberaFxViewPlace>(); // #125
        registerGameTagClasses(); // #289
        registerQualityClass();
        registerFieldNodes();
        registerPointSourceNodes();
        registerSceneDepthClasses();
        registerPostProcessClasses();
        fake_lights::registerClasses(); // #150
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
            // #326: the interpreter with the shader functions of the project's node packs (read at the first GPU effect).
            if (!settings->has_setting(project_shader::kLbInterpreterSetting)) settings->set_setting(project_shader::kLbInterpreterSetting, "");
            settings->set_initial_value(project_shader::kLbInterpreterSetting, "");
            auto interpreter = godot::Dictionary{};
            interpreter["name"] = project_shader::kLbInterpreterSetting;
            interpreter["type"] = godot::Variant::STRING;
            interpreter["hint"] = godot::PROPERTY_HINT_FILE;
            interpreter["hint_string"] = "*.json";
            settings->add_property_info(interpreter);
        }
        registerThreadSettings(); // #251
        compute_files::registerSetting(); // #311
        material_parameters::initialize(); // #300
        water_extent::initialize(); // #470
    }
}

void uninitialize(godot::ModuleInitializationLevel level)
{
    // Cached built-in shaders must go while the RenderingServer still exists (not at DLL unload).
    if (level == godot::MODULE_INITIALIZATION_LEVEL_SCENE) {
        LiberaFxViewPlace::shutdown();
        material_parameters::release();
        water_extent::release();
        decal_box::release();
        sprites::releaseShaders();
        lod_fade_material::releaseShaders();
        shared_materials::release();
        gpu_runtime_detail::releaseSpriteShaders();
        gpu_detail::releaseTopologyShaders();
        gpu_detail::releaseLiveMeshes(); // #295
        metaball_shaders::releaseShaders();
        ribbon_material::releaseShaders();
        render_targets::shutdownLayers();
        shutdownPostProcess();
        fluid_pool::shutdown(); // idle fluid grids and the shared fluid pipelines (#123)
        gpu_runtime_detail::releaseGpuPools(); // #385: chunks still waiting out their hold
        releaseSceneDepth();
        releaseSharedCompute(); // #304: the compute programs every player shares, after everything that bound them
        unregisterLibraryLoader();
        LiberaFxRandom::uninitialize();
        LiberaFxGlobals::uninitialize();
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
    init.register_startup_callback([]() {
        liberafx::godot_adapter::material_parameters::initialize();
        liberafx::godot_adapter::water_extent::initialize(); // #470
    }); // #300: the server is there now
    init.set_minimum_library_initialization_level(godot::MODULE_INITIALIZATION_LEVEL_SCENE);
    return init.init();
}

