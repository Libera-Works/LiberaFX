// What the CPU reads of GPU particles and fluids (docs/design/foundation-2.md, section 2.2). Core decides when, records it, decodes what came back
// and hands it to the host (LbGpuSource.h). Here a source gets its place and the buffers of its list. The tags are those of no world: the lists of
// several effects are recorded together.
#pragma once

#include "LiberaFxGodotGpuWork.h"
#include "liberafx/engine/Gpu/LbGpuSource.h"

#include <array>
#include <cstdint>
#include <memory>
#include <vector>

namespace liberafx::godot_adapter::gpu_detail {

struct Emitter;

// The host's scope of one instance (instance 0: the root effect).
auto scopeOf(const std::array<std::uint8_t, 16>& container, std::uint64_t instance) -> SpawnableScope;

struct HostSource {
    std::shared_ptr<gpu::GpuSource> source; // null: there is nothing to read
    bool known = false;                     // main thread: to the host

    // Main thread, before the host publishes; again does nothing.
    auto add(SpawnableHost& host, const std::array<std::uint8_t, 16>& container, std::uint64_t instance, const std::array<std::uint8_t, 16>& node,
        godot::String& error) -> Result;
};

// The particles of a system as points of a World Field, or in one Particle Field.
struct GpuParticleSource : HostSource {
    GpuKeptBuffers kept; // render thread
};
auto particleSources(const gpu_payload::Program& program) -> std::vector<GpuParticleSource>;
// Render thread, once per simulation step after the interpreter wrote the particles. programs: FieldReduce and FieldGather.
auto recordParticleSources(godot::RenderingDevice& device, GpuWorkProgramSpan programs, Emitter& emitter) -> bool;
void releaseParticleSources(godot::RenderingDevice& device, std::vector<GpuParticleSource>& sources);

} // namespace liberafx::godot_adapter::gpu_detail
