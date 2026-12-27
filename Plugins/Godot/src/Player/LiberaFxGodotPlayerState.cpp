// LiberaFxEffect as the game sees it (#290, docs/design/game-api.md): the package on the node, play / finish / stop,
// the states, the package's engine resources and libraries, and preparing it while the game loads.
#include "LiberaFxGodotPlayer.h"
#include "LiberaFxGodotPostProcess.h"
#include "LiberaFxGodotRenderViews.h"
#include "LiberaFxGodotThreads.h"
#include "../Host/LiberaFxGodotGraphics.h"
#include "../Renderer/Sprite/LiberaFxGodotCpuSpriteBatches.h"
#include "LiberaFxGodotAssetOverride.h"
#include "LiberaFxGodotRandom.h"
#include "liberafx/engine/Package/LbSpawnablePackage.h"
#include <godot_cpp/classes/engine.hpp>
#include <godot_cpp/classes/resource.hpp>
#include <mutex>
#include <optional>
#include <utility>

namespace liberafx::godot_adapter {

void LiberaFxEffect::ready()
{
    set_process_internal(clipPreview_ || (playback_ && !paused_) || state_ == STATE_LOADING);
    if (godot::Engine::get_singleton()->is_editor_hint()) return;
    if (active_) return beginClip();
    if (!autoplay_ || package_.is_null()) return;
    if (!static_cast<PackedByteArray>(package_->get("package_bytes")).is_empty()) play();
}

// reparent(), and remove_child() then add_child(), take the node out of the tree and put it back. The effect goes on when
// that happens within one frame (detect_reattach then reports the jump); the render nodes are children and follow.
void LiberaFxEffect::leavesTree()
{
    clipOwnerLeaves(false);
    clipShown_ = {};
    if (state_ == STATE_IDLE && !active_) return;
    auto* world = LiberaSharedEffectWorld::existing(*this);
    if (world && !world->is_inside_tree()) { // the whole tree is ending
        clipOwnerLeaves(true);
        endStates(GoneReason::OwnerGone);
        stop();
        return;
    }
    outOfTree_ = true;
    outOfTreeFrame_ = godot::Engine::get_singleton()->get_process_frames();
    outOfTreeOf_ = static_cast<std::uint64_t>(get_tree()->get_instance_id());
    if (outOfTreeCheck_) return;
    outOfTreeCheck_ = true;
    if (world) world->left_tree(*this);
    else callable_mp(this, &LiberaFxEffect::stopUnlessBack).call_deferred(false); // Loading or Failed before any play
}

void LiberaFxEffect::entersTree()
{
    findBoneAttachments();
    if (!outOfTree_) return;
    outOfTree_ = false;
    // Left while the frame was being drawn, or taken to another tree, whose shared world does not know it.
    if (outOfTreeFrame_ != godot::Engine::get_singleton()->get_process_frames() ||
        outOfTreeOf_ != static_cast<std::uint64_t>(get_tree()->get_instance_id())) {
        clipOwnerLeaves(true);
        endStates(GoneReason::OwnerGone);
        stop();
    }
}

// Deferred twice, so that an add_child the game has deferred itself comes first.
void LiberaFxEffect::stopUnlessBack(bool last)
{
    if (outOfTree_ && !last) {
        callable_mp(this, &LiberaFxEffect::stopUnlessBack).call_deferred(true);
        return;
    }
    outOfTreeCheck_ = false;
    if (!std::exchange(outOfTree_, false)) return;
    clipOwnerLeaves(true);
    endStates(GoneReason::OwnerGone);
    stop();
}

void LiberaFxEffect::_notification(int what)
{
    switch (what) {
    case NOTIFICATION_ENTER_TREE: entersTree(); return;
    case NOTIFICATION_READY: ready(); return;
    case NOTIFICATION_INTERNAL_PROCESS: process(get_process_delta_time()); return;
    case NOTIFICATION_EXIT_TREE:
        if (playback_ && playback_->gpu) playback_->gpu->showLights(false);
        leavesTree();
        return;
    case NOTIFICATION_VISIBILITY_CHANGED:
        if (playback_ && playback_->gpu) playback_->gpu->showLights(is_inside_tree() && is_visible_in_tree());
        return;
    default: break;
    }
    if (what == NOTIFICATION_POST_ENTER_TREE && std::exchange(clipWaits_, false) && active_) beginClip();
    // Freed: everything goes while this node and its render nodes still exist.
    if (what != NOTIFICATION_PREDELETE) return;
    clipOwnerLeaves(true);
    endStates(GoneReason::OwnerGone);
    if (state_ != STATE_IDLE) release(STATE_IDLE);
}

void LiberaFxEffect::set_package(const Ref<godot::Resource>& package)
{
    package_ = package;
    packageChanged_ = true;
    notify_property_list_changed(); // #424: its Input Properties
}

bool LiberaFxEffect::offMainThread(const char* call, std::set<std::string>& told)
{
    if (Thread::is_main_thread()) return false;
    static auto lock = std::mutex{};
    {
        const auto guard = std::lock_guard{lock};
        if (!told.insert(call).second) return true;
    }
    godot::UtilityFunctions::push_warning("LIBERA FX: ", call,
        "() was called from another thread and did nothing. Call it on the main thread, for example with call_deferred.");
    return true;
}

LiberaFxEffect::State LiberaFxEffect::get_state() const
{
    if (wrongThread("get_state")) return STATE_IDLE;
    if (!playback_ || !playback_->packageHost) return state_;
    // Finished only once its last Signals have arrived, with the advance that completes it.
    const auto& host = *playback_->packageHost;
    return host.rootEnding() || host.rootFinished() ? STATE_ENDING : STATE_PLAYING;
}

int LiberaFxEffect::play()
{
    if (wrongThread("play")) return code(Result::Busy);
    if (!is_inside_tree()) return code(Result::InvalidArgument);
    set_paused(false);
    if (playback_ || state_ == STATE_LOADING) return code(Result::Ok);
    openPlay();
    if (package_.is_valid()) chooseSeed(package_->get("package_bytes"), true);
    return startPackage();
}

int LiberaFxEffect::restart()
{
    if (wrongThread("restart")) return code(Result::Busy);
    if (!is_inside_tree()) return code(Result::InvalidArgument);
    stop();
    return play();
}

int LiberaFxEffect::stopWith(const GameName& signal)
{
    if (wrongThread("stop")) return code(Result::Busy);
    if (signal.id && state_ == STATE_FINISHED) return code(Result::Ok); // nobody is there to take it; the last values stay
    if (signal.id && playback_ && playback_->packageHost) {
        if (playback_->packageHost->rootFinished()) return code(Result::Ok); // Finished with the next advance
        if (dispatchingScriptAction_) return code(Result::Busy);
        auto outcome = StopOutcome::Killed;
        const auto result = playback_->packageHost->stopWithSignal(signal.id, outcome);
        if (result != Result::Ok) return code(result);
        if (outcome != StopOutcome::Killed) return code(Result::Ok); // the effect ends by itself
    }
    if (state_ == STATE_LOADING) gpuError_ = String{};
    release(STATE_IDLE);
    return code(Result::Ok);
}

int LiberaFxEffect::finish(double seconds)
{
    if (wrongThread("finish")) return code(Result::Busy);
    if (playback_ && playback_->packageHost) return code(playback_->packageHost->finish(seconds));
    return state_ == STATE_LOADING ? stop() : code(Result::Ok);
}

void LiberaFxEffect::set_paused(bool on)
{
    if (wrongThread("set_paused") || on == paused_ || (!playback_ && state_ != STATE_LOADING)) return;
    paused_ = on;
    // #290: the global Signals of the pause pass by unheard, also for an effect that advances on its own.
    if (!on && playback_ && playback_->packageHost) playback_->packageHost->skipGlobalSignals();
    if (playback_) set_process_internal(!on); // Loading goes on; the effect then starts paused
}

void LiberaFxEffect::release(State state, Result why)
{
    closePlay(state == STATE_FAILED ? REASON_FAILED : state == STATE_FINISHED ? REASON_ENDED : REASON_STOPPED, why);
    endStates(state == STATE_FAILED ? GoneReason::Failed : GoneReason::Stopped); // unless it is told already
    if (playback_) ++playbackGeneration_;
    // #290: a handler that stops the effect still reads the properties of its event.
    if (playback_ && playback_->packageHost && playback_->packageHost.get() == deliveringHost_)
        heldHost_ = std::move(playback_->packageHost);
    playback_.reset();
    pendingEvents_.clear();
    startStepPending_ = false;
    finishedHost_.reset();
    state_ = state;
    paused_ = false;
    waitedLibraries_ = Array{};
    withdrawPostProcessEntries(static_cast<std::uint64_t>(get_instance_id()));
    if (drawsViews_) render_views::setPlaying(static_cast<std::uint64_t>(get_instance_id()), 0); // #125
    drawsViews_ = false;
    set_process_internal(false);
    sharedFrameEffects_ = sharedFrameWorkers_ = 0;
}

int LiberaFxEffect::play_package(const PackedByteArray& packageBytes)
{
    if (wrongThread("_play_package")) return code(Result::Busy);
    chooseSeed(packageBytes, false);
    const auto replaces = playback_ != nullptr; // the play goes on when the new package cannot
    if (!replaces) openPlay();
    const auto result = startBytes(packageBytes);
    if (replaces && result == code(Result::Ok)) openPlay();
    return result;
}

// #416 (docs/design/game-seed.md §4): the order of the play() calls decides who gets which seed, not how long each one loads.
void LiberaFxEffect::chooseSeed(const PackedByteArray& packageBytes, bool inGame)
{
    playSeed_.reset();
    playTrulyRandom_.reset();
    if (overrideSeed_) {
        playSeed_ = seed_;
        return;
    }
    const auto played = playedPackage(packageBytes);
    auto setting = PackageSeedSource{};
    auto* random = LiberaFxRandom::get_singleton();
    if (!random || !readPackageSeedSource(played.bytes, played.count, setting)) return; // startPlayback says why
    if (setting.takesShared) {
        const auto shared = inGame && !godot::Engine::get_singleton()->is_editor_hint() ? random->nextShared() : 0u;
        if (setting.source == SeedSource::Shared) playSeed_ = shared;
    }
    if (setting.takesTrulyRandom) playTrulyRandom_ = random->nextTrulyRandom();
    if (setting.source == SeedSource::TrulyRandom) playSeed_ = playTrulyRandom_;
}

int LiberaFxEffect::startBytes(const PackedByteArray& packageBytes)
{
    const auto result = startPlayback(packageBytes);
    if (result != code(Result::Ok) && !playback_) release(STATE_FAILED, static_cast<Result>(result));
    return result;
}

int LiberaFxEffect::failPlay(Result result)
{
    release(STATE_FAILED, result);
    godot::UtilityFunctions::push_error("LIBERA FX ", get_name(), " does not play: ",
        gpuError_.is_empty() ? String("result ") + String::num_int64(code(result)) : gpuError_);
    return code(result);
}

int LiberaFxEffect::startPackage()
{
    gpuError_ = String{};
    const auto paused = paused_;
    auto bytes = PackedByteArray{};
    if (const auto ready = packageBytes(bytes); ready != Result::Ok) {
        if (ready != Result::NotReady) return failPlay(ready);
        waitForLibraries();
        return code(Result::Ok);
    }
    bindPackageResources();
    const auto result = startBytes(bytes);
    if (result != code(Result::Ok)) return failPlay(static_cast<Result>(result));
    if (paused) set_paused(true); // paused while it was loading
    return result;
}

Result LiberaFxEffect::packageBytes(PackedByteArray& out)
{
    if (package_.is_valid()) out = package_->get("package_bytes");
    if (out.is_empty()) {
        gpuError_ = "it has no package, or an empty one";
        return Result::InvalidArgument;
    }
    // #244: soft Point Set library slots read the package's soft_libraries.
    if (!package_->has_method("bound_package_bytes")) return Result::Ok;
    if (const auto waits = static_cast<String>(package_->call("unbound_library")); !waits.is_empty()) {
        gpuError_ = waits;
        return Result::NotReady;
    }
    out = package_->call("bound_package_bytes");
    if (!out.is_empty()) return Result::Ok;
    gpuError_ = package_->get("bind_error");
    return Result::InvalidArgument;
}

void LiberaFxEffect::holdPlan(const std::shared_ptr<const liberafx::host::EffectPlan>& plan)
{
    if (!package_.is_valid()) return;
    const auto before = Ref<LiberaFxHeldPlan>(package_->get("plan"));
    if (before.is_valid() && before->plan == plan) return;
    auto held = Ref<LiberaFxHeldPlan>{};
    held.instantiate();
    held->plan = plan;
    package_->set("plan", held); // a resource without the property leaves it
}

void LiberaFxEffect::waitForLibraries()
{
    if (state_ != STATE_LOADING)
        godot::UtilityFunctions::push_warning("LIBERA FX ", get_name(), " waits and starts once this is bound: ", gpuError_);
    finishedHost_.reset();
    state_ = STATE_LOADING;
    packageChanged_ = false;
    waitedPackage_ = package_->get_instance_id();
    waitedLibraries_ = static_cast<Array>(package_->get("soft_libraries")).duplicate();
    set_process_internal(true);
}

void LiberaFxEffect::pollLibraries()
{
    // Reading the slots parses the package: only when something it depends on is another one.
    if (!packageChanged_ && package_.is_valid() && static_cast<Array>(package_->get("soft_libraries")) == waitedLibraries_) return;
    // #416: another effect in its place does not play with the seed that play() chose for the first one.
    if (package_.is_valid() && package_->get_instance_id() != waitedPackage_) chooseSeed(package_->get("package_bytes"), true);
    startPackage();
}

void LiberaFxEffect::bindPackageResources()
{
    for (const auto& [kind, identity] : packageBindings_) {
        if (kind == host::EngineAssetKind::Model) meshBindings_.erase(identity);
        else if (kind == host::EngineAssetKind::Texture) textureBindings_.erase(identity);
        else materialBindings_.erase(identity);
    }
    packageBindings_.clear();
    // The first one of an identity stays: set_*_binding, the maps on the node, the package's overrides, what its import found and made (#357).
    const auto bind = [this](const Dictionary& entries, std::optional<host::EngineAssetKind> only) {
        const auto keys = entries.keys();
        for (auto index = std::int64_t{}; index < keys.size(); ++index) {
            const auto resource = Ref<godot::Resource>(entries[keys[index]]);
            const auto kind = Ref<Mesh>(resource).is_valid() ? host::EngineAssetKind::Model
                : Ref<Texture2D>(resource).is_valid() ? host::EngineAssetKind::Texture : host::EngineAssetKind::Material;
            if (resource.is_null() || (only && *only != kind)) continue;
            const auto identity = std::string(static_cast<String>(keys[index]).utf8().get_data());
            if (hasResourceBinding(kind, identity)) continue;
            bindResource(kind, identity, resource);
            if (hasResourceBinding(kind, identity)) packageBindings_.emplace(kind, identity);
        }
    };
    for (auto kind = 0u; kind < 3; ++kind) bind(bindingMaps_[kind], static_cast<host::EngineAssetKind>(kind));
    for (const auto* name : {"resource_overrides", "auto_resolved_resources", "texture_assets"})
        if (const auto entries = package_->get(name); entries.get_type() == godot::Variant::DICTIONARY) bind(entries, std::nullopt);
}

int LiberaFxEffect::prewarm(int capacity, int workers)
{
    if (wrongThread("prewarm")) return code(Result::Busy);
    if (!is_inside_tree()) return code(Result::InvalidArgument);
    const auto error = gpuError_;
    auto bytes = PackedByteArray{};
    const auto ready = packageBytes(bytes);
    if (ready != Result::Ok) return code(ready);
    gpuError_ = error;
    if (!playback_) bindPackageResources();
    return prewarmBytes(bytes, capacity, workers);
}

int LiberaFxEffect::prewarmBytes(const PackedByteArray& bytes, int capacity, int workers)
{
    if (capacity < 1 || capacity > 1024 || workers < 1 || workers > 16) { return code(Result::InvalidArgument); }
    auto options = SpawnableHostPoolOptions{};
    const auto registry = host::projectNodes();
    if (registry.policyCount && !registry.policies)
    {
        return code(Result::InvalidArgument);
    }
    options.registry = registry.descriptors;
    options.registryCount = registry.count;
    if (registry.policyCount)
    {
        options.host.customNodePolicies.assign(registry.policies, registry.policies + registry.policyCount);
    }
    options.capacity = static_cast<std::size_t>(capacity); options.preparationWorkers = static_cast<std::size_t>(workers);
    options.host.topologyBackend = hostTopologyBackend();
    applyLimits(options.host);
    const auto played = playedPackage(bytes); // #141: warm what the next play will create
    auto& prepared = shared_world()->prepared;
    if (runtimeProfile_) {
        // #153: the profile caps how far pools grow (preparedHostPool) and what they hold (preparedPoolMemoryMiB).
        prepared.applyProfile(*runtimeProfile_, effectiveQualityTier() >= 0 ? static_cast<liberafx::HostQualityTier>(effectiveQualityTier())
            : runtimeProfile_->defaultTier.value_or(liberafx::HostQualityTier::High));
    }
    prepared.setThreads(godotThreads()); // #259: preparation, growth and freeing on the WorkerThreadPool
    const auto result = prepared.prepare(played.bytes, played.count, options);
    if ((result == Result::Ok || result == Result::UnsupportedBinary) && !withoutPicture()) // one that no pool can keep starts from the plan too
    {
        // #304: the first play also makes the compute programs of the effect's GPU particles, and of its CPU sprites and
        // models (drawn through the GPU chain) and Procedural Textures; make them here, while the game loads.
        auto plan = std::shared_ptr<const liberafx::host::EffectPlan>{}; // #394
        if (liberafx::host::processEffectPlans().get(played.bytes, played.count, plan) == Result::Ok)
        {
            holdPlan(plan);
            plan->readAhead(featureLevel(plan->package()), false);
            PackageGpuRenderer::prewarmPrograms(*plan, textureBindings_);
            gpu_detail::prewarmCpuDrawPrograms(*plan, cpu_sprite_batches::enabled());
        }
    }
    return code(result);
}

} // namespace liberafx::godot_adapter
