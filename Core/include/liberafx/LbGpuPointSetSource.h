#pragma once
#include "liberafx/LbPointSet.h"
#include "liberafx/LbProceduralModel.h"
#include "liberafx/LbRibbonDraw.h"
#include "liberafx/gpu/LbGpuLayout.generated.h"

#include <cstdint>
#include <vector>

// GPU particles and GPU topologies as Point Set sources (#140, docs/design/gpu-point-set-sources.md).
// A GPU source publishes its points into a region (layout below) that GPU readers find through their Point Set block
// and CPU readers receive through an asynchronous readback. The shader modules GpuPointSetParticles,
// GpuPointSetTopology and GpuPointSetInstall write exactly what publishParticles / publishTopology write here.
namespace liberafx::gpu_point_set {
// Region (words from its start): 0 points, 1 primitives, 2 total segment length (float bits), 3 point capacity P,
// 4 primitive capacity S, 5 kind (0 particles, 1 topology, 2 broken links), 6-7 zero; then from word 8 the columns Position (3 P),
// Normal (3 P), Tangent (4 P), UV0 (2 P), UV1 (2 P), Color (4 P), the primitive corners (3 S) and the running length
// table (S floats). Broken links (#193; S = 0) have two user columns instead, four floats a point as in the GPU block:
// PointA (4 P), then PointB (4 P), the spawn numbers of the link's ends.
inline constexpr std::uint32_t kLbRegionHeaderWords = 8, kLbMaxPoints = 65536, kLbMaxPrimitives = 65536, kLbChunk = 64,
                               kLbPointWords = 18, kLbKindParticles = 0, kLbKindTopology = 1,
                               kLbKindLinks = 2, kLbEndWords = 8;
// #193 broken links of a GPU Constraint: the event kind of a publish, and the copies of a system's Events buffer, in
// capacities: Emit Events, deaths, then eight links a particle. At most kLbMaxBrokenLinks a frame reach the Point Set.
inline constexpr std::uint32_t kLbEventLinks = 4, kLbEventCopies = 2, kLbLinkEventCopies = 10, kLbMaxBrokenLinks = 4096;
// The copies a publish of these event kinds walks, in capacities (1: the particles themselves).
inline constexpr std::uint32_t publishCopies(std::uint32_t events) noexcept {
    return events == kLbEventLinks ? kLbLinkEventCopies : events != 0 ? kLbEventCopies : 1u;
}
// Column offsets inside a region (Position, Normal, Tangent, UV0, UV1, Color), as multiples of P plus the header.
inline constexpr std::uint32_t kLbColumnStart[6] = {0, 3, 6, 10, 12, 14};

inline constexpr std::uint64_t regionWords(std::uint32_t points, std::uint32_t primitives, bool links = false) noexcept {
    return kLbRegionHeaderWords + std::uint64_t{kLbPointWords + (links ? kLbEndWords : 0u)} * points + 4ull * primitives;
}
inline constexpr std::uint32_t chunks(std::uint32_t elements) noexcept { return (elements + kLbChunk - 1) / kLbChunk; }
// Scratch words after the region in a source's snapshot buffer: per point (or particle slot) chunk a count and its
// offset, per segment chunk a count, its offset, a length and its running offset. `slots` is the particle capacity or
// the topology's point buffer capacity; `segments` the topology's segment buffer capacity (0 for particles).
inline constexpr std::uint64_t scratchWords(std::uint32_t slots, std::uint32_t segments) noexcept {
    return 2ull * chunks(slots) + 4ull * chunks(segments) + 4;
}

// A GPU particle as the interpreter stores it.
using Particle = gpu::LbGpuParticle;
// A built GpuTopology point: position + width, colour, (u, packed normal, first, last as bits).
struct TopologyPoint final {
    float positionWidth[4], color[4], extra[4];
};
inline constexpr std::uint32_t kLbDroppedSegment = 0xffffffffu;

// The particle's random value (UV0.y, material value standard[3], Render Particle Seed) from the particle's Seed, the
// same on the CPU and the GPU (#213, math::kLbRandomParticleSample).
LIBERA_RUNTIME_CORE_API float particleRandom(std::uint32_t seed) noexcept;
// The point a particle becomes (Particle Points, CPU and GPU): Position, Normal = velocity direction (+Y at rest),
// Tangent (1, 0, 0, 1), UV0 = (age / life in 0..1, random), UV1 = size, Color. False when a value is not finite.
LIBERA_RUNTIME_CORE_API bool particleVertex(const double* position, const double* velocity, double age, double life,
    std::uint32_t key, const double* size, const double* color, LiberaProceduralModelVertex& out) noexcept;

// Topology Points (CPU, #103): ribbon strips (starts[k] = first point of strip k) as lines: every point a vertex (Position,
// Color, Tangent to the next point of its strip, Normal +Y, UV0 = (along the strip 0..1, strip), UV1 = (width, strip)),
// every strip segment a primitive (a, b, b). GPU Topology Points follow the same rule on the GPU strips.
LIBERA_RUNTIME_CORE_API Result topologyLines(const LiberaRibbonPoint* points, std::uint32_t pointCount, const std::uint32_t* starts,
    std::uint32_t stripCount, std::vector<LiberaProceduralModelVertex>& vertices, std::vector<std::uint32_t>& indices);

// The reference of GpuPointSetParticles: the live particles of `slots` slots (alive word != 0, finite) in slot order, the
// first `points` of them, written into `region` (resized to regionWords(points, 0)). Float arithmetic, as the shader.
// #175 Event Points: with `events` (1 deaths | 2 Emit Event) `particles` are the system's 2 x capacity event copies
// (`slots` of them: the Emit Event copies, then the deaths) and only the copies of a wanted kind count.
// #193 Broken links (`events` = kLbEventLinks): `particles` are 10 x capacity copies and the last eight capacities count.
// A link's copy is written by GpuConstraint.lsl: Position its middle, Velocity its direction, Age the stretch, Size.x the
// rest length, Lifetime and Rotation the spawn numbers of its ends.
LIBERA_RUNTIME_CORE_API void publishParticles(const Particle* particles, std::uint32_t slots, std::uint32_t points,
    std::vector<std::uint32_t>& region, std::uint32_t events = 0);
// The reference of GpuPointSetTopology: `built` points (Counters[0]) and `segments` (Counters[1]) of a topology whose
// buffers hold `pointCapacity` points; the region keeps at most `points` points and `primitives` segments.
LIBERA_RUNTIME_CORE_API void publishTopology(const TopologyPoint* points, std::uint32_t built, const std::uint32_t* segments,
    std::uint32_t segmentCount, std::uint32_t pointCapacity, std::uint32_t pointLimit, std::uint32_t primitiveLimit,
    std::vector<std::uint32_t>& region);
// Checks a region (capacities, kind, counts, corner indices, finite values) and configures `out` from it (lines for a
// topology). `points` / `primitives` / `kind` are what the package expects. InvalidArgument when it does not match.
// Broken links: `endColumns` are the user columns PointA and PointB go into.
LIBERA_RUNTIME_CORE_API Result decode(const std::uint32_t* words, std::uint64_t count, std::uint32_t points,
    std::uint32_t primitives, std::uint32_t kind, point_set::PointSet& out, const std::uint32_t* endColumns = nullptr);
}
