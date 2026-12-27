// LiberaFxEffect playback: package play/advance/stop, the shared frame, time, camera and statistics.
#include "LiberaFxGodotPlayer.h"
#include "LiberaFxGodotGlobals.h"
#include "../Host/LiberaFxGodotGraphics.h"
#include "LiberaFxGodotQuality.h"
#include "LiberaFxGodotThreads.h"
#include "LiberaFxGodotRenderViews.h"
#include "LiberaFxGodotViewPlace.h"
#include "../Renderer/LiberaFxGodotDrawOrder.h"
#include "LiberaFxGodotPostProcess.h"
#include "LiberaFxGodotRenderTarget.h"
#include "LiberaFxGodotFluidPool.h"
#include "../Gpu/LiberaFxGodotGpuMaterialParameters.h"
#include "../Gpu/LiberaFxGodotProjectShader.h"
#include "../Renderer/LiberaFxGodotMaterialParameters.h"
#include "../Renderer/LiberaFxGodotSharedMaterials.h"
#include "../Renderer/Sprite/LiberaFxGodotCpuSpriteBatches.h"
#include "LiberaFxGodotAssetOverride.h"
#include "liberafx/engine/Host/LbEffectPlan.h"
#include "liberafx/engine/Live/LbLiveGame.h"
#include "liberafx/engine/Math/LbMathDeterminism.h"
#include "liberafx/engine/Package/LbLibraries.h"
#include "LiberaFxGodotLibrary.h"
#include <godot_cpp/classes/file_access.hpp>
#include <godot_cpp/classes/project_settings.hpp>
#include <godot_cpp/templates/hash_set.hpp>
#include <godot_cpp/variant/utility_functions.hpp>
#include <optional>

