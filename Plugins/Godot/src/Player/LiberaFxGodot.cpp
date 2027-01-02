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
#include "LiberaFxGodotDevelopment.h"
#include "LiberaFxGodotSceneDepth.h"
#include "LiberaFxGodotPostProcess.h"
#include "LiberaFxGodotFakeLights.h"
#include "../Renderer/Project/LiberaFxGodotProjectDraws.h"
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

Result LiberaSharedEffectWorld::add(LiberaFxEffect& effect, double delta)
{
    if (!ensure_world()) return Result::Ok; // no memory: it goes on when there is some
    const auto result = LiberaFxGlobals::get_singleton()->stage()->add(*world_, *effect.player_, {delta, effect.get_time_scale(), 0, 0});
    if (result == Result::Ok) largestDelta_ = std::max(largestDelta_, delta);
    return result == Result::InvalidArgument ? result : Result::Ok;
}
LiberaSharedEffectWorld::~LiberaSharedEffectWorld()
{
    if (auto* globals = LiberaFxGlobals::get_singleton(); globals && world_) static_cast<void>(globals->stage()->forgetWorld(*world_));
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
    if (!ensure_world()) return;
    const auto any = largestDelta_ >= 0;
    // #125: a place that wakes this frame draws, and counts as a camera, from this frame on. Before the effects are collected: a
    // place takes the screen's size, and a handler of `resized` may stop, restart or free any effect.
    if (any) LiberaFxViewPlace::updateAll();
    // #562: the wind that effects left ages without them, in the time that effects have. A caller that steps effects itself
    // (_advance_together) has its own time.
    const auto worldDelta = any ? largestDelta_ : steppedByCaller_ || get_tree()->is_paused() ? 0.0 : delta;
    if (any) steppedByCaller_ = false;
    largestDelta_ = -1;
    const auto self = static_cast<std::uint64_t>(get_instance_id());
    auto* globals = LiberaFxGlobals::get_singleton();
    const auto stage = globals->stage();
    globals->listen();
    auto* items = static_cast<StageItem*>(nullptr);
    auto count = std::size_t{};
    if (stage->beginFrame(*world_, worldDelta, items, count) != Result::Ok) return;
    static_cast<void>(run(items, count, true));
    static_cast<void>(stage->endFrame());
    // #265: a batched draw that left (stopped, hidden, or by a handler just now) still changes its batch.
    if (godot::ObjectDB::get_instance(self) && cpu_sprite_batches::dirty(this)) cpu_sprite_batches::flush(this);
}

int LiberaSharedEffectWorld::advance_now(const std::vector<LiberaFxEffect*>& effects, double delta)
{
    if (!ensure_world()) { return static_cast<int>(Result::NotReady); }
    const auto plays = [](const LiberaFxEffect& effect) { return effect.is_playing() && effect.is_inside_tree(); };
    auto ids = std::vector<std::pair<uint64_t, bool>>{}; // and whether it plays
    for (const auto* effect : effects) ids.emplace_back(static_cast<uint64_t>(effect->get_instance_id()), plays(*effect));
    LiberaFxViewPlace::updateAll(); // #125, as in _process; its handlers may stop or free any of the effects
    auto refused = Result::Ok;
    auto players = std::vector<liberafx::Player*>{};
    for (const auto& [id, played] : ids) {
        auto* effect = LiberaFxEffect::of(id);
        if (!effect || (played && !plays(*effect))) continue; // no error of the caller
        const auto ready = !effect->playing() ? Result::NotReady
            : effect->playing()->supportsSharedExecution() ? Result::Ok : Result::Busy; // a debugger holds it
        if (ready == Result::Ok) players.push_back(effect->player_.get());
        else if (refused == Result::Ok) refused = ready;
    }
    if (!players.empty()) steppedByCaller_ = true;
    const auto self = static_cast<std::uint64_t>(get_instance_id());
    auto* globals = LiberaFxGlobals::get_singleton();
    const auto stage = globals->stage();
    globals->listen();
    auto* items = static_cast<StageItem*>(nullptr);
    auto count = std::size_t{};
    if (const auto begun = stage->beginStep(*world_, players.data(), players.size(), players.empty() ? 0 : delta, 0, items, count);
        begun != Result::Ok) return static_cast<int>(begun);
    const auto result = run(items, count, false);
    static_cast<void>(stage->endFrame());
    if (godot::ObjectDB::get_instance(self) && cpu_sprite_batches::dirty(this)) cpu_sprite_batches::flush(this);
    return refused != Result::Ok ? static_cast<int>(refused) : result;
}

