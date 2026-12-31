// GPU particles and GPU topologies as Point Set sources in Godot (#140). See LiberaFxGodotGpuPointSets.h.
#include "LiberaFxGodotGpuPointSets.h"
#include "LiberaFxGodotGpuDetail.h"
#include "liberafx/engine/PointSets/LbGpuPointSetSource.h"

#include <algorithm>
#include <utility>

namespace liberafx::godot_adapter::gpu_detail {

using namespace godot;

namespace {

auto zeroBuffer(RenderingDevice& device, std::uint64_t words) -> RID
{
    auto zero = PackedByteArray{};
    if (zero.resize(static_cast<std::int64_t>(std::max<std::uint64_t>(words, 1u) * 4u)) != OK) return {};
    zero.fill(0);
    return device.storage_buffer_create(static_cast<std::uint32_t>(zero.size()), zero);
}

// A publish of `sources`. Null: it could not be made.
auto createSnapshot(RenderingDevice& device, std::shared_ptr<const gpu_payload::PointSetPublish> config, const std::array<RID, 3>& sources)
    -> std::shared_ptr<GpuPointSetSnapshot>
{
    auto snapshot = std::make_shared<GpuPointSetSnapshot>();
    snapshot->source = gpu::GpuSource::pointSet(gpu::loneReadbacks(), *config);
    snapshot->sources = sources;
    snapshot->region = zeroBuffer(device, config->regionWords);
    snapshot->scratch = zeroBuffer(device, config->scratchWords);
    snapshot->config = std::move(config);
    if (snapshot->source && snapshot->region.is_valid() && snapshot->scratch.is_valid()) return snapshot;
    auto failed = std::vector<std::shared_ptr<GpuPointSetSnapshot>>{snapshot};
    releasePointSetPublishes(device, failed);
    return nullptr;
}

} // namespace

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
    const auto publishes = [](const EmitterConfig& config) { return !config.simulated().pointSetPublishes.empty(); };
    const auto any = std::any_of(emitters.begin(), emitters.end(), publishes) ||
        std::any_of(templates.begin(), templates.end(), [&](const auto& definition) {
            return std::any_of(definition.emitters.begin(), definition.emitters.end(), publishes); });
    return any && !pipelines.ready() ? pipelines.create(device, error) : Result::Ok;
}

auto setupPointSetPublishes(RenderingDevice& device, const GpuPointSetPipelines& pipelines, Emitter& emitter, String& error) -> Result
{
    auto& out = emitter.particleResources().pointSetSnapshots;
    out.clear();
    const auto& publishes = emitter.simulated().pointSetPublishes;
    if (publishes.empty()) return Result::Ok;
    if (!pipelines.ready() || !emitter.particles.is_valid())
        return fail(error, "The GPU Point Set pipelines are not ready", Result::NotReady);
    const auto& topologies = emitter.particleResources().topologies;
    for (const auto& config : publishes)
    {
        const auto built = config.topology != gpu_payload::kLbNoTopologyDraw;
        if (built && config.topology >= topologies.size())
            return fail(error, "A GPU Point Set names a topology this system does not build", Result::InvalidBinary);
        const auto* topology = built ? &topologies[config.topology] : nullptr;
        const auto events = gpu_point_set::eventKinds(config.events) != 0;
        const auto sources = topology ? std::array<RID, 3>{topology->points, topology->segments, topology->counters}
                                      : std::array<RID, 3>{events ? emitter.events : emitter.particles, RID{}, RID{}};
        auto snapshot = createSnapshot(device, {emitter.payload, &config}, sources);
        if (!snapshot)
        {
            releasePointSetPublishes(device, out);
            return fail(error, "Could not allocate a GPU Point Set snapshot", Result::InsufficientWork);
        }
        if (!topology && !events) snapshot->particleLayout = emitter.particleLayout;
        out.push_back(std::move(snapshot));
    }
    return Result::Ok;
}

auto recordPointSetSnapshot(RenderingDevice& device, const GpuPointSetPipelines& pipelines, GpuPointSetSnapshot& snapshot, bool last) -> bool
{
    static thread_local auto builder = gpu_work::Builder{};
    builder.reset();
    const auto particles = snapshot.particles();
    if (particles) snapshot.source->addPointSet(builder, gpu_work::PointSetParticlesBuffers{0, 3, 4}, snapshot.particleLayout, last);
    else snapshot.source->addPointSet(builder, gpu_work::PointSetTopologyBuffers{0, 1, 2, 3, 4}, last);
    const auto list = builder.view();
    if (list.resourceCount == 0) return true; // it is stopped, and its set is empty already
    const RID given[]{snapshot.sources[0], snapshot.sources[1], snapshot.sources[2], snapshot.region, snapshot.scratch};
    auto unused = RID{};
    return recordGpuWork(device, particles ? pipelines.particles : pipelines.topology, list, given, 5, snapshot.kept, gpu_work::kLbUnbound, unused);
}

auto recordPointSetPublishes(RenderingDevice& device, GpuPointSetPipelines& pipelines, std::vector<Emitter>& emitters,
    const std::vector<GpuFluidPointSet*>& fluids, bool last) -> bool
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
            // The source as it was at the end of the previous frame: nothing of this frame has stepped yet.
            if (!recordPointSetSnapshot(device, pipelines, snapshot, last)) return false;
            // #549: a system that stops loses the lines it built, too.
            if (source.qualityStopped && !source.stopCleared && !snapshot.particles() && device.buffer_clear(snapshot.sources[2], 0, 32) != OK) return false;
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
            gpu_work::addPointSetInstall(builder, snapshot.config->set, snapshot.config->regionWords, region, static_cast<std::uint32_t>(given.size()));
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
    snapshots.clear(); // pending copies find nobody
}

} // namespace liberafx::godot_adapter::gpu_detail