namespace liberafx::godot_adapter {

int LiberaFxEffect::set_time_scale(double ratio)
{
    if (wrongThread("set_time_scale")) return code(Result::Busy);
    if (!std::isfinite(ratio) || ratio < 0 || ratio > 1000000) return code(Result::InvalidArgument);
    if (playback_ && playback_->packageHost) {
        const auto result = playback_->packageHost->setTimeScale(ratio);
        if (result != Result::Ok) return code(result);
    }
    timeScale_ = ratio;
    return code(Result::Ok);
}

int LiberaFxEffect::set_render_interpolation(bool on)
{
    if (wrongThread("set_render_interpolation")) return code(Result::Busy);
    if (playback_ && playback_->packageHost) {
        const auto result = playback_->packageHost->setRenderInterpolation(on);
        if (result != Result::Ok) return code(result);
    }
    renderInterpolation_ = on;
    return code(Result::Ok);
}

double LiberaFxEffect::get_render_blend() const
{
    return Thread::is_main_thread() && playback_ && playback_->packageHost ? playback_->packageHost->renderBlend() : 1.0;
}

int LiberaFxEffect::set_seed(std::int64_t seed)
{
    if (wrongThread("set_seed")) return code(Result::Busy);
    if (seed < 0 || seed > 0xffffffffll) return code(Result::InvalidArgument);
    if (playback_ && playback_->packageHost) {
        const auto result = playback_->packageHost->setSeed(static_cast<std::uint32_t>(seed));
        if (result != Result::Ok) return code(result);
        if (playback_->gpu) playback_->gpu->useSeeds(*playback_->packageHost);
    }
    seed_ = static_cast<std::uint32_t>(seed);
    if (state_ == STATE_LOADING) {
        playSeed_ = seed_;
        playTrulyRandom_.reset();
    }
    set_override_seed(true);
    return code(Result::Ok);
}

void LiberaFxEffect::set_override_seed(bool on)
{
    if (overrideSeed_ == on) return;
    overrideSeed_ = on;
    notify_property_list_changed();
}

// The number of an override that is off is neither edited nor saved: set_seed turns the override on, also when a scene loads.
void LiberaFxEffect::_validate_property(godot::PropertyInfo& property) const
{
    if (property.name == godot::StringName("seed") && !overrideSeed_) property.usage = godot::PROPERTY_USAGE_EDITOR | godot::PROPERTY_USAGE_READ_ONLY;
}

std::int64_t LiberaFxEffect::get_instance_seed() const
{
    return playback_ && playback_->packageHost ? playback_->packageHost->instanceSeed() : state_ == STATE_IDLE && overrideSeed_ ? seed_ : playSeed_.value_or(0);
}

double LiberaFxEffect::get_effect_time() const
{
    const auto* host = valueHost();
    return host ? host->timeSnapshot().effectTime : 0.0;
}

int LiberaFxEffect::set_coordinate_basis(int axisX, int axisY, int axisZ, double unitsPerMetre)
{
    if (wrongThread("set_coordinate_basis")) return code(Result::Busy);
    if (playback_) return code(Result::Busy);
    const auto basis = CoordinateBasis{{axisX, axisY, axisZ}, unitsPerMetre};
    if (!validCoordinateBasis(basis)) return code(Result::InvalidArgument);
    coordinateBasis_ = basis;
    return code(Result::Ok);
}

PackedFloat64Array LiberaFxEffect::convert_coordinates(const PackedFloat64Array& values, int kind, bool toHost) const
{
    if (kind < 0 || !validSpatialWidth(static_cast<SpatialValueKind>(kind), static_cast<std::size_t>(values.size()))) return {};
    auto source = std::array<double, 16>{}, destination = std::array<double, 16>{};
    for (auto i = 0; i < values.size(); i++) source[i] = values[i];
    if (convertCoordinates(coordinateBasis_, static_cast<SpatialValueKind>(kind), toHost,
        source.data(), static_cast<std::size_t>(values.size()), destination.data()) != Result::Ok) return {};
    auto result = PackedFloat64Array{}; result.resize(values.size());
    for (auto i = 0; i < values.size(); i++) result.set(i, destination[i]);
    return result;
}

// #390: without a picture, what the CPU side of an effect reads from the GPU stays empty. A server plays the same effect again
// and again: each package is told of once.
static void warnOfEmptyValues(const SpawnableHost& host, const String& path, const String& name)
{
    if (!withoutPicture()) return;
    static auto told = godot::HashSet<String>{};
    const auto& effect = path.is_empty() ? name : path;
    if (told.has(effect)) return;
    told.insert(effect);
    if (const auto warning = host.noGraphicsWarning(); !warning.empty())
        godot::UtilityFunctions::push_warning("LIBERA FX: ", effect, ": ", String::utf8(warning.c_str()));
}

// #391: says which renderer draws, so that Core knows what is off at its Feature Level. A renderer that the package does not
// know is told of once for each package. A run without a picture has no renderer.
static auto reportRenderer(SpawnableHost& host, const String& path, const String& name) -> Result
{
    if (withoutPicture() || rendererId().empty()) return Result::Ok;
    if (const auto result = host.setRenderer(rendererId()); result != Result::Ok) return result;
    if (const auto warning = host.rendererWarning(); !warning.empty()) {
        static auto told = godot::HashSet<String>{};
        const auto& effect = path.is_empty() ? name : path;
        if (!told.has(effect)) {
            told.insert(effect);
            godot::UtilityFunctions::push_warning("LIBERA FX: ", effect, ": ", String::utf8(warning.c_str()));
        }
    }
    return Result::Ok;
}

String LiberaFxEffect::renderer_id()
{
    return String::utf8(rendererId().c_str());
}

int LiberaFxEffect::startPlayback(const PackedByteArray& packageBytes)
{
    failureReport_.clear(); // #445: of the play before
    // A refusal always says why: the step that failed, where the step itself gives no reason.
    const auto refused = [this](Result result, const char* step) {
        if (gpuError_.is_empty()) gpuError_ = String(step) + " (" + liberafx::host::resultName(result).c_str() + ")";
        return code(result);
    };
    if (!is_inside_tree()) {
        return code(Result::InvalidArgument);
    }

    gpuError_ = String{};

    // #141: a new host plays the asset's transferred package if the editor sent one (debug builds). Running
    // playbacks keep theirs; this one holds the override while it plays.
    const auto played = playedPackage(packageBytes);
    auto plan = std::shared_ptr<const liberafx::host::EffectPlan>{}; // #394
    auto result = liberafx::host::processEffectPlans().get(played.bytes, played.count, plan);
    if (result != Result::Ok) return refused(result, "The package cannot be read");
    holdPlan(plan);
    const auto& package = plan->package();
    // #215/#244: an effect with soft Point Set libraries starts once the libraries its slots name are loaded
    // (play() binds the package's soft_libraries; _play_package bytes are played as given).
    if (liberafx::missingLibraries(package) != 0) {
        gpuError_ = "The effect reads soft Point Set libraries that are not loaded:";
        for (const auto& slot : package.softLibraries)
            if (!liberafx::libraryRegistered(slot))
                gpuError_ += String(" ") + librarySlotLabel(slot) + ";";
        gpuError_ += " bind their .lfxpts in the effect's soft_libraries (or import its .lfxbundle).";
        return code(Result::NotReady);
    }
    reportPackageDependencies(package, played.bytes, played.count);
    if (played.assetOverride) {
        bindTransferredResources(*this, played);
        LiberaAssetOverrideMarker::ensure(*this);
    }
    if (runtimeProfile_) {
        // #123: the profile's fluidMemoryMiB caps the process-wide fluid grid pool (live + idle).
        const auto tier = effectiveQualityTier() >= 0 ? static_cast<liberafx::HostQualityTier>(effectiveQualityTier())
            : liberafx::HostQualityTier::High;
        if (const auto mebibytes = runtimeProfile_->limit(liberafx::profile::Limit::FluidMemoryMiB, tier))
            fluid_pool::setCapacity(*mebibytes * 1024 * 1024);
    }
    auto candidate = std::make_unique<Playback>();
    candidate->assetOverride = played.assetOverride;
    auto views = std::optional<draw_order::ScopedViews>{};
    views.emplace(placeView_); // #125
    result = PackageGpuRenderer::create(*plan, textureBindings_, candidate->gpu, gpuError_,
        [this](const draw::Model& model, godot::Ref<godot::Mesh>& mesh, godot::Ref<godot::Material>& material, std::vector<GpuModelInput>& inputs) {
            return PackageRenderRenderer::prepareModelMesh(model, meshBindings_, textureBindings_, materialBindings_, mesh,
                material, inputs);
        },
        [this](const sprites::MaterialSource& renderer, sprites::MaterialChoice& choice) {
            return PackageRenderRenderer::prepareSpriteMaterial(renderer, textureBindings_, materialBindings_, choice);
        }, String(get_name()).utf8().get_data());
    if (result == Result::Ok) {
        result = PackageRenderRenderer::create(*plan, meshBindings_, textureBindings_, materialBindings_,
            candidate->renderer, gpuError_, candidate->gpu.get());
    }
    if (result != Result::Ok) return refused(result, "What the effect draws cannot be prepared: is a mesh, texture or material of the package not bound?");
    if (candidate->gpu)
        for (const auto& pack : candidate->gpu->nodePacks()) project_shader::note(pack, get_name()); // #326
    const auto viewLayers = views->layers;
    views.reset();
    auto options = SpawnableHostOptions{};
    applyLimits(options);
    options.topologyBackend = hostTopologyBackend();
    options.threads = godotThreads(); // #251: large systems' lanes on the WorkerThreadPool
    const auto projectNodes = liberafx::host::projectNodes();
    if (projectNodes.policyCount && !projectNodes.policies) return refused(Result::InvalidArgument, "The project's nodes cannot be read");
    if (projectNodes.policyCount)
    {
        options.customNodePolicies.assign(projectNodes.policies, projectNodes.policies + projectNodes.policyCount);
    }
    candidate->package = packageBytes;
    candidate->plan = plan;
    // Starting another valid package discards the previous terminal queue.
    // Return its lease before acquiring, including when every pool slot was
    // retained by completed event-producing playbacks.
    finishedHost_.reset();
    result = shared_world()->prepared.acquireCompatible(
        played.bytes, played.count, options, candidate->packageHost,
        projectNodes.descriptors, projectNodes.count);
    if (result == Result::NotReady) {
        auto ordinary = std::unique_ptr<SpawnableHost>{};
        result = SpawnableHost::create(plan, options, projectNodes.descriptors, projectNodes.count, ordinary);
        if (result == Result::Ok) { candidate->packageHost.reset(ordinary.release()); }
    }
    if (result != Result::Ok) return refused(result, result == Result::UnsupportedBinary
        ? "The effect was exported by another version of LIBERA FX. Export it again" : result == Result::InvalidBinary
        ? "The effect cannot be made from its package. If another version of LIBERA FX exported it, export it again" : "The effect cannot be made from its package");
    warnOfEmptyValues(*candidate->packageHost, package_.is_valid() ? package_->get_path() : String{}, get_name());
    if (result == Result::Ok) result = candidate->packageHost->setCoordinateBasis(coordinateBasis_);
    if (result == Result::Ok) result = reportRenderer(*candidate->packageHost, package_.is_valid() ? package_->get_path() : String{}, get_name());
    if (result == Result::Ok) result = candidate->packageHost->setTimeScale(timeScale_);
    if (result == Result::Ok) result = candidate->packageHost->setRenderInterpolation(renderInterpolation_); // #250
    // #257: a prepared host keeps its pool's options; the profile's signalValuesPerFrame applies to it too.
    if (result == Result::Ok) result = candidate->packageHost->setValuedSignalFiringsPerFrame(options.valuedSignalFiringsPerFrame);
    if (result == Result::Ok && playSeed_) result = candidate->packageHost->setSeed(*playSeed_); // #213: before the first advance
    if (result == Result::Ok && playTrulyRandom_) result = candidate->packageHost->setTrulyRandomSeed(*playTrulyRandom_);
    if (result == Result::Ok) result = applyGameTags(*candidate->packageHost); // #289
    if (result == Result::Ok && candidate->gpu) candidate->gpu->useSeeds(*candidate->packageHost);
    if (result == Result::Ok && hasEffectOrigin_) {
        // NotReady: the effect reads no Owner Matrix and keeps O at the world origin.
        const auto placed = candidate->packageHost->setOrigin(effectOrigin_);
        if (placed != Result::NotReady) result = placed;
    }
    if (result == Result::Ok) applyInitialProperties(*candidate->packageHost); // #424
    if (result == Result::Ok) applyGameValues(*candidate->packageHost, played.bytes, played.count);
    if (result == Result::Ok) applyPlaceSize(*candidate->packageHost); // #125: the first step already reads it
    if (result == Result::Ok) result = supplyPointSetMeshes(*candidate->packageHost);
    if (result == Result::Ok) {
        resetDiscontinuity(); // #128: a new playback starts without reports; its first frame primes detection
        result = updateCurrentCamera(*candidate->packageHost);
    }
    if (result == Result::Ok) {
        result = candidate->renderer->attach(*this, coordinateBasis_);
        if (result == Result::Ok) candidate->renderer->reportMissingRenderers(*candidate->packageHost, get_name()); // #302
    }
    if (result == Result::Ok && candidate->gpu) {
        result = candidate->gpu->attach(*this, gpuError_);
    }
    if (result == Result::Ok) {
        if (candidate->gpu && candidate->gpu->leftOut() && !withoutPicture()) warnLeftOut(packageBytes);
        ++playbackGeneration_;
        deliveringHost_ = nullptr; // an event of the play before has nothing to read any more
        heldHost_.reset();
        endStates(GoneReason::Stopped); // #352: the play it replaces
        playback_ = std::move(candidate);
        if (auto* globals = LiberaFxGlobals::get_singleton()) {
            globals->join(*this, *playback_->packageHost, shared_world()); // #290
            globals->joinStates(*this, *playback_->packageHost);
        }
        checkSignalBindings();
        pendingEvents_.clear(); // of the play it replaces
        state_ = STATE_PLAYING;
        paused_ = false;
        if (viewLayers != 0 || drawsViews_) render_views::setPlaying(static_cast<std::uint64_t>(get_instance_id()), viewLayers); // #125
        drawsViews_ = viewLayers != 0;
        registerGameTagPlayer(static_cast<uint64_t>(get_instance_id())); // #289
        set_process_internal(true);
        // #224 (docs/design/time-determinism.md, "Start step"): Play runs Core's start step, a zero-delta advance at
        // effect time 0, as Unreal and Unity do. The t = 0 burst is born now (CPU and GPU) and no time passes; the
        // first frame then advances by its delta. Inside a script action the player is mid-advance and cannot step
        // again; the next advance runs the start step before its own delta.
        startStepPending_ = dispatchingScriptAction_;
        if (startStepPending_) return code(Result::Ok);
        return runStartStep();
    }
    return refused(result, "The effect cannot start");
}

int LiberaFxEffect::runStartStep()
{
    startStepPending_ = false;
    inStartStep_ = true;
    const auto result = advance(0.0);
    inStartStep_ = false; // no handler ran: this object is still there
    if (result != code(Result::Ok) && gpuError_.is_empty())
        gpuError_ = String("The first step failed (") + liberafx::host::resultName(static_cast<Result>(result)).c_str() + ")";
    return result;
}

int LiberaFxEffect::advance_alone(double delta)
{
    const auto result = advance(delta);
    if (result != code(Result::Busy)) LiberaFxGlobals::get_singleton()->deliver(); // this object may be gone
    return result;
}

int LiberaFxEffect::advance(double delta)
{
    if (wrongThread("_advance")) return code(Result::Busy);
    if (!std::isfinite(delta) || delta < 0) {
        return code(Result::InvalidArgument);
    }
    if (dispatchingScriptAction_)
    {
        return code(Result::Busy);
    }
    if (!playback_) {
        return code(Result::NotReady);
    }
    if (startStepPending_) {
        const auto started = runStartStep();
        if (started != code(Result::Ok) || delta == 0) return started;
    }
    ++sharedRevision_;
    auto elapsed = playback_->elapsed + delta;
    if (!std::isfinite(elapsed)) {
        return code(Result::InvalidArgument);
    }
    if (playback_->packageHost) {
        auto generation = playbackGeneration_;
        auto result = updateCurrentCamera(*playback_->packageHost);
        if (result != Result::Ok) {
            return code(result);
        }
        result = playback_->packageHost->advance(elapsed, delta);
        return complete_shared(generation, elapsed, result);
    }
    return code(Result::NotReady);
}

int LiberaFxEffect::advance_together(const godot::Array& others, double delta)
{
    if (wrongThread("_advance_together")) return code(Result::Busy);
    if (!std::isfinite(delta) || delta < 0) { return code(Result::InvalidArgument); }
    if (dispatchingScriptAction_) { return code(Result::Busy); }
    auto players = std::vector<LiberaFxEffect*>{this};
    for (auto index = int64_t{}; index < others.size(); ++index) {
        auto* other = Object::cast_to<LiberaFxEffect>(others[index]);
        if (!other || std::find(players.begin(), players.end(), other) != players.end()) {
            return code(Result::InvalidArgument);
        }
        players.push_back(other);
    }
    auto* world = shared_world();
    if (!world) {
        // Outside a tree there is no shared world: each player advances on its own. A handler may free any of them.
        auto ids = std::vector<std::uint64_t>{};
        for (const auto* player : players) ids.push_back(static_cast<std::uint64_t>(player->get_instance_id()));
        for (const auto id : ids) {
            auto* player = Object::cast_to<LiberaFxEffect>(godot::ObjectDB::get_instance(id));
            const auto result = player ? player->advance(delta) : 0;
            if (result != 0) return result;
        }
        LiberaFxGlobals::get_singleton()->deliver();
        return code(Result::Ok);
    }
    return world->advance_now(players, delta);
}

int LiberaFxEffect::clear_lingering_wind()
{
    if (wrongThread("_clear_lingering_wind")) return code(Result::Busy);
    if (auto* world = LiberaSharedEffectWorld::existing(*this)) world->clear_lingering_wind();
    return code(Result::Ok);
}

SpawnableHost* LiberaFxEffect::begin_shared_step(double delta, uint64_t& generation, uint64_t& revision,
    double& time, Result& input)
{
    input = Result::Ok;
    if (!playback_ || !playback_->packageHost || dispatchingScriptAction_ ||
        !playback_->packageHost->supportsSharedExecution() || !is_inside_tree()) { return nullptr; }
    if (startStepPending_) {
        input = static_cast<Result>(runStartStep());
        if (input != Result::Ok) { return nullptr; }
    }
    time = playback_->elapsed + delta;
    if (!std::isfinite(time)) { input = Result::InvalidArgument; return nullptr; }
    ++sharedRevision_;
    input = updateCurrentCamera(*playback_->packageHost);
    if (input != Result::Ok) { return nullptr; }
    generation = playbackGeneration_;
    revision = sharedRevision_;
    return playback_->packageHost.get();
}

LiberaSharedEffectWorld* LiberaFxEffect::shared_world() { return LiberaSharedEffectWorld::of(*this); }

LiberaSharedEffectWorld* LiberaSharedEffectWorld::of(Node& node)
{
    if (!node.get_tree()) { return nullptr; }
    auto* found = existing(node);
    if (!found) {
        found = memnew(LiberaSharedEffectWorld);
        found->set_name("__LiberaFxSharedWorld"); node.get_tree()->get_root()->add_child(found);
    }
    return found;
}

LiberaSharedEffectWorld* LiberaSharedEffectWorld::existing(Node& node)
{
    if (!node.get_tree()) { return nullptr; }
    return godot::Object::cast_to<LiberaSharedEffectWorld>(
        node.get_tree()->get_root()->get_node_or_null(godot::NodePath("__LiberaFxSharedWorld")));
}

liberafx::TopologyBackend LiberaFxEffect::hostTopologyBackend() const
{
    auto backend = static_cast<std::int64_t>(topologyBackend_);
    if (backend < 0)
    {
        auto* settings = godot::ProjectSettings::get_singleton();
        backend = settings ? static_cast<std::int64_t>(settings->get_setting(kLbTopologyBackendSetting, 0)) : 0;
    }
    return backend == 1 ? liberafx::TopologyBackend::ComputeOnly : liberafx::TopologyBackend::Parent;
}

void LiberaFxEffect::applyLimits(SpawnableHostOptions& options) const
{
    if (maxActivePerTemplate_) options.maxActivePerTemplate = static_cast<std::size_t>(maxActivePerTemplate_);
    if (memoryBudgetBytesPerTemplate_) options.memoryBudgetBytesPerTemplate = static_cast<std::size_t>(memoryBudgetBytesPerTemplate_);
    if (!runtimeProfile_) return;
    liberafx::profile::apply(*runtimeProfile_, effectiveQualityTier() >= 0 ? static_cast<liberafx::HostQualityTier>(effectiveQualityTier())
        : runtimeProfile_->defaultTier.value_or(liberafx::HostQualityTier::High), options);
}

SpawnableHost* LiberaFxEffect::shared_host(uint64_t generation, uint64_t revision)
{
    return playback_ && generation == playbackGeneration_ && revision == sharedRevision_ &&
                   playback_->packageHost && !dispatchingScriptAction_ &&
                   playback_->packageHost->supportsSharedExecution()
               ? playback_->packageHost.get()
               : nullptr;
}

int LiberaFxEffect::complete_shared(uint64_t generation, double elapsed, Result result)
{
    if (!playback_ || generation != playbackGeneration_) { return code(Result::NotReady); }
    if (result == Result::QueueRejected && playback_->packageHost) {
        // #139, #376: the host does not advance while its events are unread. The game gets them, then the host advances again
        // at the same time. In the start step they stay unread, and the next advance goes on from there.
        auto left = false; // a handler stopped, restarted or freed this node
        const auto delta = std::max(0.0, elapsed - playback_->elapsed);
        result = host::retryQueueRejected(*playback_->packageHost, elapsed, delta, result, [&] {
            if (playback_->renderer &&
                playback_->renderer->drainEvents(*playback_->packageHost, playback_->gpu.get(), gpuError_) != Result::Ok) return false;
            left = !inStartStep_ && !deliverGameIoEvents();
            return !left;
        });
        if (left || (inStartStep_ && result == Result::QueueRejected)) return code(Result::Ok);
    }
    if (result != Result::Ok && result != Result::Busy && playback_->packageHost)
        static_cast<void>(playback_->packageHost->previewReport(result, failureReport_));
        if (result == Result::Ok) {
            const auto clock = playback_->packageHost->timeSnapshot();
            auto placed = std::optional<render_views::ScopedPlaceCamera>{std::in_place, LiberaFxViewPlace::cameraWith(*this)}; // #125
            playback_->elapsed = elapsed;
            if (playback_->renderer) {
                playback_->renderer->setSkipUnseenDraws(skipUnseenDraws_);
                {
#ifdef LIBERAFX_GODOT_TEST_HOOKS
                    auto span = SpanTimer{spanTimes().render};
#endif
                    result = playback_->renderer->advance(*playback_->packageHost, clock.effectTime, playback_->gpu.get(), gpuError_);
                }
                if (result != Result::Ok) {
                    if (!gpuError_.is_empty()) {
                        release(STATE_FAILED, result);
                    }
                    return code(result);
                }
                if (playback_->gpu) {
                    // #109: GPU Scalability follows the tier the host's quality nodes read (#146: the game's, else
                    // the project's default tier baked into the package, else High).
                    const auto hostQuality = playback_->packageHost->hostQuality();
                    playback_->gpu->setQualityTier(hostQuality.availability == liberafx::HostQualityAvailability::Known
                        ? static_cast<int>(hostQuality.tier) : -1);
                    playback_->gpu->setFinish(hostQuality.finish);
                    playback_->gpu->setSkipUnseenDraws(skipUnseenDraws_);
                    playback_->gpu->measureDrawBoxes(drawBoxLog_); // #413
                    result = playback_->gpu->advanceFrame(*playback_->packageHost, clock.effectTime, clock.effectDelta, gpuError_,
                        gpuSpawnPerSecond_);
                    if (result != Result::Ok) {
                        release(STATE_FAILED, result);
                        return code(result);
                    }
                    playback_->gpu->submitRenderTargets(); // #131: GPU sprites under Render Texture targets
                }
            }
            report_statistics(*playback_->packageHost); // #128: engine costs and counted drops
            // A Screen never stops playback: a failed query only leaves this effect out of the post process.
            static_cast<void>(publishPostProcess(*playback_->packageHost));
            placed.reset(); // the game's handlers may play other effects
            // The start step runs inside the game's call: its events, and the end of an effect that is over already, come
            // with the next advance.
            if (inStartStep_) return code(Result::Ok);
            const auto self = static_cast<std::uint64_t>(get_instance_id());
            LiberaFxGlobals::get_singleton()->deliverStates(); // #352: that it is hidden or paused comes before its Signals
            if (!alive(self) || !playback_ || generation != playbackGeneration_) return code(Result::Ok);
            if (!deliverGameIoEvents()) return code(Result::Ok);
            if (playback_ && playback_->packageHost->rootFinished()) {
                // The last values and statistics stay readable without the render nodes and the GPU part.
                endStates(GoneReason::Ended);
                auto finished = std::move(playback_->packageHost);
                static_cast<void>(finished->handOverGlobalSignals()); // #290: what a handler made it send at the very end
                release(STATE_FINISHED);
                finishedHost_ = std::move(finished);
            }
        }
    return code(result);
}

void LiberaFxEffect::complete_shared_frame(uint64_t generation, double elapsed, Result result)
{
    const auto completed = complete_shared(generation, elapsed, result);
    if (completed == code(Result::Ok)) return;
    const auto current = playback_ && generation == playbackGeneration_;
    // An event handler stopped or restarted the player: nothing failed.
    if (!current && completed == code(Result::NotReady) && gpuError_.is_empty()) return;
    godot::UtilityFunctions::push_error(String("Libera FX package advance failed: ") + String::num_int64(completed) +
        (gpuError_.is_empty() ? String() : String(": ") + gpuError_));
    if (current) release(STATE_FAILED, result);
}

PackedFloat64Array LiberaFxEffect::read_value(const String& nodeId)
{
    auto values = PackedFloat64Array{};
    auto* host = wrongThread("read_value") ? nullptr : valueHost();
    if (!host) {
        return values;
    }

    auto id = std::array<std::uint8_t, 16>{};
    if (!parse_node_id(nodeId, id)) {
        return values;
    }
    auto components = std::array<double, 4>{};
    auto width = std::uint8_t{};
    auto result = host->rootValue(id.data(), components.data(), width);
    if (result == Result::Ok) {
        values.resize(width);
        for (auto index = 0u; index < width; ++index) {
            values.set(index, components[index]);
        }
    }
    return values;
}

int LiberaFxEffect::setInstanceProperty(const String& containerId, std::int64_t instanceId,
    const GameName& name, const PackedFloat64Array& values)
{
    if (wrongThread("set_instance_property")) return code(Result::Busy);
    if (!playback_ || !playback_->packageHost) return code(Result::NotReady);
    auto id = std::array<std::uint8_t, 16>{};
    if (instanceId <= 0 || !parse_node_id(containerId, id)) return code(Result::InvalidArgument);
    auto scope = SpawnableScope{};
    scope.kind = SpawnableScopeKind::Instance;
    std::memcpy(scope.containerId, id.data(), id.size());
    scope.instanceId = static_cast<GeneratorInstanceId>(instanceId);
    auto target = SpawnableDebugTarget{};
    const auto found = playback_->packageHost->debugTarget(scope, target);
    if (found != Result::Ok) return code(found);
    auto lanes = std::vector<double>{};
    lanes.reserve(static_cast<std::size_t>(values.size()));
    for (auto index = 0; index < values.size(); ++index) lanes.push_back(values[index]);
    return code(playback_->packageHost->setInstanceProperty(target, name.id, lanes.data(), lanes.size()));
}

int LiberaFxEffect::set_node_parameter(const String& containerId, const String& nodeId,
    int inputSlot, int component, bool isInt32, int intValue, double floatValue)
{
    if (wrongThread("set_node_parameter")) return code(Result::Busy);
    if (!playback_ || !playback_->packageHost) {
        return code(Result::NotReady);
    }
    auto cid = std::array<std::uint8_t, 16>{};
    if (!containerId.is_empty() && !parse_node_id(containerId, cid)) {
        return code(Result::InvalidArgument);
    }
    auto nid = std::array<std::uint8_t, 16>{};
    if (!parse_node_id(nodeId, nid)) {
        return code(Result::InvalidArgument);
    }
    if (inputSlot < 0 || component < 0) {
        return code(Result::InvalidArgument);
    }
    return code(playback_->packageHost->setNodeParameter(
        cid.data(), nid.data(), static_cast<std::uint32_t>(inputSlot),
        static_cast<std::uint32_t>(component), isInt32, intValue, floatValue));
}

int LiberaFxEffect::set_owner_matrix(const PackedFloat64Array& values)
{
    if (wrongThread("set_owner_matrix")) return code(Result::Busy);
    if (!playback_ || !playback_->packageHost) {
        return code(Result::NotReady);
    }
    auto lanes = std::vector<double>{};
    lanes.reserve(static_cast<std::size_t>(values.size()));
    for (auto index = 0; index < values.size(); ++index) {
        lanes.push_back(values[index]);
    }
    return code(playback_->packageHost->setOwnerMatrix(lanes.data(), lanes.size()));
}

Dictionary LiberaFxEffect::math_determinism_check()
{
    const auto report = liberafx::math::checkMathDeterminism();
    const auto hex = [](std::uint64_t value) { return godot::String::num_uint64(value, 16); };
    auto out = Dictionary{};
    out["matches"] = report.matches;
    out["contraction_off"] = report.contractionOff;
    out["functions"] = hex(report.functions);
    out["operations"] = hex(report.operations);
    out["expected_functions"] = hex(report.expectedFunctions);
    out["expected_operations"] = hex(report.expectedOperations);
    return out;
}

PackedFloat64Array LiberaFxEffect::get_effect_origin() const
{
    auto out = PackedFloat64Array{};
    if (!playback_ || !playback_->packageHost) return out;
    double origin[3]{};
    if (playback_->packageHost->hostOrigin(origin) != Result::Ok) return out;
    out.resize(4);
    for (auto axis = 0; axis < 3; ++axis) out.set(axis, origin[axis]);
    out.set(3, playback_->packageHost->originFixed() ? 1.0 : 0.0);
    return out;
}

void LiberaFxEffect::set_effect_origin(const godot::Vector3& world_position)
{
    hasEffectOrigin_ = true;
    effectOrigin_[0] = world_position.x;
    effectOrigin_[1] = world_position.y;
    effectOrigin_[2] = world_position.z;
}

void LiberaFxEffect::clear_effect_origin() { hasEffectOrigin_ = false; }

// Editor preview motion (#179) places the owner: one effect-space matrix (row-major, column vectors, metres) applied
// in the owner's frame, as Unity and Unreal place the preview actor. It reaches the effect only through its Owner
// Matrix: the owner's transform never places a draw implicitly (#92), so an effect without an Owner Matrix node does
// not move. Random scatter gives every copy of the preview player its own matrix.
int LiberaFxEffect::set_preview_transform(const PackedFloat64Array& values)
{
    if (wrongThread("set_preview_transform")) return code(Result::Busy);
    if (!playback_ || !playback_->packageHost) return code(Result::NotReady);
    if (values.size() != 16) return code(Result::InvalidArgument);
    auto lanes = std::array<double,16>{};
    for (auto index = 0; index < 16; ++index) {
        lanes[index] = values[index];
        if (!std::isfinite(lanes[index]) || std::abs(lanes[index]) > 1000) return code(Result::InvalidArgument);
    }
    if (lanes[12] != 0 || lanes[13] != 0 || lanes[14] != 0 || lanes[15] != 1) return code(Result::InvalidArgument);
    const auto result = convertCoordinates(coordinateBasis_, SpatialValueKind::Transform, true, lanes.data(), lanes.size(), lanes.data());
    if (result != Result::Ok) return code(result);
    previewTransform_ = godot::Transform3D(
        godot::Basis(lanes[0], lanes[1], lanes[2], lanes[4], lanes[5], lanes[6], lanes[8], lanes[9], lanes[10]),
        godot::Vector3(lanes[3], lanes[7], lanes[11]));
    frameInputs_.setOwner(hostTransform(ownerHostTransform()), ownerParentIdentity());
    return code(frameInputs_.publish(*playback_->packageHost));
}

int LiberaFxEffect::effectiveQualityTier() const noexcept
{
    if (qualityTier_ >= 0) return qualityTier_;
    if (const auto game = qualityTier(); game >= 0) return game;
    return profileDefaultTier_;
}

Result LiberaFxEffect::publishHostQuality(SpawnableHost& host) const
{
    const auto tier = effectiveQualityTier();
    return host.setHostQuality(liberafx::HostQualitySnapshot{
        tier < 0 ? liberafx::HostQualityAvailability::Unprovided : liberafx::HostQualityAvailability::Known,
        tier < 0 ? liberafx::HostQualityTier::Low : static_cast<liberafx::HostQualityTier>(tier),
        qualityTier_ < 0 && qualityTier() < 0 ? liberafx::HostQualitySource::PlatformPolicy
                                               : liberafx::HostQualitySource::HostPolicy,
        ++hostQualitySerial_
    });
}

godot::Dictionary LiberaFxEffect::get_topology_ribbons() const
{
    return playback_ && playback_->renderer ? playback_->renderer->topologyRibbons() : godot::Dictionary{};
}

godot::Dictionary LiberaFxEffect::get_render_stats() const
{
    auto result = playback_ && playback_->renderer
        ? playback_->renderer->renderStats() : godot::Dictionary{};
    result["shared_materials"] = shared_materials::count(); // #300: over every effect
    const auto parameters = material_parameters::usage(); // #300: draws that give their material parameters, and their texels
    result["material_parameter_draws"] = static_cast<int64_t>(parameters.ranges);
    result["material_parameter_texels"] = static_cast<int64_t>(parameters.texels);
    result["material_parameter_rows"] = static_cast<int64_t>(parameters.rows);
    result["material_parameter_dispatches"] = static_cast<int64_t>(gpu_detail::parameterDispatches());
    result["simulation_shared_frame_effects"] = sharedFrameEffects_;
    result["simulation_workers"] = sharedFrameWorkers_;
    result["simulation_world_advance_ms"] = sharedFrameAdvanceMs_; // #251: the whole shared world's last advance
    result["prepared_host"] = playback_ && playback_->packageHost && static_cast<bool>(playback_->packageHost.get_deleter().pool);
    if (playback_ && playback_->gpu)
    {
        // #135: GPU emitters' render data builds and skips.
        auto built = std::int64_t{}, skipped = std::int64_t{}, skipping = std::int64_t{};
        playback_->gpu->drawVisibilityTotals(built, skipped, skipping);
        result["gpu_draw_builds"] = built;
        result["gpu_draw_skips"] = skipped;
        result["gpu_draws_skipping"] = skipping;
    }
    return result;
}

godot::Array LiberaFxEffect::get_draw_visibility() const
{
    auto out = playback_ && playback_->renderer ? playback_->renderer->drawVisibility() : godot::Array{};
    if (playback_ && playback_->gpu) out.append_array(playback_->gpu->drawVisibility());
    return out;
}

void LiberaFxEffect::process(double delta)
{
    if (clipPreview_) {
        previewClip();
        return;
    }
    if (state_ == STATE_LOADING) {
        pollLibraries();
        return;
    }
    delta = timeSourceDelta(delta); // #289
    const auto cpuPlayback = playback_ && playback_->packageHost &&
        hasCpuPrograms(playback_->packageHost->package());
    const auto started = startStepPending_ ? runStartStep() : code(Result::Ok); // before this frame's delta, shared or not
    if (started == code(Result::Ok) && playback_ && playback_->packageHost && playback_->packageHost->supportsSharedExecution())
    {
        // The world reads the camera, the owner and the bones when it steps, after every other node of the frame: an
        // AnimationPlayer below this effect in the tree has not moved the character yet.
        const auto time = playback_->elapsed + delta;
#ifdef LIBERAFX_GODOT_TEST_HOOKS
        auto queueSpan = SpanTimer{spanTimes().queue};
#endif
        if (std::isfinite(time) && delta >= 0 &&
            shared_world()->queue(*this, playbackGeneration_, time, delta)) { return; }
    }
    const auto self = static_cast<std::uint64_t>(get_instance_id());
    const auto result = started == code(Result::Ok) ? advance(delta) : started;
    if (!alive(self)) return;
    if (cpuPlayback && result != code(Result::Ok)) {
        godot::UtilityFunctions::push_error(
            String("Libera FX CPU package advance failed: ") + String::num_int64(result));
        if (playback_) release(STATE_FAILED, static_cast<Result>(result));
        else set_process_internal(false);
    }
}

// Owner Matrix (#92): the node's global transform, moved by the preview offset in its own frame; Core writes it only when the package reads it. Written before every advance;
// set_owner_matrix is overwritten.
Result LiberaFxEffect::updateCurrentCamera(SpawnableHost& host) const
{
    frameInputs_.beginFrame();
    frameInputs_.settings.cameraCutDistance = cameraCutDistance_;
    frameInputs_.settings.teleportDistance = teleportDistance_;
    frameInputs_.settings.detectReattach = detectReattach_;
    frameInputs_.settings.cameraCutDiscontinuity = detectCameraCut_;
    const auto& ports = host.frameInputPorts(); // #394: most effects read no camera
    if (ports.camerasResult != Result::Ok) return ports.camerasResult;
    if (host::FrameInputs::needsGameCamera(host)) frameInputs_.setCamera(host::kLbGameViewId, cameraSample(gameCamera()));
    for (auto index = std::size_t{}; index < ports.viewIds.size(); ++index) {
        const auto view = ports.viewIds[index];
        if (view == host::kLbGameViewId) continue;
        auto* viewCamera = static_cast<Camera3D*>(nullptr);
        if (const auto found = cameraViews_.find(view); found != cameraViews_.end()) {
            viewCamera = godot::Object::cast_to<Camera3D>(get_node_or_null(found->second.camera));
        }
        else viewCamera = LiberaFxViewPlace::cameraOf(String::utf8(ports.views[index].c_str()), *this); // #125
        frameInputs_.setCamera(view, cameraSample(viewCamera));
    }
    // #128: a camera an effect maps to a view draws that view (its cull mask gets the view's layer).
    for (const auto& [id, view] : cameraViews_)
        render_views::map(view.name, godot::Object::cast_to<Camera3D>(get_node_or_null(view.camera)));
    followBones();
    frameInputs_.setOwner(hostTransform(ownerHostTransform()), ownerParentIdentity());
    auto result = frameInputs_.publish(host);
    if (result == Result::Ok) result = publishHostQuality(host);
    return result == Result::Ok ? publishPointSetPoses(host) : result;
}

String LiberaFxEffect::uuidString(const std::uint8_t* bytes)
{
    static constexpr char digits[] = "0123456789abcdef";
    auto text = std::array<char, 37>{};
    auto output = std::size_t{};
    for (auto index = 0u; index < 16; ++index) {
        if (index == 4 || index == 6 || index == 8 || index == 10) {
            text[output++] = '-';
        }
        text[output++] = digits[bytes[index] >> 4];
        text[output++] = digits[bytes[index] & 0x0f];
    }
    return String::utf8(text.data());
}

bool LiberaFxEffect::parse_node_id(const String& text, std::array<std::uint8_t, 16>& id)
{
    if (text.length() != 36) {
        return false;
    }
    auto digit = 0u;
    for (auto index = 0; index < 36; ++index) {
        auto character = text[index];
        if (index == 8 || index == 13 || index == 18 || index == 23) {
            if (character != '-') {
                return false;
            }
            continue;
        }
        auto value = character >= '0' && character <= '9' ? character - '0' :
            character >= 'a' && character <= 'f' ? character - 'a' + 10 :
            character >= 'A' && character <= 'F' ? character - 'A' + 10 : 16;
        if (value >= 16) {
            return false;
        }
        id[digit / 2] |= static_cast<std::uint8_t>(value << (digit % 2 == 0 ? 4 : 0));
        ++digit;
    }
    return true;
}

void LiberaFxEffect::set_runtime_profile(const String& path)
{
    runtimeProfilePath_ = path;
    runtimeProfile_.reset();
    ++runtimeProfileRevision_; // #233
    if (path.is_empty()) return;
    if (!godot::FileAccess::file_exists(path)) {
        godot::UtilityFunctions::push_error("LIBERA FX profile not found: ", path);
        return;
    }
    const auto text = godot::FileAccess::get_file_as_string(path).utf8();
    liberafx::profile::RuntimeProfile parsed;
    std::string error;
    if (liberafx::profile::parse(std::string_view(text.get_data(), static_cast<std::size_t>(text.length())), parsed, error) != Result::Ok) {
        godot::UtilityFunctions::push_error("LIBERA FX profile ", path, ": ", error.c_str());
        return;
    }
    for (const auto& warning : parsed.warnings) godot::UtilityFunctions::push_warning("LIBERA FX profile: ", warning.c_str());
    profileDefaultTier_ = parsed.defaultTier ? static_cast<int>(*parsed.defaultTier) : -1;
    runtimeProfile_ = std::move(parsed);
}

void LiberaFxEffect::set_camera_view(const String& view, const NodePath& camera)
{
    const auto name = sharedName(view.utf8().get_data());
    if (!name) return;
    if (camera.is_empty()) cameraViews_.erase(name);
    else cameraViews_[name] = {view, camera};
}

} // namespace liberafx::godot_adapter