int LiberaSharedEffectWorld::run(StageItem* items, std::size_t count, bool byFrame)
{
    auto* globals = LiberaFxGlobals::get_singleton();
    const auto stage = globals->stage();
    auto first = 0;
    const auto refuse = [&](const LiberaFxEffect& effect, int result) {
        if (first == 0) first = result;
        if (byFrame)
            godot::UtilityFunctions::push_error(String("Libera FX package advance failed: ") + String::num_int64(result) + ": " +
                (effect.get_gpu_error().is_empty() ? String::utf8(effect.player_->lastMessage().c_str()) : effect.get_gpu_error()));
    };
    auto* firstEffect = static_cast<LiberaFxEffect*>(nullptr);
    {
#ifdef LIBERAFX_GODOT_TEST_HOOKS
        auto inputSpan = SpanTimer{spanTimes().process};
#endif
        for (auto index = std::size_t{}; index < count; ++index) {
            auto* effect = LiberaFxEffect::of(items[index].user);
            if (!effect || effect->playing() != items[index].host) continue;
            if (items[index].host->stopped()) continue; // over since the last frame (a Force, a tag): it takes no inputs, and the advance ends the play
            if (const auto input = effect->updateCurrentCamera(*items[index].host); input != Result::Ok) {
                refuse(*effect, effect->failPlayer(input));
                continue;
            }
            if (!firstEffect) {
                firstEffect = effect;
                basis_ = effect->coordinate_basis();
            }
            else if (!mixedBasisWarned_ && !sameCoordinateBasis(basis_, effect->coordinate_basis())) {
                // #162: Fields, queries and physics events of the world use the first effect's basis.
                mixedBasisWarned_ = true;
                godot::UtilityFunctions::push_warning("LIBERA FX: effects with different coordinate bases share one "
                    "world; its Fields and physics use the first effect's. Give them the same basis.");
            }
        }
    }
    updateSceneDepth(items, count, firstEffect ? LiberaFxViewPlace::gameViewport(firstEffect->get_viewport()) : nullptr);
    if (beforeBudget(firstEffect)) // #233
        for (auto index = std::size_t{}; index < count; ++index)
            if (const auto* effect = LiberaFxEffect::of(items[index].user)) items[index].scene = sceneOf(*effect);
#ifdef LIBERAFX_GODOT_TEST_HOOKS
    if (count != 0) ++spanTimes().frames;
    auto worldSpan = std::optional<SpanTimer>(SpanTimer{spanTimes().world});
#endif
    const auto* scene = get_tree()->get_current_scene();
    world_->setScene(scene ? scene->get_instance_id() : 0);
    for (auto* source : shapes_) source->publish(*this);
    const auto status = stage->advance();
#ifdef LIBERAFX_GODOT_TEST_HOOKS
    worldSpan.reset();
    auto completeSpan = std::optional<SpanTimer>(SpanTimer{spanTimes().complete});
#endif
    physics_.clear();
    if (status != Result::Ok) {
        first = static_cast<int>(status);
        if (byFrame) godot::UtilityFunctions::push_error("LIBERA FX: the effects did not advance: ", first);
    }
    else if (count != 0) {
        applyPhysicsEvents(items, count);
        reportDanglingReads(); // #203 stage C
    }
    {
        // #265: the CPU sprites the effects draw join batches, built once after them (when collect ends).
        const auto collect = cpu_sprite_batches::Collect{this};
        // #278: the GPU systems that these effects step share their pools: one world scope records them
        // together (one dispatch per kernel and pool chunk) when it closes.
        gpu_runtime_detail::beginGpuWorldBatch();
        globals->applyScopes();
        for (auto index = std::size_t{}; index < count; ++index) {
            // Drawing calls the game too: SceneTree.node_added for the nodes of a scope, visibility_changed. So an effect further on
            // may be gone by now, or play anew; a step by hand is refused until the events are told, and the items stay.
            const auto& item = items[index];
            auto* effect = LiberaFxEffect::of(item.user);
            if (!effect || !effect->player_ || effect->player_->playNumber() != item.play) continue;
            if (!effect->playback_) { // it has failed in the first loop, or with its scopes, and has said so
                if (first == 0) first = static_cast<int>(effect->player_->lastResult());
                continue;
            }
            if (effect->playing() != item.host) {
                if (const auto ended = effect->endedInAdvance(*item.host, item.result); ended != 0) refuse(*effect, ended);
                continue;
            }
            if (item.result != Result::Ok) { // a debugger holds it
                if (first == 0) first = static_cast<int>(item.result);
                continue;
            }
            effect->record_shared_frame(count, world_->stats());
            effect->apply_budget_visibility(item.host->displayHidden()); // #233, #289
            if (const auto drawn = effect->drawFrame(); drawn != 0) refuse(*effect, drawn);
        }
        const auto batch = static_cast<int>(gpu_runtime_detail::endGpuWorldBatch());
        if (first == 0) first = batch;
        if (byFrame && batch != 0 && !stepsFailed_)
            godot::UtilityFunctions::push_error("LIBERA FX: a step of the GPU particles did not run: ", batch); // once, until one runs again
        stepsFailed_ = batch != 0;
    }
#ifdef LIBERAFX_GODOT_TEST_HOOKS
    completeSpan.reset();
#endif
    project_renderers::Card::callWaiting(); // #302: the project's code may free an effect, and this world too
    globals->tellEvents(); // this world may be gone after it
    return first;
}

void LiberaSharedEffectWorld::updateSceneDepth(const StageItem* items, std::size_t count, godot::Viewport* viewport)
{
    auto uses = false;
    for (auto i = std::size_t{}; i < count && !uses; ++i) uses = items[i].host->usesSceneDepth();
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
        project_renderers::registerClasses(); // #302
        registerDevelopmentClasses();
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
        project_renderers::Card::release();
        project_renderers::release();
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

