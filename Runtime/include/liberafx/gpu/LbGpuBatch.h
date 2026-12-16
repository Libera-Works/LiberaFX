#pragma once

// #274 (docs/design/gpu-children.md): the instances of one Spawnable template that hold the same GPU Particle run in
// one dispatch per simulation step (GpuParticle Instances mode). Engines ask Core whether a program can, and why not:
// the reasons are the same in every engine and appear in statistics. They are current limits of the batch (systems
// that need passes of their own per instance), meant to shrink, not advice about nodes.

#include "liberafx/gpu/LbGpuPayload.h"

#include <cstdint>

namespace liberafx::gpu_batch {

enum class Fallback : std::uint8_t {
    None = 0,            // the instances run together
    Single = 1,          // only one live instance (nothing to batch); not a limit
    Disabled = 2,        // the host turned batching off (comparisons)
    Topology = 3,        // GPU topologies (Ribbon renderers, custom topology)
    Constraints = 4,     // the constraint solver
    Events = 5,          // GPU event spawn (#212) or Event Points (#175)
    PointSetPublish = 6, // the system publishes a GPU Point Set (#140)
    ParticleFields = 7,  // Particle Fields or World Field readback of its particles
    InstanceFluid = 8,   // a texture slot reads a fluid generated in the instance
    WorldFields = 9,     // the packets read World Fields or Point Sets (per-instance data not in the table yet)
    Count = 10
};

LIBERA_RUNTIME_CORE_API auto fallbackName(Fallback value) noexcept -> const char*;

// The program's own reason, from what it holds (None when its instances can run together).
LIBERA_RUNTIME_CORE_API auto programFallback(const gpu_payload::Program& program) noexcept -> Fallback;

// The Instances rows of one slot (GpuParticle.shader.json): 8 float4 rows per slot; FieldMappings rows per slot.
inline constexpr std::uint32_t kLbInstanceRows = 8;
inline constexpr std::uint32_t kLbFieldMappingRows = 27;
// SpawnCount of a batched dispatch (SpawnStart then holds the number of slots).
inline constexpr std::uint32_t kLbBatchedSpawnCount = 0xfffffffeu;

} // namespace liberafx::gpu_batch
