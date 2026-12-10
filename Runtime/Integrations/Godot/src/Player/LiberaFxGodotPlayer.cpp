// LiberaEffectPlayer playback: package play/advance/stop, the shared frame, time, camera and statistics.
#include "LiberaFxGodotPlayer.h"
#include "LiberaFxGodotPostProcess.h"
#include "LiberaFxGodotRenderTarget.h"
#include "LiberaFxGodotFluidPool.h"
#include <godot_cpp/classes/file_access.hpp>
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

    auto package = SpawnablePackage{};
    auto result = liberafx::loadSpawnablePackage(packageBytes.ptr(),
        static_cast<std::size_t>(packageBytes.size()), package);
    if (result != Result::Ok) {
        return code(result);
    }
    if (runtimeProfile_) {
        // #123: the profile's fluidMemoryMiB caps the process-wide fluid grid pool (live + idle).
        const auto tier = qualityTier_ >= 0 ? static_cast<liberafx::HostQualityTier>(qualityTier_)
            : runtimeProfile_->defaultTier.value_or(liberafx::HostQualityTier::High);
        if (const auto mebibytes = runtimeProfile_->limit(liberafx::profile::Limit::FluidMemoryMiB, tier))
            fluid_pool::setCapacity(*mebibytes * 1024 * 1024);
    }
    auto candidate = std::make_unique<Playback>();
    result = PackageGpuRenderer::create(package, textureBindings_, candidate->gpu, gpuError_,
        [this](const godot::Dictionary& model, godot::Ref<godot::Mesh>& mesh, std::vector<GpuModelInput>& inputs) {
            return PackageRenderRenderer::prepareModelMesh(model, meshBindings_, textureBindings_, materialBindings_, mesh,
                inputs);
        },
        [this](const godot::Dictionary& renderer, sprites::MaterialChoice& choice) {
            return PackageRenderRenderer::prepareSpriteMaterial(renderer, textureBindings_, materialBindings_, choice);
        });
    if (result == Result::Ok) {
        result = PackageRenderRenderer::create(package, meshBindings_, textureBindings_, materialBindings_,
            candidate->renderer, candidate->gpu.get());
    }
    if (result != Result::Ok) {
        return code(result);
    }
    auto options = SpawnableHostOptions{};
    if (runtimeProfile_) {
        liberafx::profile::apply(*runtimeProfile_, qualityTier_ >= 0 ? static_cast<liberafx::HostQualityTier>(qualityTier_)
            : runtimeProfile_->defaultTier.value_or(liberafx::HostQualityTier::High), options);
    }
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
        packageBytes.ptr(), static_cast<std::size_t>(packageBytes.size()), options, candidate->packageHost,
        projectNodes.descriptors, projectNodes.count);
    if (result == Result::NotReady) {
        auto ordinary = std::unique_ptr<SpawnableHost>{};
        result = SpawnableHost::create(std::move(package), options, projectNodes.descriptors, projectNodes.count, ordinary);
        if (result == Result::Ok) { candidate->packageHost.reset(ordinary.release()); }
    }
    if (result == Result::Ok) result = candidate->packageHost->setCoordinateBasis(coordinateBasis_);
    if (result == Result::Ok) result = candidate->packageHost->setTimeScale(timeScale_);
    if (result == Result::Ok) result = supplyPointSetMeshes(*candidate->packageHost);
    if (result == Result::Ok) {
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
        set_process(true);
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
        // Godot has no single built-in Effects Quality tier: the game sets quality_tier; until then it is Unprovided.
        result = playback_->packageHost->setHostQuality(liberafx::HostQualitySnapshot{
            qualityTier_ < 0 ? liberafx::HostQualityAvailability::Unprovided : liberafx::HostQualityAvailability::Known,
            qualityTier_ < 0 ? liberafx::HostQualityTier::Low : static_cast<liberafx::HostQualityTier>(qualityTier_),
            liberafx::HostQualitySource::HostPolicy,
            ++hostQualitySerial_
        });
        if (result != Result::Ok) {
            return code(result);
        }
        result = playback_->packageHost->advance(elapsed, delta);
        report_drops(*playback_->packageHost);
        return complete_shared(generation, elapsed, result);
    }
    return code(Result::NotReady);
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
    const auto result = shared_world()->prepared.prepare(bytes.ptr(), static_cast<std::size_t>(bytes.size()), options);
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
        if (result == Result::Ok) {
            const auto clock = playback_->packageHost->timeSnapshot();
            playback_->elapsed = elapsed;
            if (playback_->renderer) {
                playback_->renderer->setSkipUnseenDraws(skipUnseenDraws_);
                result = playback_->renderer->advance(*playback_->packageHost, clock.effectTime, playback_->gpu.get(), gpuError_);
                if (result != Result::Ok) {
                    if (!gpuError_.is_empty()) {
                        stop();
                    }
                    return code(result);
                }
                if (playback_->gpu) {
                    // #109: GPU Scalability follows the same tier as the host (not provided reads High).
                    playback_->gpu->setQualityTier(qualityTier_);
                    playback_->gpu->setSkipUnseenDraws(skipUnseenDraws_);
                    result = playback_->gpu->advance(*playback_->packageHost, clock.effectTime, clock.effectDelta,
                        gpuError_, gpuSpawnPerSecond_);
                    if (result != Result::Ok) {
                        stop();
                        return code(result);
                    }
                    playback_->gpu->submitRenderTargets(); // #131: GPU sprites under Render Texture targets
                }
            }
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

// Editor preview motion moves the owner, as Unity and Unreal move the preview actor. It reaches the effect
// only through its Owner Matrix: the owner's transform never places a draw implicitly (#92), so an effect
// without an Owner Matrix node does not move.
int LiberaEffectPlayer::set_preview_offset(const PackedFloat64Array& values)
{
    if (!Thread::is_main_thread() || !playback_ || !playback_->packageHost) return code(Result::NotReady);
    if (values.size() != 3) return code(Result::InvalidArgument);
    auto lanes = std::array<double,3>{values[0], values[1], values[2]};
    for (const auto value : lanes) if (!std::isfinite(value) || std::abs(value) > 1000) return code(Result::InvalidArgument);
    const auto result = convertCoordinates(coordinateBasis_, SpatialValueKind::Position, true, lanes.data(), 3, lanes.data());
    if (result != Result::Ok) return code(result);
    previewOffset_ = godot::Vector3(lanes[0], lanes[1], lanes[2]);
    return code(publishOwnerMatrix(*playback_->packageHost));
}

// Owner Matrix (#92): the nearest Node3D ancestor's global transform (the world origin without one), moved
// by the preview offset in its own frame. Written before every advance; set_owner_matrix is overwritten.
Result LiberaEffectPlayer::publishOwnerMatrix(SpawnableHost& host) const
{
    // Post Process Screens (#112) also need the owner: their distance and screen falloffs are measured from it.
    const auto& ports = host.package().gameIoPorts;
    const auto hasOwnerPort = std::any_of(ports.begin(), ports.end(), [](const auto& port) {
        return static_cast<NamedIoKind>(port.kind) == NamedIoKind::OwnerMatrix;
    });
    const auto hasPostProcess = std::any_of(ports.begin(), ports.end(), [](const auto& port) {
        return static_cast<NamedIoKind>(port.kind) == NamedIoKind::PostProcess;
    });
    if (!hasOwnerPort && !hasPostProcess) {
        return Result::Ok;
    }
    auto owner = godot::Transform3D{};
    auto* ancestor = get_parent();
    while (ancestor && !Object::cast_to<godot::Node3D>(ancestor) && !Object::cast_to<godot::Viewport>(ancestor))
        ancestor = ancestor->get_parent();
    if (const auto* spatial = Object::cast_to<godot::Node3D>(ancestor); spatial && spatial->is_inside_tree())
        owner = spatial->get_global_transform();
    owner.origin += owner.basis.xform(previewOffset_);
    double matrix[16]{};
    for (auto row = 0; row < 3; ++row) {
        for (auto column = 0; column < 3; ++column) matrix[row * 4 + column] = owner.basis.rows[row][column];
        matrix[row * 4 + 3] = owner.origin[row];
    }
    matrix[15] = 1;
    const auto result = host.setOwnerMatrix(matrix, 16);
    // A Forced root no longer reads inputs. Without an Owner Matrix port the host still keeps the owner for the
    // Post Process falloffs and reports NodeNotFound.
    if (result == Result::NotReady || (!hasOwnerPort && result == Result::NodeNotFound)) {
        return Result::Ok;
    }
    return result;
}

godot::Dictionary LiberaEffectPlayer::get_render_stats() const
{
    auto result = playback_ && playback_->renderer
        ? playback_->renderer->renderStats() : godot::Dictionary{};
    result["simulation_shared_frame_effects"] = sharedFrameEffects_;
    result["simulation_workers"] = sharedFrameWorkers_;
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
    const auto cpuPlayback = playback_ && playback_->packageHost &&
        hasCpuPrograms(playback_->packageHost->package());
    if (playback_ && playback_->packageHost && playback_->packageHost->supportsSharedExecution())
    {
        const auto time = playback_->elapsed + delta;
        const auto input = updateCurrentCamera(*playback_->packageHost);
        if (input == Result::Ok && std::isfinite(time) && delta >= 0 &&
            shared_world()->queue(*this, playbackGeneration_, time, delta)) { return; }
    }
    const auto result = advance(delta);
    if (cpuPlayback && result != code(Result::Ok)) {
        godot::UtilityFunctions::push_error(
            String("Libera FX CPU package advance failed: ") + String::num_int64(result));
        set_process(false);
    }
}

Result LiberaEffectPlayer::updateCurrentCamera(SpawnableHost& host) const
{
    auto* camera = static_cast<Camera3D*>(nullptr);
    if (!cameraPath_.is_empty()) {
        camera = godot::Object::cast_to<Camera3D>(get_node_or_null(cameraPath_));
    }
    if (!camera) {
        auto* viewport = get_viewport();
        if (viewport) {
            camera = viewport->get_camera_3d();
        }
    }
    auto result = publishLiberaCameraViews(host, [&](const std::string& view) -> Camera3D* {
        if (view == "Game") return camera;
        if (view == "Menu" && !menuCameraPath_.is_empty())
            return godot::Object::cast_to<Camera3D>(get_node_or_null(menuCameraPath_));
        const auto found = cameraViews_.find(view);
        return found == cameraViews_.end() ? nullptr : godot::Object::cast_to<Camera3D>(get_node_or_null(found->second));
    }, &lastViewPositions_, cameraCutDistance_);
    if (result == Result::Ok) result = publishOwnerMatrix(host);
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
    if (qualityTier_ < 0 && parsed.defaultTier) qualityTier_ = static_cast<int>(*parsed.defaultTier);
    runtimeProfile_ = std::move(parsed);
}

void LiberaEffectPlayer::report_drops(const liberafx::SpawnableHost& host)
{
    // #109 counted drops: warn once per kind when this effect first drops work; it keeps running.
    const auto drops = host.cpuParticleDrops();
    const uint64_t counts[3] = {drops.spawns, drops.events, drops.signals};
    static const char* kinds[3] = {"particle spawns (capacity)", "particle events (queue)", "particle signals (queue)"};
    for (int kind = 0; kind < 3; ++kind) {
        if (counts[kind] == 0 || (reportedDrops_ & (1u << kind))) continue;
        reportedDrops_ |= static_cast<uint8_t>(1u << kind);
        godot::UtilityFunctions::push_warning("LIBERA FX ", get_name(), ": dropped ", static_cast<int64_t>(counts[kind]), " ",
            kinds[kind], ". Raise the capacity or lower the rate.");
    }
}

void LiberaEffectPlayer::set_camera_view(const String& view, const NodePath& camera)
{
    const auto name = std::string(view.utf8().get_data());
    if (name.empty()) return;
    if (camera.is_empty()) cameraViews_.erase(name);
    else cameraViews_[name] = camera;
}

} // namespace liberafx::godot_adapter
