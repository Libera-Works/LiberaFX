// GPU particles and GPU topologies as Point Set sources in Godot (#140). See LiberaFxGodotGpuPointSets.h.
#include "LiberaFxGodotGpuPointSets.h"
#include "LiberaFxGodotShaderCache.h"
#include "LiberaFxGodotGpuDetail.h"
#include "Shaders/LiberaGpuPointSetInstall.h"
#include "Shaders/LiberaGpuPointSetParticles.h"
#include "Shaders/LiberaGpuPointSetTopology.h"
#include "liberafx/engine/PointSets/LbGpuPointSetSource.h"

#include <godot_cpp/classes/rd_shader_source.hpp>
#include <godot_cpp/classes/rd_shader_spirv.hpp>
#include <godot_cpp/variant/callable_custom.hpp>

#include <algorithm>
#include <cstring>
#include <utility>

namespace liberafx::godot_adapter::gpu_detail {

using namespace godot;

namespace {

constexpr auto kLbPointSetPushBytes = 16u; // uint4 Source / Install
enum PointSetKernel : std::uint32_t { ParticleCount, ParticleScan, ParticleWrite, TopologyCount, TopologyScan, TopologyWrite, Install };

// One ring slot's download callback; owns only a weak snapshot, so a late download after release is dropped.
class RegionCallable final : public CallableCustom {
public:
    RegionCallable(const std::shared_ptr<GpuPointSetSnapshot>& snapshot, std::uint32_t slot) : snapshot_(snapshot), slot_(slot) {}
    uint32_t hash() const override { return static_cast<uint32_t>(reinterpret_cast<std::uintptr_t>(this)); }
    String get_as_text() const override { return "LiberaFX GPU Point Set readback"; }
    CompareEqualFunc get_compare_equal_func() const override { return [](const CallableCustom* a, const CallableCustom* b) { return a == b; }; }
    CompareLessFunc get_compare_less_func() const override { return [](const CallableCustom* a, const CallableCustom* b) { return a < b; }; }
    bool is_valid() const override { return true; }
    ObjectID get_object() const override { return ObjectID{}; }
    int get_argument_count(bool& valid) const override
    {
        valid = true;
        return 1;
    }
    void call(const Variant** arguments, int count, Variant&, GDExtensionCallError& error) const override
    {
        error.error = GDEXTENSION_CALL_OK;
        if (count < 1 || arguments[0]->get_type() != Variant::PACKED_BYTE_ARRAY) return;
        if (const auto snapshot = snapshot_.lock())
        {
            const auto bytes = PackedByteArray(*arguments[0]);
            snapshot->received(slot_, reinterpret_cast<const std::uint32_t*>(bytes.ptr()), static_cast<std::size_t>(bytes.size()) / 4u);
        }
    }

private:
    std::weak_ptr<GpuPointSetSnapshot> snapshot_;
    std::uint32_t slot_;
};

auto zeroBuffer(RenderingDevice& device, std::uint64_t words) -> RID
{
    auto zero = PackedByteArray{};
    if (zero.resize(static_cast<std::int64_t>(std::max<std::uint64_t>(words, 1u) * 4u)) != OK) return {};
    zero.fill(0);
    return device.storage_buffer_create(static_cast<std::uint32_t>(zero.size()), zero);
}

auto push(std::uint32_t x, std::uint32_t y, std::uint32_t z, std::uint32_t w) -> PackedByteArray
{
    auto bytes = PackedByteArray{};
    bytes.resize(kLbPointSetPushBytes);
    const std::uint32_t words[4] = {x, y, z, w};
    std::memcpy(bytes.ptrw(), words, sizeof(words));
    return bytes;
}

auto groups(std::uint32_t threads) -> std::uint32_t
{
    return std::max(1u, (threads + 63u) / 64u);
}

auto scopeOf(const Emitter& emitter) -> SpawnableScope
{
    auto scope = SpawnableScope{};
    if (emitter.instanceId != 0)
    {
        scope.kind = SpawnableScopeKind::Instance;
        std::memcpy(scope.containerId, emitter.containerId.data(), 16);
        scope.instanceId = emitter.instanceId;
    }
    return scope;
}

void freeSet(RenderingDevice& device, RID& set)
{
    // Godot frees a uniform set with any resource it references: free only a live set.
    if (set.is_valid() && device.uniform_set_is_valid(set)) device.free_rid(set);
    set = RID{};
}

auto install(RenderingDevice& device, const GpuPointSetPipelines& pipelines, std::int64_t list, GpuPointSetSnapshot& snapshot,
    const RID& worldFields) -> bool
{
    auto found = std::find_if(snapshot.installs.begin(), snapshot.installs.end(),
        [&](const auto& item) { return item.worldFields == worldFields; });
    if (found != snapshot.installs.end() && !device.uniform_set_is_valid(found->uniforms))
    {
        snapshot.installs.erase(found);
        found = snapshot.installs.end();
    }
    if (found == snapshot.installs.end())
    {
        auto bindings = TypedArray<RDUniform>{};
        bindings.append(gpu_runtime_detail::storageUniform(0, snapshot.region));
        bindings.append(gpu_runtime_detail::storageUniform(1, worldFields));
        const auto uniforms = device.uniform_set_create(bindings, pipelines.shaders[Install], 0);
        if (!uniforms.is_valid()) return false;
        snapshot.installs.push_back({worldFields, uniforms, false});
        found = snapshot.installs.end() - 1;
    }
    found->used = true;
    device.compute_list_bind_compute_pipeline(list, pipelines.pipelines[Install]);
    device.compute_list_bind_uniform_set(list, found->uniforms, 0);
    device.compute_list_set_push_constant(list, push(snapshot.config.set, snapshot.config.regionWords, 0, 0), kLbPointSetPushBytes);
    device.compute_list_dispatch(list, groups(snapshot.config.regionWords), 1, 1);
    return true;
}

// The buffers and the three sets of a publish whose source `bindings(kernel)` binds. Null: they could not be made.
template <typename Bindings>
auto createSnapshot(RenderingDevice& device, const GpuPointSetPipelines& pipelines, const GpuPointSetPublishConfig& config,
    std::uint32_t first, const Bindings& bindings) -> std::shared_ptr<GpuPointSetSnapshot>
{
    auto snapshot = std::make_shared<GpuPointSetSnapshot>();
    snapshot->config = config;
    snapshot->region = zeroBuffer(device, config.regionWords);
    snapshot->scratch = zeroBuffer(device, config.scratchWords);
    auto made = snapshot->region.is_valid() && snapshot->scratch.is_valid();
    for (auto kernel = 0u; made && kernel < 3u; ++kernel)
    {
        snapshot->uniforms[kernel] = device.uniform_set_create(bindings(*snapshot), pipelines.shaders[first + kernel], 0);
        made = snapshot->uniforms[kernel].is_valid();
    }
    if (made) return snapshot;
    auto failed = std::vector<std::shared_ptr<GpuPointSetSnapshot>>{snapshot};
    releasePointSetPublishes(device, failed);
    return nullptr;
}

auto particleBindings(const RID& particles, const GpuPointSetSnapshot& snapshot) -> TypedArray<RDUniform>
{
    auto bindings = TypedArray<RDUniform>{};
    bindings.append(gpu_runtime_detail::storageUniform(0, particles));
    bindings.append(gpu_runtime_detail::storageUniform(1, snapshot.region));
    bindings.append(gpu_runtime_detail::storageUniform(2, snapshot.scratch));
    return bindings;
}

} // namespace

void GpuPointSetSnapshot::received(std::uint32_t slot, const std::uint32_t* words, std::size_t count)
{
    std::lock_guard<std::mutex> guard(lock);
    const auto dropped = slot < Ring && std::exchange(forgotten[slot], false);
    if (slot < Ring) pending[slot] = false;
    if (dropped || count < config.regionWords) return;
    latest.assign(words, words + config.regionWords);
    fresh = true;
}

auto GpuPointSetSnapshot::consume(std::vector<std::uint32_t>& out) -> bool
{
    std::lock_guard<std::mutex> guard(lock);
    if (!fresh) return false;
    out = latest;
    fresh = false;
    return true;
}

void GpuPointSetSnapshot::forget(std::vector<std::uint32_t>& out)
{
    if (config.particles()) gpu_point_set::publishParticles(nullptr, 0, config.points, out, config.events);
    else gpu_point_set::publishTopology(nullptr, 0, nullptr, 0, config.slots, config.points, config.primitives, out);
    std::lock_guard<std::mutex> guard(lock);
    forgotten = pending;
    fresh = false;
}

auto clearPointSetPublishes(RenderingDevice& device, Emitter& emitter) -> bool
{
    auto& resources = emitter.particleResources();
    for (const auto& snapshot : resources.pointSetSnapshots)
    {
        if (device.buffer_clear(snapshot->region, 0, snapshot->config.regionWords * 4u) != OK) return false;
        if (snapshot->config.particles()) continue;
        const auto& counters = resources.topologies[snapshot->config.topology].counters;
        if (device.buffer_clear(counters, 0, 32) != OK) return false;
    }
    return true;
}

auto GpuPointSetPipelines::create(RenderingDevice& device, String& error) -> Result
{
    using namespace liberafx::gpu::shaders;
    const char* sources[count] = {kLbGpuPointSetParticlesCount, kLbGpuPointSetParticlesScan, kLbGpuPointSetParticlesWrite,
        kLbGpuPointSetTopologyCount, kLbGpuPointSetTopologyScan, kLbGpuPointSetTopologyWrite, kLbGpuPointSetInstall};
    const char* names[count] = {"GPU Point Set particles Count", "GPU Point Set particles Scan", "GPU Point Set particles Write",
        "GPU Point Set topology Count", "GPU Point Set topology Scan", "GPU Point Set topology Write", "GPU Point Set Install"};
    for (auto index = 0u; index < count; ++index)
    {
        if (!liberafx::godot_adapter::sharedCompute(device, sources[index], String("LiberaFX ") + names[index], shaders[index], pipelines[index], error))
            return Result::NotReady;
    }
    return Result::Ok;
}

auto preparePointSetPipelines(RenderingDevice& device, GpuPointSetPipelines& pipelines, const std::vector<Emitter>& emitters,
    const std::vector<EmitterTemplate>& templates, String& error) -> Result
{
    const auto publishes = [](const EmitterConfig& config) { return !config.pointSetPublishes.empty(); };
    const auto any = std::any_of(emitters.begin(), emitters.end(), publishes) ||
        std::any_of(templates.begin(), templates.end(), [&](const auto& definition) {
            return std::any_of(definition.emitters.begin(), definition.emitters.end(), publishes); });
    return any && !pipelines.ready() ? pipelines.create(device, error) : Result::Ok;
}

auto setupPointSetPublishes(RenderingDevice& device, const GpuPointSetPipelines& pipelines, Emitter& emitter, String& error) -> Result
{
    auto& out = emitter.particleResources().pointSetSnapshots;
    out.clear();
    if (emitter.pointSetPublishes.empty()) return Result::Ok;
    if (!pipelines.ready() || !emitter.particles.is_valid())
        return fail(error, "The GPU Point Set pipelines are not ready", Result::NotReady);
    const auto& topologies = emitter.particleResources().topologies;
    for (const auto& config : emitter.pointSetPublishes)
    {
        const GpuTopologyResources* topology = nullptr;
        if (!config.particles())
        {
            if (config.topology >= topologies.size())
                return fail(error, "A GPU Point Set names a topology this system does not build", Result::InvalidBinary);
            topology = &topologies[config.topology];
        }
        const auto slots = topology ? topology->pointCapacity : emitter.capacity * gpu_point_set::publishCopies(config.events);
        if (config.slots != slots || config.regionWords != gpu_point_set::regionWords(config.points, config.primitives, gpu_point_set::publishColumns(config.events)) ||
            config.scratchWords != gpu_point_set::scratchWords(slots, topology ? slots : 0u))
            return fail(error, "A GPU Point Set's sizes do not match its source", Result::InvalidBinary);
        auto snapshot = createSnapshot(device, pipelines, config, topology ? TopologyCount : ParticleCount, [&](const GpuPointSetSnapshot& made) {
            if (!topology) return particleBindings(gpu_point_set::eventKinds(config.events) != 0 ? emitter.events : emitter.particles, made);
            auto bindings = TypedArray<RDUniform>{};
            bindings.append(gpu_runtime_detail::storageUniform(0, topology->points));
            bindings.append(gpu_runtime_detail::storageUniform(1, topology->segments));
            bindings.append(gpu_runtime_detail::storageUniform(2, topology->counters));
            bindings.append(gpu_runtime_detail::storageUniform(3, made.region));
            bindings.append(gpu_runtime_detail::storageUniform(4, made.scratch));
            return bindings;
        });
        if (!snapshot)
        {
            releasePointSetPublishes(device, out);
            return fail(error, "Could not allocate a GPU Point Set snapshot", Result::InsufficientWork);
        }
        out.push_back(std::move(snapshot));
    }
    return Result::Ok;
}

auto recordPointSetSnapshot(RenderingDevice& device, const GpuPointSetPipelines& pipelines, GpuPointSetSnapshot& snapshot) -> bool
{
    const auto& config = snapshot.config;
    const auto particles = config.particles();
    const auto chunks = gpu_point_set::chunks(config.slots);
    const auto constants = particles ? push(config.slots, config.points, chunks, config.events)
                                     : push(config.slots, config.points, config.primitives, chunks);
    const auto first = particles ? ParticleCount : TopologyCount;
    const auto list = device.compute_list_begin();
    if (list < 0) return false;
    for (auto kernel = 0u; kernel < 3u; ++kernel)
    {
        device.compute_list_bind_compute_pipeline(list, pipelines.pipelines[first + kernel]);
        device.compute_list_bind_uniform_set(list, snapshot.uniforms[kernel], 0);
        device.compute_list_set_push_constant(list, constants, kLbPointSetPushBytes);
        // Count and Write: one thread a chunk of 64 slots; Scan: one thread.
        device.compute_list_dispatch(list, kernel == 1u ? 1u : groups(chunks), 1, 1);
        if (kernel < 2u) device.compute_list_add_barrier(list);
    }
    device.compute_list_end();
    return true;
}

auto recordPointSetPublishes(RenderingDevice& device, const GpuPointSetPipelines& pipelines, std::vector<Emitter>& emitters,
    const std::vector<GpuFluidPointSet*>& fluids) -> bool
{
    auto any = false;
    for (auto* fluid : fluids)
    {
        if (!fluid->records.is_valid()) continue;
        if (!fluid->snapshot)
        {
            if (!pipelines.ready()) return false;
            fluid->snapshot = createSnapshot(device, pipelines, fluid->config, ParticleCount,
                [&](const GpuPointSetSnapshot& made) { return particleBindings(fluid->records, made); });
        }
        if (!fluid->snapshot || !recordPointSetSnapshot(device, pipelines, *fluid->snapshot)) return false;
        any = true;
    }
    for (auto& source : emitters)
    {
        for (const auto& shared : source.particleResources().pointSetSnapshots)
        {
            auto& snapshot = *shared;
            any = true;
            if (source.qualityStopped) // #549: an empty set for as long as it is off
            {
                if (!source.stopCleared && !clearPointSetPublishes(device, source)) return false;
                continue;
            }
            // The source as it was at the end of the previous frame: nothing of this frame has stepped yet.
            if (!recordPointSetSnapshot(device, pipelines, snapshot)) return false;
            if (!snapshot.readBack.load()) continue;
            auto slot = -1;
            {
                std::lock_guard<std::mutex> guard(snapshot.lock);
                for (auto index = 0u; index < GpuPointSetSnapshot::Ring && slot < 0; ++index)
                    if (!snapshot.pending[index])
                    {
                        snapshot.pending[index] = true;
                        slot = static_cast<int>(index);
                    }
            }
            if (slot < 0) continue; // every download in flight: skip, never wait
            if (device.buffer_get_data_async(snapshot.region, Callable(memnew(RegionCallable(shared, static_cast<std::uint32_t>(slot)))),
                    0, snapshot.config.regionWords * 4u) != OK)
            {
                std::lock_guard<std::mutex> guard(snapshot.lock);
                snapshot.pending[slot] = false;
                return false;
            }
            ++snapshot.queued;
        }
    }
    if (!any) return true;
    // Installs: every GPU system of the source's scope instance that has World Field data (it may be the source itself).
    const auto list = device.compute_list_begin();
    if (list < 0) return false;
    auto ok = true;
    const auto installAll = [&](GpuPointSetSnapshot& snapshot, const auto& source) {
        for (auto& item : snapshot.installs) item.used = false;
        for (auto& reader : emitters)
        {
            const auto& resources = reader.particleResources();
            if (reader.instanceId != source.instanceId || reader.containerId != source.containerId ||
                resources.worldFieldWords == 0 || !resources.worldFields.is_valid())
                continue;
            ok = ok && install(device, pipelines, list, snapshot, resources.worldFields);
        }
    };
    const auto dropUnused = [&](GpuPointSetSnapshot& snapshot) {
        auto& installs = snapshot.installs;
        for (auto& item : installs)
            if (!item.used) freeSet(device, item.uniforms);
        installs.erase(std::remove_if(installs.begin(), installs.end(), [](const auto& item) { return !item.uniforms.is_valid(); }),
            installs.end());
    };
    for (auto& source : emitters)
        for (const auto& shared : source.particleResources().pointSetSnapshots) installAll(*shared, source);
    for (const auto* fluid : fluids)
        if (fluid->snapshot) installAll(*fluid->snapshot, *fluid);
    device.compute_list_end();
    for (auto& source : emitters)
        for (const auto& shared : source.particleResources().pointSetSnapshots) dropUnused(*shared);
    for (const auto* fluid : fluids)
        if (fluid->snapshot) dropUnused(*fluid->snapshot);
    return ok;
}

void releaseFluidPointSet(RenderingDevice& device, GpuFluidPointSet& fluid)
{
    if (fluid.snapshot)
    {
        auto snapshots = std::vector<std::shared_ptr<GpuPointSetSnapshot>>{std::move(fluid.snapshot)};
        releasePointSetPublishes(device, snapshots);
    }
    fluid.snapshot.reset();
    fluid.records = RID{}; // the owner frees it
}

void releasePointSetPublishes(RenderingDevice& device, std::vector<std::shared_ptr<GpuPointSetSnapshot>>& snapshots)
{
    for (auto& snapshot : snapshots)
    {
        if (!snapshot) continue;
        for (auto& item : snapshot->installs) freeSet(device, item.uniforms);
        snapshot->installs.clear();
        for (auto& uniforms : snapshot->uniforms) freeSet(device, uniforms);
        for (auto* resource : {&snapshot->region, &snapshot->scratch})
        {
            if (resource->is_valid()) device.free_rid(*resource);
            *resource = RID{};
        }
    }
    snapshots.clear(); // pending downloads find no snapshot and are dropped
}

auto handOffPointSets(SpawnableHost& host, std::vector<Emitter>& emitters, String& error) -> Result
{
    auto region = std::vector<std::uint32_t>{};
    for (auto& emitter : emitters)
    {
        const auto scope = scopeOf(emitter);
        for (const auto& shared : emitter.particleResources().pointSetSnapshots)
        {
            auto& snapshot = *shared;
            auto wanted = false;
            const auto asked = host.gpuPointSetReadBack(scope, snapshot.config.set, wanted);
            if (asked != Result::Ok && asked != Result::InvalidHandle)
                return fail(error, "Cannot ask whether CPU readers read a GPU Point Set", asked);
            snapshot.readBack.store(asked == Result::Ok && wanted);
            // Regions arrive 2-3 frames late; one nobody reads any more is dropped. #549: a source that stops hands an empty one.
            if (emitter.qualityStopped && !emitter.stopCleared) snapshot.forget(region);
            else if (!snapshot.consume(region)) continue;
            if (!snapshot.readBack.load()) continue;
            const auto handed = host.setGpuPointSet(scope, snapshot.config.set, region.data(), region.size());
            if (handed != Result::Ok)
                return fail(error, "Cannot hand a read-back GPU Point Set to CPU readers", handed);
            ++snapshot.handedOver;
        }
    }
    return Result::Ok;
}

} // namespace liberafx::godot_adapter::gpu_detail
