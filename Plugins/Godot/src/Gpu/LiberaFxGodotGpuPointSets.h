// GPU particles and GPU topologies as Point Set sources in Godot (#140, docs/design/gpu-point-set-sources.md §4).
// Each frame, between the World Field uploads and the simulation compute list, every publish of every GPU system runs
// GpuPointSetParticles (or GpuPointSetTopology over its publish-only topology) Count -> Scan -> Write into its
// persistent snapshot (region + scratch storage buffers): the source as it was at the end of the previous frame. Then
// GpuPointSetInstall copies each snapshot's region into every GPU system of the same scope instance that has World
// Field data. Only when a CPU reader reads the set (SpawnableHost::gpuPointSetReadBack) is the region downloaded
// asynchronously (RenderingDevice::buffer_get_data_async, at most three in flight, a busy ring skips a frame and never
// waits); the main thread hands the newest region to SpawnableHost::setGpuPointSet before the next advance.
#pragma once

#include "LiberaFxGodotGpuWork.h"
#include "liberafx/engine/Gpu/LbGpuLayout.generated.h"
#include "liberafx/engine/Host/LbSpawnableHost.h"

#include <godot_cpp/classes/rendering_device.hpp>
#include <godot_cpp/variant/rid.hpp>
#include <godot_cpp/variant/string.hpp>

#include <array>
#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <vector>

namespace liberafx::godot_adapter::gpu_detail {

struct Emitter;
struct EmitterTemplate;

// GpuProgramDelivery.pointSetPublishes (liberafx::gpu::payload::PointSetPublish): Point Set table index `set` of the
// system's scope, from its particles (topology = kLbNoTopologyDraw) or from topologyDraws[topology]; the region's
// capacities and the sizes Core computed for the snapshot.
struct GpuPointSetPublishConfig {
    std::uint32_t set = 0, topology = 0xffffffffu, points = 0, primitives = 0;
    std::uint32_t slots = 0, regionWords = 0, scratchWords = 0;
    // #175 Event Points: the kinds (1 deaths | 2 Emit Event); the publish walks the system's Events buffer (2 x capacity).
    // 4 (#193, alone): the links its Constraint broke (10 x capacity; the last eight capacities).
    std::uint32_t events = 0;
    auto particles() const -> bool { return topology == 0xffffffffu; }
};

// One publish's snapshot, readback ring and install bindings. Render thread (record) and download callbacks under lock.
struct GpuPointSetSnapshot {
    static constexpr std::uint32_t Ring = 3;

    GpuPointSetPublishConfig config;
    godot::RID region, scratch;
    std::uint32_t particleLayout = liberafx::gpu::kLbGpuFullParticleLayout; // of the source; copies of events and a water's records have every row
    std::array<godot::RID, 3> sources{}; // the particles or an events buffer; or the topology's points, segments and counters
    GpuKeptBuffers kept; // the sets of the three passes
    std::atomic<bool> readBack{false}; // main thread: a CPU reader reads the set
    std::array<bool, Ring> pending{}, forgotten{}; // forgotten: in flight, and of a source that was switched off since
    std::mutex lock;
    std::vector<std::uint32_t> latest;
    bool fresh = false;
    // Diagnostics (verification hooks): downloads queued, regions handed to the host.
    std::uint64_t queued = 0, handedOver = 0;

    // A finished region; called from download callbacks.
    void received(std::uint32_t slot, const std::uint32_t* words, std::size_t count);
    // Main thread: the newest region, once.
    auto consume(std::vector<std::uint32_t>& out) -> bool;
    // Main thread (#549): the source is switched off and begins anew later, so no region that it had before comes back.
    // `out`: the region of a source with nothing in it.
    void forget(std::vector<std::uint32_t>& out);
};

// #399 (docs/design/fluid-spray.md): a Point Set that a water fills: particle records on the GPU, one for each block of its grid,
// published like the live particles of a system. The fluid owns it (LiberaFxGodotFluid3DEvents.h).
struct GpuFluidPointSet {
    GpuPointSetPublishConfig config;
    godot::RID records;
    std::shared_ptr<GpuPointSetSnapshot> snapshot; // made by the first recordPointSetPublishes
    std::array<std::uint8_t, 16> containerId{};
    std::uint64_t instanceId = 0;
};

// The shared programs, and the sets of the installs: one for each source and reader. A set goes when either's buffer is freed.
struct GpuPointSetPipelines {
    GpuWorkPrograms particles, topology, install;
    GpuKeptBuffers installs;
    auto ready() const -> bool { return install.ready(); }
    auto create(godot::RenderingDevice& device, godot::String& error) -> Result;
};

// Render thread: compiles the pipelines when an emitter or a template publishes a Point Set.
auto preparePointSetPipelines(godot::RenderingDevice& device, GpuPointSetPipelines& pipelines,
    const std::vector<Emitter>& emitters, const std::vector<EmitterTemplate>& templates, godot::String& error) -> Result;

// Render thread, after setupTopologies: a zeroed snapshot per publish of the emitter.
auto setupPointSetPublishes(godot::RenderingDevice& device, const GpuPointSetPipelines& pipelines, Emitter& emitter,
    godot::String& error) -> Result;

// Render thread, between the World Field uploads and the simulation: every snapshot (queueing a download where a CPU
// reader wants one), then every install. `fluids`: the waters' sets; one that was released is left out.
auto recordPointSetPublishes(godot::RenderingDevice& device, GpuPointSetPipelines& pipelines,
    std::vector<Emitter>& emitters, const std::vector<GpuFluidPointSet*>& fluids) -> bool;
void releaseFluidPointSet(godot::RenderingDevice& device, GpuFluidPointSet& fluid);

// Render thread (#549), when a system stops: its sets are empty for the GPU readers, and so are the lines it built.
auto clearPointSetPublishes(godot::RenderingDevice& device, Emitter& emitter) -> bool;

// Render thread: Count -> Scan -> Write of one snapshot (also used by the verification hooks).
auto recordPointSetSnapshot(godot::RenderingDevice& device, const GpuPointSetPipelines& pipelines,
    GpuPointSetSnapshot& snapshot) -> bool;

void releasePointSetPublishes(godot::RenderingDevice& device, std::vector<std::shared_ptr<GpuPointSetSnapshot>>& snapshots);

// Main thread, each advance: which sets CPU readers read, and the newest read-back regions handed to the host.
auto handOffPointSets(SpawnableHost& host, std::vector<Emitter>& emitters, godot::String& error) -> Result;

} // namespace liberafx::godot_adapter::gpu_detail
