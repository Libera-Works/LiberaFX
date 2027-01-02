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
#include "../Fields/LiberaFxGodotSceneLight.h"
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
#include "liberafx/Numbers.h"
#include <godot_cpp/classes/file_access.hpp>
#include <godot_cpp/classes/project_settings.hpp>
#include <godot_cpp/templates/hash_set.hpp>
#include <godot_cpp/variant/utility_functions.hpp>
#include <optional>

namespace liberafx::godot_adapter {

int LiberaFxEffect::set_time_scale(double ratio)
{
    if (wrongThread("set_time_scale")) return code(Result::Busy);
    if (!std::isfinite(ratio) || ratio < 0 || ratio > LIBERA_MAX_TIME_SCALE) return code(Result::InvalidArgument);
    if (playing()) {
        const auto result = playing()->setTimeScale(ratio);
        if (result != Result::Ok) return code(result);
    }
    timeScale_ = ratio;
    return code(Result::Ok);
}

int LiberaFxEffect::set_render_interpolation(bool on)
{
    if (wrongThread("set_render_interpolation")) return code(Result::Busy);
    if (playing()) {
        const auto result = playing()->setRenderInterpolation(on);
        if (result != Result::Ok) return code(result);
    }
    renderInterpolation_ = on;
    return code(Result::Ok);
}

double LiberaFxEffect::get_render_blend() const
{
    return Thread::is_main_thread() && playing() ? playing()->renderBlend() : 1.0;
}

int LiberaFxEffect::set_seed(std::int64_t seed)
{
    if (wrongThread("set_seed")) return code(Result::Busy);
    if (seed < 0 || seed > 0xffffffffll) return code(Result::InvalidArgument);
    if (playing()) {
        const auto result = playing()->setSeed(static_cast<std::uint32_t>(seed));
        if (result != Result::Ok) return code(result);
    }
    seed_ = static_cast<std::uint32_t>(seed);
    if (get_state() == STATE_LOADING) {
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
    return playing() ? playing()->instanceSeed() : get_state() == STATE_IDLE && overrideSeed_ ? seed_ : playSeed_.value_or(0);
}

double LiberaFxEffect::get_effect_time() const
{
    return player_ ? player_->effectTime() : 0.0; // stays after an end and after an error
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

Result LiberaFxEffect::readPlan(const PackedByteArray& own, const PlayedPackage& played, std::shared_ptr<const liberafx::host::EffectPlan>& plan,
    std::string& problem) const
{
    auto imported = false;
    auto name = std::string{};
    if (package_.is_valid()) {
        // The array is shared, not copied: the same address is the resource's own.
        const auto kept = static_cast<PackedByteArray>(package_->get("package_bytes"));
        imported = !played.assetOverride && kept.ptr() == own.ptr() && kept.size() == own.size() && static_cast<bool>(package_->get("import_checked"));
        const auto source = static_cast<String>(package_->get("source_file"));
        name = (source.is_empty() ? package_->get_path() : source).get_file().get_basename().utf8().get_data();
    }
    auto& plans = liberafx::host::processEffectPlans();
    const auto reading = PackageReading{name, &problem};
    return imported ? plans.getImported(played.bytes, played.count, plan, reading) : plans.get(played.bytes, played.count, plan, reading);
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
    auto problem = std::string{};
    auto result = readPlan(packageBytes, played, plan, problem);
    if (!problem.empty()) gpuError_ = String::utf8(problem.c_str());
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
    if (!runtimeProfileText_.empty()) offerRuntimeProfile(); // again: whoever had another one may be gone
    if (const auto* profile = LiberaFxGlobals::get_singleton()->profile.get()) // #123: caps the process-wide fluid grid pool (live + idle)
        if (const auto mebibytes = profile->limit(liberafx::profile::Limit::FluidMemoryMiB, limitTier()))
            fluid_pool::setCapacity(*mebibytes * 1024 * 1024);
    auto candidate = std::make_unique<Playback>();
    auto host = host::PlaybackHost{};
    candidate->assetOverride = played.assetOverride;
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
    result = shared_world()->prepared.acquireCompatible(
        played.bytes, played.count, options, host,
        projectNodes.descriptors, projectNodes.count);
    const auto prepared = result == Result::Ok;
    if (result == Result::NotReady) {
        auto ordinary = std::unique_ptr<SpawnableHost>{};
        result = SpawnableHost::create(plan, options, projectNodes.descriptors, projectNodes.count, ordinary);
        if (result == Result::Ok) { host.reset(ordinary.release()); }
    }
    if (result != Result::Ok) return refused(result, result == Result::UnsupportedBinary
        ? "The effect was exported by another version of LIBERA FX. Export it again" : result == Result::InvalidBinary
        ? "The effect cannot be made from its package. If another version of LIBERA FX exported it, export it again" : "The effect cannot be made from its package");
    auto views = std::optional<draw_order::ScopedViews>{};
    views.emplace(placeView_.is_empty() ? renderView_ : placeView_); // #125, #580
    playView_ = draw_order::renderView({});
    result = PackageGpuRenderer::create(*plan, *host, textureBindings_, candidate->gpu, gpuError_,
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
    if (result != Result::Ok)
    {
        const auto missing = host::missingEngineAssets(package, [this](host::EngineAssetKind kind, std::string_view path) {
            return hasResourceBinding(kind, std::string(path)); });
        if (!missing.empty()) gpuError_ = String::utf8(missing.c_str());
        return refused(result, "What the effect draws cannot be prepared");
    }
    if (candidate->gpu)
        for (const auto& pack : candidate->gpu->nodePacks()) project_shader::note(pack, get_name()); // #326
    const auto viewLayers = views->layers;
    views.reset();
    warnOfEmptyValues(*host, package_.is_valid() ? package_->get_path() : String{}, get_name());
    if (result == Result::Ok) result = host->setCoordinateBasis(coordinateBasis_);
    if (result == Result::Ok) result = reportRenderer(*host, package_.is_valid() ? package_->get_path() : String{}, get_name());
    if (result == Result::Ok) result = host->setTimeScale(timeScale_);
    if (result == Result::Ok) result = host->setRenderInterpolation(renderInterpolation_); // #250
    // #257: a prepared host keeps its pool's options; the profile's signalValuesPerFrame applies to it too.
    if (result == Result::Ok) result = host->setValuedSignalFiringsPerFrame(options.valuedSignalFiringsPerFrame);
    if (result == Result::Ok && playSeed_) result = host->setSeed(*playSeed_); // #213: before the first advance
    if (result == Result::Ok && playTrulyRandom_) result = host->setTrulyRandomSeed(*playTrulyRandom_);
    if (result == Result::Ok) result = applyGameTags(*host); // #289
    if (result == Result::Ok && hasEffectOrigin_) {
        // NotReady: the effect reads no Owner Matrix and keeps O at the world origin.
        const auto placed = host->setOrigin(effectOrigin_);
        if (placed != Result::NotReady) result = placed;
    }
    if (result == Result::Ok) applyInitialProperties(*host); // #424
    if (result == Result::Ok) applyGameValues(*host);
    if (result == Result::Ok) applyPlaceSize(*host); // #125: the first step already reads it
    if (result == Result::Ok) result = supplyPointSetMeshes(*host);
    if (result == Result::Ok) {
        resetDiscontinuity(); // #128: a new playback starts without reports; its first frame primes detection
        result = updateCurrentCamera(*host);
    }
    if (result == Result::Ok) {
        if (const auto held = package_.is_valid() ? Ref<LiberaFxHeldPlan>(package_->get("plan")) : Ref<LiberaFxHeldPlan>{}; held.is_valid() && held->plan == plan)
            candidate->renderer->setKept(held->kept);
        result = candidate->renderer->attach(*this, coordinateBasis_, *host, String(get_name()).utf8().get_data(), gpuError_);
        if (result == Result::Ok) {
            candidate->renderer->reportMissingRenderers(*host, get_name()); // #302
            candidate->renderer->reportPlainSlots(*host);
        }
    }
    if (result == Result::Ok && candidate->gpu) {
        result = candidate->gpu->attach(*this, gpuError_);
    }
    if (result == Result::Ok) {
        if (candidate->gpu && candidate->gpu->leftOut() && !withoutPicture()) warnLeftOut(packageBytes);
        auto shared = std::shared_ptr<SpawnableHost>(std::move(host));
        auto* globals = LiberaFxGlobals::get_singleton();
        globals->join(*this, *shared, shared_world()); // #290
        candidate->prepared = prepared;
        dropPlayback(); // of the play it replaces
        ++playbackGeneration_;
        playback_ = std::move(candidate);
        // #224 (docs/design/time-determinism.md, "Start step"): a zero-delta advance at effect time 0. The t = 0 burst is born now
        // (CPU and GPU) and no time passes; its events come with the first frame, which advances by its delta.
        result = player_->begin(shared);
        if (result != Result::Ok) {
            static_cast<void>(shared->previewReport(result, failureReport_));
            dropPlayback();
            return refused(result, "The first step failed");
        }
        LiberaFxGlobals::reportMismatches(*this, *shared);
        checkSignalBindings();
        publishOwnerHidden();
        if (viewLayers != 0) render_views::setPlaying(static_cast<std::uint64_t>(get_instance_id()), viewLayers); // #125
        drawsViews_ = viewLayers != 0;
        registerGameTagPlayer(static_cast<uint64_t>(get_instance_id())); // #289
        set_process_internal(true);
        globals->applyScopes(player_.get());
        return drawFrame();
    }
    return refused(result, "The effect cannot start");
}

LiberaFxEffect* LiberaFxEffect::of(std::uint64_t instanceId)
{
    return godot::Object::cast_to<LiberaFxEffect>(godot::ObjectDB::get_instance(instanceId));
}

int LiberaFxEffect::advance(double delta)
{
    return advance_together({}, delta);
}

int LiberaFxEffect::advance_together(const godot::Array& others, double delta)
{
    if (wrongThread("_advance")) return code(Result::Busy);
    if (!std::isfinite(delta) || delta < 0) { return code(Result::InvalidArgument); }
    auto effects = std::vector<LiberaFxEffect*>{this};
    for (auto index = int64_t{}; index < others.size(); ++index) {
        auto* other = Object::cast_to<LiberaFxEffect>(others[index]);
        if (!other || std::find(effects.begin(), effects.end(), other) != effects.end()) {
            return code(Result::InvalidArgument);
        }
        effects.push_back(other);
    }
    auto* world = shared_world();
    return world ? world->advance_now(effects, delta) : code(Result::NotReady);
}

int LiberaFxEffect::clear_lingering_wind()
{
    if (wrongThread("_clear_lingering_wind")) return code(Result::Busy);
    if (auto* world = LiberaSharedEffectWorld::existing(*this)) world->clear_lingering_wind();
    return code(Result::Ok);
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
    if (const auto* profile = LiberaFxGlobals::get_singleton()->profile.get()) liberafx::profile::apply(*profile, limitTier(), options);
}

liberafx::HostQualityTier LiberaFxEffect::limitTier() const
{
    const auto tier = effectiveQualityTier();
    return LiberaFxGlobals::get_singleton()->profile.tier(tier >= 0 ? std::optional{static_cast<liberafx::HostQualityTier>(tier)} : std::nullopt);
}

void LiberaFxEffect::scopeChanged(const StageScopeChange& change)
{
    if (!playback_ || !playing() || change.play != player_->playNumber()) return;
    const auto& event = change.event;
    if (const auto result = playback_->renderer->handleEvent(event, playback_->gpu.get(), gpuError_); result != Result::Ok) {
        failPlayer(result);
        godot::UtilityFunctions::push_error("LIBERA FX ", get_name(), " stops: ", gpuError_);
        return;
    }
    if (event.kind != SpawnableHostEventKind::Spawn) return;
    if (const auto missing = playback_->renderer->missingRenderers(event.containerId); missing != 0) // #302
        static_cast<void>(playing()->addEngineCount(StatisticsCounter::RendererMissing, missing));
}

int LiberaFxEffect::drawFrame()
{
    if (!playback_ || !playing()) return code(Result::Ok); // a scope of it could not be drawn: it has failed already
    auto& host = *playing();
    const auto clock = host.timeSnapshot();
    const auto placed = render_views::ScopedPlaceCamera{LiberaFxViewPlace::cameraWith(*this)}; // #125
    auto& renderer = *playback_->renderer;
    renderer.setSkipUnseenDraws(skipUnseenDraws_);
    auto result = Result::Ok;
    {
#ifdef LIBERAFX_GODOT_TEST_HOOKS
        auto span = SpanTimer{spanTimes().render};
#endif
        result = renderer.updateValues(host, clock.effectTime);
    }
    if (result == Result::Ok && playback_->gpu) {
        auto& gpu = *playback_->gpu;
        gpu.setSkipUnseenDraws(skipUnseenDraws_);
        gpu.measureDrawBoxes(drawBoxLog_); // #413
        result = gpu.advanceFrame(host, clock.effectTime, clock.effectDelta, gpuError_);
        if (result == Result::Ok) gpu.submitRenderTargets(); // #131: GPU sprites under Render Texture targets
    }
    if (result != Result::Ok) return failPlayer(result);
    report_statistics(host); // #128: engine costs and counted drops
    // A Screen never stops playback: a failed query only leaves this effect out of the post process.
    static_cast<void>(publishPostProcess(host));
    return code(Result::Ok);
}

int LiberaFxEffect::endedInAdvance(const SpawnableHost& host, Result result)
{
    if (result != Result::Ok) {
        gpuError_ = String{};
        static_cast<void>(host.previewReport(result, failureReport_));
    }
    dropPlayback();
    return code(result);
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
    if (!playing()) return code(Result::NotReady);
    auto id = std::array<std::uint8_t, 16>{};
    if (instanceId <= 0 || !parse_node_id(containerId, id)) return code(Result::InvalidArgument);
    auto scope = SpawnableScope{};
    scope.kind = SpawnableScopeKind::Instance;
    std::memcpy(scope.containerId, id.data(), id.size());
    scope.instanceId = static_cast<GeneratorInstanceId>(instanceId);
    auto target = SpawnableDebugTarget{};
    const auto found = playing()->debugTarget(scope, target);
    if (found != Result::Ok) return code(found);
    auto lanes = std::vector<double>{};
    lanes.reserve(static_cast<std::size_t>(values.size()));
    for (auto index = 0; index < values.size(); ++index) lanes.push_back(values[index]);
    return code(playing()->setInstanceProperty(target, name.id, lanes.data(), lanes.size()));
}

int LiberaFxEffect::set_node_parameter(const String& containerId, const String& nodeId,
    int inputSlot, int component, bool isInt32, int intValue, double floatValue)
{
    if (wrongThread("set_node_parameter")) return code(Result::Busy);
    if (!playing()) {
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
    return code(playing()->setNodeParameter(
        cid.data(), nid.data(), static_cast<std::uint32_t>(inputSlot),
        static_cast<std::uint32_t>(component), isInt32, intValue, floatValue));
}

int LiberaFxEffect::set_owner_matrix(const PackedFloat64Array& values)
{
    if (wrongThread("set_owner_matrix")) return code(Result::Busy);
    if (!playing()) {
        return code(Result::NotReady);
    }
    auto lanes = std::vector<double>{};
    lanes.reserve(static_cast<std::size_t>(values.size()));
    for (auto index = 0; index < values.size(); ++index) {
        lanes.push_back(values[index]);
    }
    return code(playing()->setOwnerMatrix(lanes.data(), lanes.size()));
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
    if (!playing()) return out;
    double origin[3]{};
    if (playing()->hostOrigin(origin) != Result::Ok) return out;
    out.resize(4);
    for (auto axis = 0; axis < 3; ++axis) out.set(axis, origin[axis]);
    out.set(3, playing()->originFixed() ? 1.0 : 0.0);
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
    if (!playing()) return code(Result::NotReady);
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
    return code(frameInputs_.publish(*playing()));
}

int LiberaFxEffect::effectiveQualityTier() const noexcept
{
    if (qualityTier_ >= 0) return qualityTier_;
    if (const auto game = qualityTier(); game >= 0) return game;
    const auto* profile = LiberaFxGlobals::get_singleton()->profile.get();
    return profile && profile->defaultTier ? static_cast<int>(*profile->defaultTier) : -1;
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
    result["prepared_host"] = playback_ && playback_->prepared;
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
    if (get_state() == STATE_LOADING) {
        pollLibraries();
        return;
    }
    delta = timeSourceDelta(delta); // #289
    if (!playing()) return;
    // The world reads the camera, the owner and the bones when it steps, after every other node of the frame: an
    // AnimationPlayer below this effect in the tree has not moved the character yet.
#ifdef LIBERAFX_GODOT_TEST_HOOKS
    auto queueSpan = SpanTimer{spanTimes().queue};
#endif
    if (shared_world()->add(*this, delta) == Result::Ok) return;
    dropPlayback(); // no number is no time
    godot::UtilityFunctions::push_error("LIBERA FX ", get_name(), " stops: ", String::utf8(player_->lastMessage().c_str()));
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
    if (host::FrameInputs::needsLight(host) && is_inside_tree()) // #529
        if (auto* viewport = get_viewport()) frameInputs_.setLight(fluid3d::sceneLight(const_cast<LiberaFxEffect&>(*this), *viewport));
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
    runtimeProfileText_.clear();
    if (!path.is_empty() && !godot::FileAccess::file_exists(path)) {
        godot::UtilityFunctions::push_error("LIBERA FX profile not found: ", path);
        return;
    }
    if (!path.is_empty()) {
        const auto text = godot::FileAccess::get_file_as_string(path).utf8();
        runtimeProfileText_.assign(text.get_data(), static_cast<std::size_t>(text.length()));
    }
    offerRuntimeProfile();
}

void LiberaFxEffect::offerRuntimeProfile()
{
    auto& game = LiberaFxGlobals::get_singleton()->profile;
    const auto before = game.revision();
    auto message = std::string{};
    const auto result = game.offer(runtimeProfileText_, static_cast<std::uint64_t>(get_instance_id()), runtimeProfilePath_.utf8().get_data(), message);
    if (!message.empty() && result == Result::Busy) godot::UtilityFunctions::push_warning(String::utf8(message.c_str()));
    else if (!message.empty()) godot::UtilityFunctions::push_error(String::utf8(message.c_str()));
    if (result == Result::InvalidArgument) runtimeProfileText_.clear(); // said
    if (game.revision() != before && game.get())
        for (const auto& warning : game.get()->warnings) godot::UtilityFunctions::push_warning("LIBERA FX profile: ", warning.c_str());
}

void LiberaFxEffect::set_camera_view(const String& view, const NodePath& camera)
{
    const auto name = sharedName(view.utf8().get_data());
    if (!name) return;
    if (camera.is_empty()) cameraViews_.erase(name);
    else cameraViews_[name] = {view, camera};
}

} // namespace liberafx::godot_adapter
