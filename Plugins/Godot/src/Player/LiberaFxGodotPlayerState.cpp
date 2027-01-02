// LiberaFxEffect as the game sees it (#290, docs/design/game-api.md): the package on the node, play / finish / stop,
// the states, the package's engine resources and libraries, and preparing it while the game loads.
#include "../Host/LiberaFxGodotEditor.h"
#include "LiberaFxGodotPlayer.h"
#include "LiberaFxGodotGlobals.h"
#include "LiberaFxGodotPostProcess.h"
#include "LiberaFxGodotRenderViews.h"
#include "LiberaFxGodotThreads.h"
#include "../Host/LiberaFxGodotGraphics.h"
#include "../Renderer/Sprite/LiberaFxGodotCpuSpriteBatches.h"
#include "LiberaFxGodotAssetOverride.h"
#include "LiberaFxGodotRandom.h"
#include "liberafx/engine/Live/LbLiveGame.h"
#include "liberafx/engine/Package/LbSpawnablePackage.h"
#include <algorithm>
#include <godot_cpp/classes/engine.hpp>
#include <godot_cpp/classes/resource.hpp>
#include <godot_cpp/variant/utility_functions.hpp>
#include <mutex>
#include <optional>
#include <utility>

namespace liberafx::godot_adapter {

void LiberaFxEffect::ready()
{
    set_process_internal(clipPreview_ || playing() || get_state() == STATE_LOADING);
    if (inEditor()) return;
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
    if (get_state() == STATE_IDLE && !active_) return;
    auto* world = LiberaSharedEffectWorld::existing(*this);
    if (world && !world->is_inside_tree()) { // the whole tree is ending
        ownerGone();
        return;
    }
    outOfTree_ = true;
    if (player_) static_cast<void>(player_->hold(true)); // it does not advance before it is back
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
    findAttachment();
    if (!outOfTree_) return;
    outOfTree_ = false;
    if (player_) static_cast<void>(player_->hold(false));
    publishOwnerHidden();
    // Left while the frame was being drawn, or taken to another tree, whose shared world does not know it.
    if (outOfTreeFrame_ != godot::Engine::get_singleton()->get_process_frames() ||
        outOfTreeOf_ != static_cast<std::uint64_t>(get_tree()->get_instance_id())) {
        ownerGone();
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
    ownerGone();
}

void LiberaFxEffect::ownerGone()
{
    clipOwnerLeaves(true); // a script may still end the effect itself
    player_.reset();
    dropPlayback();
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
        publishOwnerHidden();
        if (playback_ && playback_->gpu) playback_->gpu->showLights(is_inside_tree() && is_visible_in_tree());
        return;
    default: break;
    }
    if (what == NOTIFICATION_POST_ENTER_TREE && std::exchange(clipWaits_, false) && active_) beginClip();
    // Freed: everything goes while this node and its render nodes still exist.
    if (what != NOTIFICATION_PREDELETE) return;
    if (auto* globals = LiberaFxGlobals::get_singleton()) globals->profile.gone(static_cast<std::uint64_t>(get_instance_id()));
    ownerGone();
}

void LiberaFxEffect::set_package(const Ref<godot::Resource>& package)
{
    package_ = package;
    packageChanged_ = true;
    notify_property_list_changed(); // #424: its Input Properties
    update_configuration_warnings();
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
    return wrongThread("get_state") || !player_ ? STATE_IDLE : static_cast<State>(player_->state());
}

liberafx::Player& LiberaFxEffect::player()
{
    if (!player_) {
        player_ = std::make_unique<liberafx::Player>(LiberaFxGlobals::get_singleton()->stage(), static_cast<std::uint64_t>(get_instance_id()));
        player_->setHeard(~stageEventBit(StageEventKind::Instance));
    }
    return *player_;
}

int LiberaFxEffect::play()
{
    if (wrongThread("play") || LiberaFxRandom::asking()) return code(Result::Busy); // #416: a generator that plays would ask itself again
    if (!is_inside_tree()) return code(Result::NotReady);
    static_cast<void>(shared_world()); // its frame tells the end, also of a play that cannot begin
    auto needsHost = false;
    if (const auto result = player().play(needsHost); result != Result::Ok || !needsHost) {
        if (result == Result::Ok && playing()) set_process_internal(true); // a pause is over
        return code(result);
    }
    if (std::exchange(hiddenByEnd_, false)) set_visible(true);
    if (package_.is_valid()) chooseSeed(package_->get("package_bytes"), true);
    return startPackage();
}

int LiberaFxEffect::restart()
{
    if (wrongThread("restart") || LiberaFxRandom::asking()) return code(Result::Busy);
    if (!is_inside_tree()) return code(Result::NotReady);
    stop();
    return play();
}

int LiberaFxEffect::stopWith(const GameName& signal)
{
    if (wrongThread("stop")) return code(Result::Busy);
    if (get_state() == STATE_LOADING) gpuError_ = String{};
    if (!player_) return code(Result::Ok);
    if (playing()) tellLosses(*playing());
    const auto result = player_->stop(signal.id);
    if (!playing()) dropPlayback();
    return tickToItsEnd(result);
}

int LiberaFxEffect::finish(double seconds)
{
    if (wrongThread("finish")) return code(Result::Busy);
    if (get_state() == STATE_LOADING) return stop();
    return tickToItsEnd(player_ ? player_->finish(seconds) : Result::Ok);
}

int LiberaFxEffect::tickToItsEnd(Result result)
{
    if (playing() && playing()->rootFinished()) set_process_internal(true);
    return code(result);
}

void LiberaFxEffect::set_paused(bool on)
{
    if (wrongThread("set_paused") || !player_ || player_->setPaused(on) != Result::Ok) return;
    if (playing()) set_process_internal(clipPreview_ || !player_->paused() || playing()->rootFinished()); // Loading goes on; the effect then starts paused
}

void LiberaFxEffect::dropPlayback()
{
    if (playback_) ++playbackGeneration_;
    playback_.reset();
    waitedLibraries_ = Array{};
    waitedPackage_ = 0;
    withdrawPostProcessEntries(static_cast<std::uint64_t>(get_instance_id()));
    if (drawsViews_) render_views::setPlaying(static_cast<std::uint64_t>(get_instance_id()), 0); // #125
    drawsViews_ = false;
    set_process_internal(clipPreview_);
    sharedFrameEffects_ = sharedFrameWorkers_ = 0;
}

int LiberaFxEffect::failPlayer(Result why)
{
    if (player_) static_cast<void>(player_->fail(why, gpuError_.utf8().get_data()));
    if (gpuError_.is_empty()) gpuError_ = player_ ? String::utf8(player_->lastMessage().c_str()) : String(liberafx::host::resultName(why).c_str());
    dropPlayback();
    return code(why);
}

int LiberaFxEffect::play_package(const PackedByteArray& packageBytes)
{
    if (wrongThread("_play_package")) return code(Result::Busy);
    chooseSeed(packageBytes, false);
    if (!is_inside_tree()) return code(Result::InvalidArgument);
    // While something plays, the new one takes its place as a new play; that one goes on when the new package cannot play.
    if (!playing()) {
        auto needsHost = false;
        static_cast<void>(shared_world());
        if (const auto result = player().play(needsHost); result != Result::Ok) return code(result);
        if (std::exchange(hiddenByEnd_, false)) set_visible(true);
    }
    return startBytes(packageBytes);
}

// #416 (docs/design/game-seed.md §4): the order of the play() calls decides who gets which seed, not how long each one loads.
void LiberaFxEffect::chooseSeed(const PackedByteArray& packageBytes, bool inGame)
{
    playSeed_.reset();
    playTrulyRandom_.reset();
    playShared_.reset();
    if (overrideSeed_) {
        playSeed_ = seed_;
        return;
    }
    const auto played = playedPackage(packageBytes);
    auto setting = PackageSeedSource{};
    auto* random = LiberaFxRandom::get_singleton();
    if (!random || !readPackageSeedSource(played.bytes, played.count, setting)) return; // startPlayback says why
    if (setting.takesShared) {
        playShared_ = inGame && !inEditor() ? random->nextShared() : 0u;
        if (setting.source == SeedSource::Shared) playSeed_ = playShared_;
    }
    if (setting.takesTrulyRandom) playTrulyRandom_ = random->nextTrulyRandom();
    if (setting.source == SeedSource::TrulyRandom) playSeed_ = playTrulyRandom_;
}

int LiberaFxEffect::startBytes(const PackedByteArray& packageBytes)
{
    const auto result = startPlayback(packageBytes);
    return result == code(Result::Ok) || playing() ? result : failPlayer(static_cast<Result>(result));
}

int LiberaFxEffect::failPlay(Result result)
{
    failPlayer(result);
    godot::UtilityFunctions::push_error("LIBERA FX ", get_name(), " does not play: ",
        gpuError_);
    return code(result);
}

int LiberaFxEffect::startPackage()
{
    gpuError_ = String{};
    auto bytes = PackedByteArray{};
    if (const auto ready = packageBytes(bytes); ready != Result::Ok) {
        if (ready != Result::NotReady || gpuError_.is_empty()) return failPlay(ready);
        waitForLibraries();
        return code(Result::Ok);
    }
    bindPackageResources();
    const auto result = startBytes(bytes);
    return result == code(Result::Ok) ? result : failPlay(static_cast<Result>(result));
}

Result LiberaFxEffect::packageBytes(PackedByteArray& out)
{
    if (package_.is_valid()) out = package_->get("package_bytes");
    if (out.is_empty()) return Result::NotReady; // no package: Core has the words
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

Ref<godot::RefCounted> LiberaFxEffect::_read_at_load(const PackedByteArray& packageBytes)
{
    auto held = Ref<LiberaFxHeldPlan>{};
    held.instantiate();
    const auto nodes = host::projectNodes();
    const auto pictures = !withoutPicture();
    // A thread that loads resources has no other to give the work to: it reads here.
    held->atLoad = host::processEffectPlans().readAtLoad(packageBytes.ptr(), static_cast<std::size_t>(packageBytes.size()),
        {{}, true, pictures, false, pictures ? std::string_view(rendererId()) : std::string_view{}, nodes.descriptors, nodes.count}, godotThreads());
    return held;
}

void LiberaFxEffect::holdPlan(const std::shared_ptr<const liberafx::host::EffectPlan>& plan) const
{
    if (!package_.is_valid()) return;
    const auto before = Ref<LiberaFxHeldPlan>(package_->get("plan"));
    if (before.is_valid() && before->plan == plan) return;
    auto held = Ref<LiberaFxHeldPlan>{};
    held.instantiate();
    held->plan = plan;
    held->pools = host::PreparedPools::of(plan);
    package_->set("plan", held); // a resource without the property leaves it
}

void LiberaFxEffect::waitForLibraries()
{
    if (waitedPackage_ == 0)
        godot::UtilityFunctions::push_warning("LIBERA FX ", get_name(), " waits and starts once this is bound: ", gpuError_);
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
    options.capacity = static_cast<std::size_t>(std::max(0, capacity)); options.preparationWorkers = static_cast<std::size_t>(std::max(0, workers));
    options.host.topologyBackend = hostTopologyBackend();
    applyLimits(options.host);
    const auto played = playedPackage(bytes); // #141: warm what the next play will create
    auto plan = std::shared_ptr<const liberafx::host::EffectPlan>{}; // #394: read once, for the pool too
    auto problem = std::string{}; // the play says it
    if (const auto read = readPlan(bytes, played, plan, problem); read != Result::Ok) return code(read);
    holdPlan(plan); // and with it the pools
    auto& prepared = shared_world()->prepared;
    // #153: the profile caps how far pools grow (preparedHostPool) and what they hold (preparedPoolMemoryMiB).
    if (const auto* profile = LiberaFxGlobals::get_singleton()->profile.get()) prepared.applyProfile(*profile, limitTier());
    prepared.setThreads(godotThreads()); // #259: preparation, growth and freeing on the WorkerThreadPool
    const auto result = prepared.prepare(host::PreparedPools::of(plan), options);
    if (const auto* refusal = prepared.takeRefusal()) godot::UtilityFunctions::push_warning("LIBERA FX: ", get_name(), ": ", refusal);
    // One that no pool can keep, or has room for, starts from the plan too.
    if ((result == Result::Ok || result == Result::UnsupportedBinary || result == Result::InsufficientWork) && !withoutPicture())
    {
        // #304: the first play also makes the compute programs of the effect's GPU particles, and of its CPU sprites and
        // models (drawn through the GPU chain) and Procedural Textures; make them here, while the game loads.
        plan->readAhead(featureLevel(plan->package()), false);
        PackageGpuRenderer::prewarmPrograms(*plan, cpu_sprite_batches::enabled());
    }
    return code(result);
}

} // namespace liberafx::godot_adapter
