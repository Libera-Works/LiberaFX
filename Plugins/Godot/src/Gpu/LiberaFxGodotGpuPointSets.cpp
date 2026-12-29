// GPU particles and GPU topologies as Point Set sources in Godot (#140). See LiberaFxGodotGpuPointSets.h.
#include "LiberaFxGodotGpuPointSets.h"
#include "LiberaFxGodotGpuDetail.h"
#include "liberafx/engine/PointSets/LbGpuPointSetSource.h"

#include <godot_cpp/variant/callable_custom.hpp>

#include <algorithm>
#include <cstring>
#include <utility>

namespace liberafx::godot_adapter::gpu_detail {

using namespace godot;

namespace {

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

// The buffers of a publish of `sources`. Null: they could not be made.
auto createSnapshot(RenderingDevice& device, const GpuPointSetPublishConfig& config, const std::array<RID, 3>& sources)
    -> std::shared_ptr<GpuPointSetSnapshot>
{
    auto snapshot = std::make_shared<GpuPointSetSnapshot>();
    snapshot->config = config;
    snapshot->sources = sources;
    snapshot->region = zeroBuffer(device, config.regionWords);
    snapshot->scratch = zeroBuffer(device, config.scratchWords);
    if (snapshot->region.is_valid() && snapshot->scratch.is_valid()) return snapshot;
    auto failed = std::vector<std::shared_ptr<GpuPointSetSnapshot>>{snapshot};
    releasePointSetPublishes(device, failed);
    return nullptr;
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
    auto result = particles.create(device, gpu_work::Module::PointSetParticles, error);
    if (result == Result::Ok) result = topology.create(device, gpu_work::Module::PointSetTopology, error);
    if (result == Result::Ok) result = install.create(device, gpu_work::Module::PointSetInstall, error);
    return result;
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
        const auto sources = topology ? std::array<RID, 3>{topology->points, topology->segments, topology->counters}
                                      : std::array<RID, 3>{gpu_point_set::eventKinds(config.events) != 0 ? emitter.events : emitter.particles, RID{}, RID{}};
        auto snapshot = createSnapshot(device, config, sources);
        if (!snapshot)
        {
            releasePointSetPublishes(device, out);
            return fail(error, "Could not allocate a GPU Point Set snapshot", Result::InsufficientWork);
        }
        if (config.particles() && gpu_point_set::eventKinds(config.events) == 0) snapshot->particleLayout = emitter.particleLayout;
        out.push_back(std::move(snapshot));
    }
    return Result::Ok;
}

auto recordPointSetSnapshot(RenderingDevice& device, const GpuPointSetPipelines& pipelines, GpuPointSetSnapshot& snapshot) -> bool
{
    const auto& config = snapshot.config;
    static thread_local auto builder = gpu_work::Builder{};
    builder.reset();
    auto unused = RID{};
    if (config.particles())
    {
        auto input = gpu_work::PointSetParticlesInput{};
        input.slots = config.slots;
        input.points = config.points;
        input.events = config.events;
        input.particleLayout = snapshot.particleLayout;
        gpu_work::addPointSetParticles(builder, input, {0, 1, 2});
        const RID given[]{snapshot.sources[0], snapshot.region, snapshot.scratch};
        return recordGpuWork(device, pipelines.particles, builder.view(), given, 3, snapshot.kept, gpu_work::kLbUnbound, unused);
    }
    auto input = gpu_work::PointSetTopologyInput{};
    input.slots = config.slots;
    input.points = config.points;
    input.primitives = config.primitives;
    gpu_work::addPointSetTopology(builder, input, {0, 1, 2, 3, 4});
    const RID given[]{snapshot.sources[0], snapshot.sources[1], snapshot.sources[2], snapshot.region, snapshot.scratch};
    return recordGpuWork(device, pipelines.topology, builder.view(), given, 5, snapshot.kept, gpu_work::kLbUnbound, unused);
}

auto recordPointSetPublishes(RenderingDevice& device, GpuPointSetPipelines& pipelines, std::vector<Emitter>& emitters,
    const std::vector<GpuFluidPointSet*>& fluids) -> bool
{
    auto any = false;
    for (auto* fluid : fluids)
    {
        if (!fluid->records.is_valid()) continue;
        if (!fluid->snapshot)
        {
            if (!pipelines.ready()) return false;
            fluid->snapshot = createSnapshot(device, fluid->config, {fluid->records, RID{}, RID{}});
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
    static thread_local auto builder = gpu_work::Builder{};
    static thread_local auto given = std::vector<RID>{};
    builder.reset();
    given.clear();
    const auto installAll = [&](const GpuPointSetSnapshot& snapshot, const auto& source) {
        const auto region = static_cast<std::uint32_t>(given.size());
        given.push_back(snapshot.region);
        for (const auto& reader : emitters)
        {
            const auto& resources = reader.particleResources();
            if (reader.instanceId != source.instanceId || reader.containerId != source.containerId ||
                resources.worldFieldWords == 0 || !resources.worldFields.is_valid())
                continue;
            gpu_work::addPointSetInstall(builder, snapshot.config.set, snapshot.config.regionWords, region, static_cast<std::uint32_t>(given.size()));
            given.push_back(resources.worldFields);
        }
    };
    for (auto& source : emitters)
        for (const auto& shared : source.particleResources().pointSetSnapshots) installAll(*shared, source);
    for (const auto* fluid : fluids)
        if (fluid->snapshot) installAll(*fluid->snapshot, *fluid);
    const auto list = builder.view();
    if (list.dispatchCount == 0) return true; // nobody on the GPU reads them
    auto unused = RID{};
    return recordGpuWork(device, pipelines.install, list, given.data(), static_cast<std::uint32_t>(given.size()), pipelines.installs, gpu_work::kLbUnbound,
        unused);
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
        snapshot->kept.release(device);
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
