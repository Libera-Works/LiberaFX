// LiberaEffectPlayer playback: package play/advance/stop, the shared frame, time, camera and statistics.
#include "LiberaFxGodotPlayer.h"
#include "LiberaFxGodotQuality.h"
#include "LiberaFxGodotThreads.h"
#include "LiberaFxGodotRenderViews.h"
#include "LiberaFxGodotPostProcess.h"
#include "LiberaFxGodotRenderTarget.h"
#include "LiberaFxGodotFluidPool.h"
#include "../Gpu/LiberaFxGodotGpuMaterialParameters.h"
#include "../Gpu/LiberaFxGodotProjectShader.h"
#include "../Renderer/LiberaFxGodotMaterialParameters.h"
#include "../Renderer/LiberaFxGodotSharedMaterials.h"
#include "../Renderer/Sprite/LiberaFxGodotCpuSpriteBatches.h"
#include "LiberaFxGodotAssetOverride.h"
#include "liberafx/engine/Math/LbMathDeterminism.h"
#include "liberafx/engine/Package/LbLibraries.h"
#include "LiberaFxGodotLibrary.h"
#include <godot_cpp/classes/file_access.hpp>
#include <godot_cpp/classes/project_settings.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

namespace liberafx::godot_adapter {

int LiberaEffectPlayer::set_time_scale(double ratio)
{
    if (!Thread::is_main_thread() || !std::isfinite(ratio) || ratio < 0 || ratio > 1000000) return code(Result::InvalidArgument);
    if (playback_ && playback_->packageHost) {
        const auto result = playback_->packageHost->setTimeScale(ratio);
        if (result != Result::Ok) return code(result);
    }
    timeScale_ = ratio;
    return code(Result::Ok);
}

int LiberaEffectPlayer::set_render_interpolation(bool on)
{
    if (!Thread::is_main_thread()) return code(Result::InvalidArgument);
    if (playback_ && playback_->packageHost) {
        const auto result = playback_->packageHost->setRenderInterpolation(on);
        if (result != Result::Ok) return code(result);
    }
    renderInterpolation_ = on;
    return code(Result::Ok);
}

double LiberaEffectPlayer::get_render_blend() const
{
    return Thread::is_main_thread() && playback_ && playback_->packageHost ? playback_->packageHost->renderBlend() : 1.0;
}

int LiberaEffectPlayer::set_seed(std::int64_t seed)
{
    if (!Thread::is_main_thread() || seed < 0 || seed > 0xffffffffll) return code(Result::InvalidArgument);
    if (playback_ && playback_->packageHost) {
        const auto result = playback_->packageHost->setSeed(static_cast<std::uint32_t>(seed));
        if (result != Result::Ok) return code(result);
        if (playback_->gpu) playback_->gpu->setRootSeed(playback_->packageHost->instanceSeed());
    }
    seed_ = static_cast<std::uint32_t>(seed);
    return code(Result::Ok);
}

std::int64_t LiberaEffectPlayer::get_instance_seed() const
{
    return playback_ && playback_->packageHost ? playback_->packageHost->instanceSeed() : seed_;
}

Dictionary LiberaEffectPlayer::get_effect_time() const
{
    auto result = Dictionary{};
    if (playback_ && playback_->packageHost) {
        const auto time = playback_->packageHost->timeSnapshot();
        result["real_time"] = time.realTime; result["effect_time"] = time.effectTime;
        result["real_delta"] = time.realDelta; result["effect_delta"] = time.effectDelta;
    }
    result["time_scale"] = timeScale_;
    return result;
}

int LiberaEffectPlayer::set_coordinate_basis(int axisX, int axisY, int axisZ, double unitsPerMetre)
{
    if (!Thread::is_main_thread()) return code(Result::InvalidArgument);
    if (playback_) return code(Result::Busy);
    const auto basis = CoordinateBasis{{axisX, axisY, axisZ}, unitsPerMetre};
    if (!validCoordinateBasis(basis)) return code(Result::InvalidArgument);
    coordinateBasis_ = basis;
    return code(Result::Ok);
}

PackedFloat64Array LiberaEffectPlayer::convert_coordinates(const PackedFloat64Array& values, int kind, bool toHost) const
{
    if (values.size() != 3 && values.size() != 16) return {};
    auto source = std::array<double, 16>{}, destination = std::array<double, 16>{};
    for (auto i = 0; i < values.size(); i++) source[i] = values[i];
    if (convertCoordinates(coordinateBasis_, static_cast<SpatialValueKind>(kind), toHost,
        source.data(), static_cast<std::size_t>(values.size()), destination.data()) != Result::Ok) return {};
    auto result = PackedFloat64Array{}; result.resize(values.size());
    for (auto i = 0; i < values.size(); i++) result.set(i, destination[i]);
    return result;
}

int LiberaEffectPlayer::play_package(const PackedByteArray& packageBytes, double duration)
{
    if (!Thread::is_main_thread() || !is_inside_tree()) {
        return code(Result::InvalidArgument);
    }

    gpuError_ = String{};
    auto lifetime = Lifetime::infinite();
    if (duration != -1) {
        auto result = Lifetime::finite(duration, lifetime);
        if (result != Result::Ok) {
            return code(result);
        }
    }

    // #141: a new host plays the asset's transferred package if the editor sent one (debug builds). Running
    // playbacks keep theirs; this one holds the override while it plays.
    const auto played = playedPackage(packageBytes);
    auto package = SpawnablePackage{};
    auto result = liberafx::loadSpawnablePackage(played.bytes, played.count, package);
    if (result != Result::Ok) {
        return code(result);
    }
    // #215/#244: an effect with soft Point Set libraries starts once the libraries its slots name are loaded
    // (LiberaFxEffect binds the package's soft_libraries; play_package bytes are played as given).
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
    result = PackageGpuRenderer::create(package, textureBindings_, candidate->gpu, gpuError_,
        [this](const draw::Model& model, godot::Ref<godot::Mesh>& mesh, std::vector<GpuModelInput>& inputs) {
            return PackageRenderRenderer::prepareModelMesh(model, meshBindings_, textureBindings_, materialBindings_, mesh,
                inputs);
        },
        [this](const sprites::MaterialSource& renderer, sprites::MaterialChoice& choice) {
            return PackageRenderRenderer::prepareSpriteMaterial(renderer, textureBindings_, materialBindings_, choice);
        });
    if (result == Result::Ok) {
        result = PackageRenderRenderer::create(package, meshBindings_, textureBindings_, materialBindings_,
            candidate->renderer, gpuError_, candidate->gpu.get());
    }
    if (result != Result::Ok) {
        return code(result);
    }
    if (candidate->gpu)
        for (const auto& pack : candidate->gpu->nodePacks()) project_shader::note(pack, get_name()); // #326
    auto options = SpawnableHostOptions{};
    applyLimits(options);
    options.topologyBackend = hostTopologyBackend();
    options.threads = godotThreads(); // #251: large systems' lanes on the WorkerThreadPool
    const auto projectNodes = liberafx::host::projectNodes();
    if (projectNodes.policyCount && !projectNodes.policies)
    {
        return code(Result::InvalidArgument);
    }
    if (projectNodes.policyCount)
    {
        options.customNodePolicies.assign(projectNodes.policies, projectNodes.policies + projectNodes.policyCount);
    }
    // Starting another valid package discards the previous terminal queue.
    // Return its lease before acquiring, including when every pool slot was
    // retained by completed event-producing playbacks.
    completedCpuEventHost_.reset();
    result = shared_world()->prepared.acquireCompatible(
        played.bytes, played.count, options, candidate->packageHost,
        projectNodes.descriptors, projectNodes.count);
    if (result == Result::NotReady) {
        auto ordinary = std::unique_ptr<SpawnableHost>{};
        result = SpawnableHost::create(std::move(package), options, projectNodes.descriptors, projectNodes.count, ordinary);
        if (result == Result::Ok) { candidate->packageHost.reset(ordinary.release()); }
    }
    if (result == Result::Ok) result = candidate->packageHost->setCoordinateBasis(coordinateBasis_);
    if (result == Result::Ok) result = candidate->packageHost->setTimeScale(timeScale_);
    if (result == Result::Ok) result = candidate->packageHost->setRenderInterpolation(renderInterpolation_); // #250
    // #257: a prepared host keeps its pool's options; the profile's signalValuesPerFrame applies to it too.
    if (result == Result::Ok) result = candidate->packageHost->setValuedSignalFiringsPerFrame(options.valuedSignalFiringsPerFrame);
    if (result == Result::Ok) result = candidate->packageHost->setSeed(seed_); // #213: before the first advance
    if (result == Result::Ok) result = applyGameTags(*candidate->packageHost); // #289
    if (result == Result::Ok && candidate->gpu) candidate->gpu->setRootSeed(candidate->packageHost->instanceSeed());
    if (result == Result::Ok && hasEffectOrigin_) {
        // NotReady: the effect reads no Owner Matrix and keeps O at the world origin.
        const auto placed = candidate->packageHost->setOrigin(effectOrigin_);
        if (placed != Result::NotReady) result = placed;
    }
    if (result == Result::Ok) result = supplyPointSetMeshes(*candidate->packageHost);
    if (result == Result::Ok) {
        resetDiscontinuity(); // #128: a new playback starts without reports; its first frame primes detection
        result = updateCurrentCamera(*candidate->packageHost);
    }
    if (result == Result::Ok) {
        result = candidate->renderer->attach(*this, coordinateBasis_);
    }
    if (result == Result::Ok && candidate->gpu) {
        result = candidate->gpu->attach(*this, gpuError_);
    }
    if (result == Result::Ok) {
        candidate->duration = duration;
        ++playbackGeneration_;
        completedCpuEventHost_.reset();
        playback_ = std::move(candidate);
        registerGameTagPlayer(static_cast<uint64_t>(get_instance_id())); // #289
        set_process(true);
        // #224 (docs/design/time-determinism.md, "Start step"): Play runs Core's start step, a zero-delta advance at
        // effect time 0, as Unreal and Unity do. The t = 0 burst is born now (CPU and GPU) and no time passes; the
        // first frame then advances by its delta. Inside a script action the player is mid-advance and cannot step
        // again; the next advance runs the start step before its own delta.
        startStepPending_ = dispatchingScriptAction_;
        if (startStepPending_) return code(Result::Ok);
        return advance(0.0);
    }
    return code(result);
}

int LiberaEffectPlayer::advance(double delta)
{
    if (!Thread::is_main_thread() || !std::isfinite(delta) || delta < 0) {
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
        startStepPending_ = false;
        const auto started = advance(0.0);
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

int LiberaEffectPlayer::advance_together(const godot::Array& others, double delta)
{
    if (!Thread::is_main_thread() || !std::isfinite(delta) || delta < 0) { return code(Result::InvalidArgument); }
    if (dispatchingScriptAction_) { return code(Result::Busy); }
    auto players = std::vector<LiberaEffectPlayer*>{this};
    for (auto index = int64_t{}; index < others.size(); ++index) {
        auto* other = Object::cast_to<LiberaEffectPlayer>(others[index]);
        if (!other || std::find(players.begin(), players.end(), other) != players.end()) {
            return code(Result::InvalidArgument);
        }
        players.push_back(other);
    }
    auto* world = shared_world();
    if (!world) {
        // Outside a tree there is no shared world: each player advances on its own.
        for (auto* player : players) {
            const auto result = player->advance(delta);
            if (result != 0) return result;
        }
        return code(Result::Ok);
    }
    return world->advance_now(players, delta);
}

SpawnableHost* LiberaEffectPlayer::begin_shared_step(double delta, uint64_t& generation, uint64_t& revision,
    double& time, Result& input)
{
    input = Result::Ok;
    if (!playback_ || !playback_->packageHost || dispatchingScriptAction_ ||
        !playback_->packageHost->supportsSharedExecution() || !is_inside_tree()) { return nullptr; }
    time = playback_->elapsed + delta;
    if (!std::isfinite(time)) { input = Result::InvalidArgument; return nullptr; }
    ++sharedRevision_;
    input = updateCurrentCamera(*playback_->packageHost);
    if (input != Result::Ok) { return nullptr; }
    generation = playbackGeneration_;
    revision = sharedRevision_;
    return playback_->packageHost.get();
}

LiberaSharedEffectWorld* LiberaEffectPlayer::shared_world() { return LiberaSharedEffectWorld::of(*this); }

LiberaSharedEffectWorld* LiberaSharedEffectWorld::of(Node& node)
{
    if (!node.get_tree()) { return nullptr; }
    auto* root = node.get_tree()->get_root();
    auto* found = godot::Object::cast_to<LiberaSharedEffectWorld>(root->get_node_or_null(godot::NodePath("__LiberaFxSharedWorld")));
    if (!found) {
        found = memnew(LiberaSharedEffectWorld);
        found->set_name("__LiberaFxSharedWorld"); root->add_child(found);
    }
    return found;
}

liberafx::TopologyBackend LiberaEffectPlayer::hostTopologyBackend() const
{
    auto backend = static_cast<std::int64_t>(topologyBackend_);
    if (backend < 0)
    {
        auto* settings = godot::ProjectSettings::get_singleton();
        backend = settings ? static_cast<std::int64_t>(settings->get_setting(kLbTopologyBackendSetting, 0)) : 0;
    }
    return backend == 1 ? liberafx::TopologyBackend::ComputeOnly : liberafx::TopologyBackend::Parent;
}

void LiberaEffectPlayer::applyLimits(SpawnableHostOptions& options) const
{
    if (maxActivePerTemplate_) options.maxActivePerTemplate = static_cast<std::size_t>(maxActivePerTemplate_);
    if (memoryBudgetBytesPerTemplate_) options.memoryBudgetBytesPerTemplate = static_cast<std::size_t>(memoryBudgetBytesPerTemplate_);
    if (!runtimeProfile_) return;
    liberafx::profile::apply(*runtimeProfile_, effectiveQualityTier() >= 0 ? static_cast<liberafx::HostQualityTier>(effectiveQualityTier())
        : runtimeProfile_->defaultTier.value_or(liberafx::HostQualityTier::High), options);
}

int LiberaEffectPlayer::prewarm_package(const PackedByteArray& bytes, int capacity, int workers)
{
    if (!Thread::is_main_thread() || !is_inside_tree()) { return code(Result::InvalidArgument); }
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
    if (result == Result::Ok)
    {
        // #304: the first play also makes the compute programs of the effect's GPU particles, and of its CPU sprites and
        // models (drawn through the GPU chain) and Procedural Textures; make them here, while the game loads.
        auto package = SpawnablePackage{};
        if (liberafx::loadSpawnablePackage(played.bytes, played.count, package) == Result::Ok)
        {
            PackageGpuRenderer::prewarmPrograms(package, textureBindings_);
            gpu_detail::prewarmCpuDrawPrograms(package, cpu_sprite_batches::enabled());
        }
    }
    return code(result);
}

SpawnableHost* LiberaEffectPlayer::shared_host(uint64_t generation, uint64_t revision)
{
    return playback_ && generation == playbackGeneration_ && revision == sharedRevision_ &&
                   playback_->packageHost && !dispatchingScriptAction_ &&
                   playback_->packageHost->supportsSharedExecution()
               ? playback_->packageHost.get()
               : nullptr;
}

int LiberaEffectPlayer::complete_shared(uint64_t generation, double elapsed, Result result)
{
    if (!playback_ || generation != playbackGeneration_) { return code(Result::NotReady); }
    if (result == Result::QueueRejected && playback_->packageHost) {
        // #139: the event queue was full. Handle the events, then advance again at the same time.
        const auto delta = std::max(0.0, elapsed - playback_->elapsed);
        result = host::retryQueueRejected(*playback_->packageHost, elapsed, delta, result, [&] {
            if (!playback_ || generation != playbackGeneration_ || !playback_->renderer) return false;
            return playback_->renderer->drainEvents(*playback_->packageHost, playback_->gpu.get(), gpuError_) == Result::Ok &&
                playback_ && generation == playbackGeneration_;
        });
        if (!playback_ || generation != playbackGeneration_) { return code(Result::NotReady); }
    }
        if (result == Result::Ok) {
            const auto clock = playback_->packageHost->timeSnapshot();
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
                        stop();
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
                    result = playback_->gpu->advanceFrame(*playback_->packageHost, clock.effectTime, clock.effectDelta, gpuError_,
                        gpuSpawnPerSecond_);
                    if (result != Result::Ok) {
                        stop();
                        return code(result);
                    }
                    playback_->gpu->submitRenderTargets(); // #131: GPU sprites under Render Texture targets
                }
            }
            report_statistics(*playback_->packageHost); // #128: engine costs and counted drops
            drainGameIoEvents();
            if (generation != playbackGeneration_) {
                return code(Result::Ok);
            }
            // A Screen never stops playback: a failed query only leaves this effect out of the post process.
            static_cast<void>(publishPostProcess(*playback_->packageHost));
            if (playback_->packageHost->hasCpuParticleEvents()) {
                emit_signal("cpu_particle_events_ready");
                if (generation != playbackGeneration_) {
                    return code(Result::Ok);
                }
            }
            if (playback_ && ((playback_->duration >= 0 && clock.effectTime >= playback_->duration) ||
                playback_->packageHost->rootFinished())) {
                if (playback_->duration >= 0 && clock.effectTime >= playback_->duration &&
                    !playback_->packageHost->rootFinished()) {
                    result = playback_->packageHost->stop();
                }
                if (playback_->packageHost->hasCpuParticleEvents()) {
                    // Keep the terminal queue available to polling callers
                    // without retaining the render nodes or GPU adapter.
                    completedCpuEventHost_ = std::move(playback_->packageHost);
                }
                ++playbackGeneration_;
                playback_.reset();
                withdrawPostProcessEntries(static_cast<std::uint64_t>(get_instance_id()));
                set_process(false);
            }
        }
    return code(result);
}

void LiberaEffectPlayer::complete_shared_frame(uint64_t generation, double elapsed, Result result)
{
    const auto completed = complete_shared(generation, elapsed, result);
    if (completed == code(Result::Ok)) return;
    const auto current = playback_ && generation == playbackGeneration_;
    // An event handler stopped or restarted the player: nothing failed.
    if (!current && completed == code(Result::NotReady) && gpuError_.is_empty()) return;
    godot::UtilityFunctions::push_error(String("Libera FX package advance failed: ") + String::num_int64(completed) +
        (gpuError_.is_empty() ? String() : String(": ") + gpuError_));
    if (current) set_process(false);
}

void LiberaEffectPlayer::stop()
{
    if (Thread::is_main_thread()) {
        paused_ = false;
        if (playback_) {
            ++playbackGeneration_;
        }
        playback_.reset();
        withdrawPostProcessEntries(static_cast<std::uint64_t>(get_instance_id()));
        set_process(false);
        sharedFrameEffects_ = sharedFrameWorkers_ = 0;
    }
}

int LiberaEffectPlayer::pause()
{
    if (!Thread::is_main_thread()) return code(Result::InvalidArgument);
    if (!playback_) return code(Result::NotReady);
    paused_ = true;
    set_process(false);
    return code(Result::Ok);
}

int LiberaEffectPlayer::resume()
{
    if (!Thread::is_main_thread()) return code(Result::InvalidArgument);
    if (!playback_) return code(Result::NotReady);
    paused_ = false;
    if (playback_) set_process(true);
    return code(Result::Ok);
}

PackedFloat64Array LiberaEffectPlayer::read_value(const String& nodeId)
{
    auto values = PackedFloat64Array{};
    if (!is_playing()) {
        return values;
    }

    auto id = std::array<std::uint8_t, 16>{};
    if (!parse_node_id(nodeId, id)) {
        return values;
    }
    auto components = std::array<double, 4>{};
    auto width = std::uint8_t{};
    auto result = playback_->packageHost->rootValue(id.data(), components.data(), width);
    if (result == Result::Ok) {
        values.resize(width);
        for (auto index = 0u; index < width; ++index) {
            values.set(index, components[index]);
        }
    }
    return values;
}

int LiberaEffectPlayer::set_instance_property(const String& containerId, std::int64_t instanceId,
    const String& name, const PackedFloat64Array& values)
{
    if (!Thread::is_main_thread() || !playback_ || !playback_->packageHost) return code(Result::NotReady);
    auto id = std::array<std::uint8_t, 16>{};
    if (instanceId <= 0 || !parse_node_id(containerId, id)) return code(Result::InvalidArgument);
    auto scope = SpawnableScope{};
    scope.kind = SpawnableScopeKind::Instance;
    std::memcpy(scope.containerId, id.data(), id.size());
    scope.instanceId = static_cast<GeneratorInstanceId>(instanceId);
    auto target = SpawnableDebugTarget{};
    const auto found = playback_->packageHost->debugTarget(scope, target);
    if (found != Result::Ok) return code(found);
    auto utf8Name = name.utf8();
    auto lanes = std::vector<double>{};
    lanes.reserve(static_cast<std::size_t>(values.size()));
    for (auto index = 0; index < values.size(); ++index) lanes.push_back(values[index]);
    return code(playback_->packageHost->setInstanceProperty(target, utf8Name.get_data(), lanes.data(), lanes.size()));
}

int LiberaEffectPlayer::set_node_parameter(const String& containerId, const String& nodeId,
    int inputSlot, int component, bool isInt32, int intValue, double floatValue)
{
    if (!Thread::is_main_thread() || !playback_ || !playback_->packageHost) {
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

int LiberaEffectPlayer::set_owner_matrix(const PackedFloat64Array& values)
{
    if (!Thread::is_main_thread() || !playback_ || !playback_->packageHost) {
        return code(Result::NotReady);
    }
    auto lanes = std::vector<double>{};
    lanes.reserve(static_cast<std::size_t>(values.size()));
    for (auto index = 0; index < values.size(); ++index) {
        lanes.push_back(values[index]);
    }
    return code(playback_->packageHost->setOwnerMatrix(lanes.data(), lanes.size()));
}

Dictionary LiberaEffectPlayer::math_determinism_check()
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

PackedFloat64Array LiberaEffectPlayer::get_effect_origin() const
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

void LiberaEffectPlayer::set_effect_origin(const godot::Vector3& world_position)
{
    hasEffectOrigin_ = true;
    effectOrigin_[0] = world_position.x;
    effectOrigin_[1] = world_position.y;
    effectOrigin_[2] = world_position.z;
}

void LiberaEffectPlayer::clear_effect_origin() { hasEffectOrigin_ = false; }

// Editor preview motion (#179) places the owner: one effect-space matrix (row-major, column vectors, metres) applied
// in the owner's frame, as Unity and Unreal place the preview actor. It reaches the effect only through its Owner
// Matrix: the owner's transform never places a draw implicitly (#92), so an effect without an Owner Matrix node does
// not move. Random scatter gives every copy of the preview player its own matrix.
int LiberaEffectPlayer::set_preview_transform(const PackedFloat64Array& values)
{
    if (!Thread::is_main_thread() || !playback_ || !playback_->packageHost) return code(Result::NotReady);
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

int LiberaEffectPlayer::effectiveQualityTier() const noexcept
{
    if (qualityTier_ >= 0) return qualityTier_;
    if (const auto game = qualityTier(); game >= 0) return game;
    return profileDefaultTier_;
}

Result LiberaEffectPlayer::publishHostQuality(SpawnableHost& host) const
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

godot::Dictionary LiberaEffectPlayer::get_topology_ribbons() const
{
    return playback_ && playback_->renderer ? playback_->renderer->topologyRibbons() : godot::Dictionary{};
}

godot::Dictionary LiberaEffectPlayer::get_render_stats() const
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

godot::Array LiberaEffectPlayer::get_draw_visibility() const
{
    auto out = playback_ && playback_->renderer ? playback_->renderer->drawVisibility() : godot::Array{};
    if (playback_ && playback_->gpu) out.append_array(playback_->gpu->drawVisibility());
    return out;
}

void LiberaEffectPlayer::_process(double delta)
{
    delta = timeSourceDelta(delta); // #289
    const auto cpuPlayback = playback_ && playback_->packageHost &&
        hasCpuPrograms(playback_->packageHost->package());
    if (playback_ && playback_->packageHost && playback_->packageHost->supportsSharedExecution())
    {
        const auto time = playback_->elapsed + delta;
#ifdef LIBERAFX_GODOT_TEST_HOOKS
        auto inputSpan = std::optional<SpanTimer>(SpanTimer{spanTimes().process});
#endif
        const auto input = updateCurrentCamera(*playback_->packageHost);
#ifdef LIBERAFX_GODOT_TEST_HOOKS
        inputSpan.reset();
        auto queueSpan = SpanTimer{spanTimes().queue};
#endif
        if (input == Result::Ok && std::isfinite(time) && delta >= 0 &&
            shared_world()->queue(*this, playbackGeneration_, time, delta)) { return; }
        repeatFrame_ = input == Result::Ok; // advance() publishes this frame again (#128, #139)
    }
    const auto result = advance(delta);
    repeatFrame_ = false;
    if (cpuPlayback && result != code(Result::Ok)) {
        godot::UtilityFunctions::push_error(
            String("Libera FX CPU package advance failed: ") + String::num_int64(result));
        set_process(false);
    }
}

// Owner Matrix (#92): the nearest Node3D ancestor's global transform (the world origin without one), moved by the
// preview offset in its own frame; Core writes it only when the package reads it. Written before every advance;
// set_owner_matrix is overwritten.
Result LiberaEffectPlayer::updateCurrentCamera(SpawnableHost& host) const
{
    if (!repeatFrame_) frameInputs_.beginFrame();
    frameInputs_.settings.cameraCutDistance = cameraCutDistance_;
    frameInputs_.settings.teleportDistance = teleportDistance_;
    frameInputs_.settings.detectReattach = detectReattach_;
    frameInputs_.settings.cameraCutDiscontinuity = detectCameraCut_;
    auto* camera = gameCamera();
    // #257: the views come from the package's ports: read them once per package, not every frame.
    if (cameraViewsPackage_ != &host.package()) {
        auto result = host::FrameInputs::cameraViews(host, cameraViews_cache_);
        if (result != Result::Ok) return result;
        cameraViewsPackage_ = &host.package();
    }
    const auto& views = cameraViews_cache_;
    auto result = Result::Ok;
    frameInputs_.setCamera(host::kLbGameView, cameraSample(camera));
    for (const auto& view : views) {
        if (view == host::kLbGameView) continue;
        auto* viewCamera = static_cast<Camera3D*>(nullptr);
        if (view == "Menu" && !menuCameraPath_.is_empty()) {
            viewCamera = godot::Object::cast_to<Camera3D>(get_node_or_null(menuCameraPath_));
        } else if (const auto found = cameraViews_.find(view); found != cameraViews_.end()) {
            viewCamera = godot::Object::cast_to<Camera3D>(get_node_or_null(found->second));
        }
        frameInputs_.setCamera(view, cameraSample(viewCamera));
    }
    // #128: a camera an effect maps to a view draws that view (its cull mask gets the view's layer).
    if (!menuCameraPath_.is_empty())
        render_views::map("Menu", godot::Object::cast_to<Camera3D>(get_node_or_null(menuCameraPath_)));
    for (const auto& [view, path] : cameraViews_)
        render_views::map(String::utf8(view.c_str()), godot::Object::cast_to<Camera3D>(get_node_or_null(path)));
    frameInputs_.setOwner(hostTransform(ownerHostTransform()), ownerParentIdentity());
    result = frameInputs_.publish(host);
    if (result == Result::Ok) result = publishHostQuality(host);
    return result == Result::Ok ? publishPointSetPoses(host) : result;
}

String LiberaEffectPlayer::uuidString(const std::uint8_t* bytes)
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

bool LiberaEffectPlayer::parse_node_id(const String& text, std::array<std::uint8_t, 16>& id)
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

void LiberaEffectPlayer::set_runtime_profile(const String& path)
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

void LiberaEffectPlayer::set_camera_view(const String& view, const NodePath& camera)
{
    const auto name = std::string(view.utf8().get_data());
    if (name.empty()) return;
    if (camera.is_empty()) cameraViews_.erase(name);
    else cameraViews_[name] = camera;
}

} // namespace liberafx::godot_adapter
