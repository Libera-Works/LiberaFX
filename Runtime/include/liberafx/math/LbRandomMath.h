#pragma once

#include "LbMatrixMath.h"
#include <cstdint>

namespace liberafx::math
{
// #213: the one random rule of LIBERA FX, shared value for value by the CPU (here), the GPU interpreter
// (Runtime/Shared/Shaders/GpuShared/Random.lsl) and the tools, through the C ABI (libera_random_*, #291).
// Integer arithmetic only (unsigned 32-bit, wrapping); see docs/design/shared-random.md.
//   word(seed, sample, stream) = mix(seed ^ mix(sample + 0x9e3779b9) ^ mix(stream + 0x85ebca6b))
//   unit(seed, sample, stream) = (word >> 8) * 2^-24, in [0, 1), exact in binary32 and binary64
auto randomWord(std::uint32_t seed, std::uint32_t sampleIndex, std::uint32_t stream = 0) noexcept -> std::uint32_t;
auto randomUnit(std::uint32_t seed, std::uint32_t sampleIndex, std::uint32_t stream = 0) noexcept -> double;
// A Random node's Node Seed (#213, 0..kLbNodeSeedMax) picks the node's own sequence: its draws use stream
// nodeSeed × 65536 + lane (lane 0-2 for components, more for rejected integer draws), so Node Seed 0 is the plain rule
// and the GPU writes the same draw as random(seed, sample, nodeSeed * 65536u + lane).
inline constexpr std::uint32_t kLbNodeSeedMax = 0xffffu;
constexpr auto nodeSeedStream(std::uint32_t nodeSeed) noexcept -> std::uint32_t { return nodeSeed << 16; }
// Inclusive endpoints; reversed endpoints are swapped. Rejection removes modulo mapping bias.
auto randomInteger(std::uint32_t seed, std::uint32_t sampleIndex, std::int32_t low, std::int32_t high,
    std::uint32_t streamBase = 0) noexcept -> std::int32_t;
// Stream 0 → z = 2u - 1, stream 1 → angle = 2πu; randomSpherePoint adds radius = cbrt(u) from stream 2 (each + streamBase).
auto randomSphereDirection(std::uint32_t seed, std::uint32_t sampleIndex, std::uint32_t streamBase = 0) noexcept -> LbVector;
auto randomSpherePoint(std::uint32_t seed, std::uint32_t sampleIndex, std::uint32_t streamBase = 0) noexcept -> LbVector;

// An instance's system Seed (#213): the authored system Seed (CPU Particle Seed, GPU program Seed) mixed with the
// instance seed (the effect's Fixed Seed, else the game's seed for the root, else the spawn's), so instances vary and
// the same instance seed repeats. The GPU mixes its EmitterSeed uniform the same way.
inline constexpr std::uint32_t kLbInstanceSeedStream = 0x494e5354u;
auto instanceSystemSeed(std::uint32_t systemSeed, std::uint32_t instanceSeed) noexcept -> std::uint32_t;
// A spawned instance's seed from the generator pool's 64-bit spawn seed.
constexpr auto instanceSeedOf(std::uint64_t spawnSeed) noexcept -> std::uint32_t
{
    return static_cast<std::uint32_t>(spawnSeed) ^ static_cast<std::uint32_t>(spawnSeed >> 32);
}

// A particle's Seed: 24 bits (exact in a binary32 register), from the system Seed and the particle's id, the 1-based
// order of its birth in the system. The GPU computes the same number for the same birth order.
inline constexpr std::uint32_t kLbParticleSeedStream = 0x53454544u;
auto particleSeed(std::uint32_t systemSeed, std::uint64_t id) noexcept -> std::uint32_t;
// Built-in draws of a particle use these Sample Indices with the particle's Seed (reserved; a Random node never
// needs them): the emitter shape (streams 0-2), the Point Set sample (stream 3 × stream setting + 0..2) and the
// particle's random value (stream 0: UV0.y of Particle Points, material value standard[3], Render Particle Seed).
inline constexpr std::uint32_t kLbRandomShapeSample = 0xffffff01u;
inline constexpr std::uint32_t kLbRandomPointSetSample = 0xffffff02u;
inline constexpr std::uint32_t kLbRandomParticleSample = 0xffffff03u;
}
