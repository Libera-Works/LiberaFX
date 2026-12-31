// GPU particles and GPU topologies as Point Set sources in Godot (#140, docs/design/gpu-point-set-sources.md §4).
// Each frame, between the World Field uploads and the simulation compute list, every publish of every GPU system runs
// GpuPointSetParticles (or GpuPointSetTopology over its publish-only topology) Count -> Scan -> Write into its
// persistent snapshot (region + scratch storage buffers): the source as it was at the end of the previous frame. Then
// GpuPointSetInstall copies each snapshot's region into every GPU system of the same scope instance that has World
// Field data. Core reads the region back while a reader on the CPU reads the set (LbGpuSource.h).
#pragma once

#include "LiberaFxGodotGpuSources.h"
#include "liberafx/engine/Gpu/LbGpuLayout.generated.h"
#include "liberafx/engine/Host/LbSpawnableHost.h"

#include <godot_cpp/classes/rendering_device.hpp>
#include <godot_cpp/variant/rid.hpp>
#include <godot_cpp/variant/string.hpp>

#include <array>
#include <cstdint>
#include <memory>
#include <vector>

namespace liberafx::godot_adapter::gpu_detail {

struct Emitter;
struct EmitterTemplate;

// One publish's snapshot and its sets. Render thread. The source records it, and reads it back while a reader on the CPU wants it.
struct GpuPointSetSnapshot : HostSource {
    std::shared_ptr<const gpu_payload::PointSetPublish> config; // in the package
    godot::RID region, scratch;
    std::uint32_t particleLayout = liberafx::gpu::kLbGpuFullParticleLayout; // of the source; copies of events and a water's records have every row
    std::array<godot::RID, 3> sources{}; // the particles or an events buffer; or the topology's points, segments and counters
    GpuKeptBuffers kept; // the sets of the three passes

    auto particles() const -> bool { return config->topology == gpu_payload::kLbNoTopologyDraw; }
};

// #399 (docs/design/fluid-spray.md): a Point Set that a water fills: particle records on the GPU, one for each block of its grid,
// published like the live particles of a system. The fluid owns it (LiberaFxGodotFluid3DEvents.h).
struct GpuFluidPointSet {
    std::shared_ptr<const gpu_payload::PointSetPublish> config;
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

// Render thread, between the World Field uploads and the simulation: every snapshot, then every install. `fluids`: the waters' sets; one that was
// released is left out. last: of the steps of a frame, the one that the CPU reads.
auto recordPointSetPublishes(godot::RenderingDevice& device, GpuPointSetPipelines& pipelines,
    std::vector<Emitter>& emitters, const std::vector<GpuFluidPointSet*>& fluids, bool last) -> bool;
void releaseFluidPointSet(godot::RenderingDevice& device, GpuFluidPointSet& fluid);

// Render thread: Count -> Scan -> Write of one snapshot (also used by the verification hooks).
auto recordPointSetSnapshot(godot::RenderingDevice& device, const GpuPointSetPipelines& pipelines,
    GpuPointSetSnapshot& snapshot, bool last = false) -> bool;

void releasePointSetPublishes(godot::RenderingDevice& device, std::vector<std::shared_ptr<GpuPointSetSnapshot>>& snapshots);

} // namespace liberafx::godot_adapter::gpu_detail
