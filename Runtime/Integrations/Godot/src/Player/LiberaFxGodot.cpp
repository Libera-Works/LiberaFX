// The shared effect world and the GDExtension entry point.
#include "LiberaFxGodotPlayer.h"
#include <godot_cpp/classes/project_settings.hpp>
#include "LiberaFxGodotLiveGame.h"
#include "LiberaFxGodotGpuFieldReadback.h"
#include "LiberaFxGodotSceneDepth.h"
#include "LiberaFxGodotPostProcess.h"
#include "LiberaFxGodotFluid3D.h"
#include "LiberaFxGodotFluidPool.h"
#include "LiberaFxGodotGpuDetail.h"
#include "LiberaFxGodotSprites.h"
#include "LiberaFxGodotMetaballShaders.h"
#include "LiberaFxGodotRenderTargetLayers.h"

namespace liberafx::godot_adapter {

bool LiberaSharedEffectWorld::queue(LiberaEffectPlayer& player, uint64_t generation, double time, double delta)
{
    if (pending_.size() == 1024) { return false; }
    if (!world_) {
        const auto result = EffectWorld::create({}, world_);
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
    const auto status = world_->advance(frames_.data(), count);
    physics_.clear();
    if (status == Result::Ok) applyPhysicsEvents();
    for (auto entry = std::size_t{}; entry < ready_.size(); ++entry) {
        const auto& next = ready_[entry];
        const auto index = frameIndices_[entry];
        auto* player = godot::Object::cast_to<LiberaEffectPlayer>(godot::ObjectDB::get_instance(next.player));
        auto* host = player && player->is_inside_tree() ? player->shared_host(next.generation, next.revision) : nullptr;
        // Event handlers may stop/free/restart another player after the join.
        if (host && index < count && frames_[index].host == host) {
            player->record_shared_frame(count, world_->stats().lastExecutingLanes);
            const auto result = status == Result::Ok ? frames_[index].result : host->advance(next.time, next.delta);
            player->complete_shared(next.generation, next.time, result);
        }
    }
    ready_.clear();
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
        registerFieldNodes();
        registerSceneDepthClasses();
        registerPostProcessClasses();
        registerGodotDebugPlayback();
        registerLiveGameClasses();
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

