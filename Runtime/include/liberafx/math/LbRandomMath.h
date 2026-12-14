#pragma once

#include "LbMatrixMath.h"
#include <cstdint>

namespace liberafx::math
{
// #213: the one random rule of LIBERA FX, shared value for value by the CPU (here), the GPU interpreter
// (Runtime/Shared/Shaders/GpuShared/GpuSupport.lsl) and the C# twin (Gpu/LiberaGpu.Core/GpuRandom.cs).
// Integer arithmetic only (unsigned 32-bit, wrapping); see docs/design/shared-random.md.
//   word(seed, sample, stream) = mix(seed ^ mix(sample + 0x9e3779b9) ^ mix(stream + 0x85ebca6b))
//   unit(seed, sample, stream) = (word >> 8) * 2^-24, in [0, 1), exact in binary32 and binary64
auto randomWord(std::uint32_t seed, std::uint32_t sampleIndex, std::uint32_t stream = 0) noexcept -> std::uint32_t;
auto randomUnit(std::uint32_t seed, std::uint32_t sampleIndex, std::uint32_t stream = 0) noexcept -> double;
// Inclusive endpoints; reversed endpoints are swapped. Rejection removes modulo mapping bias.
auto randomInteger(std::uint32_t seed, std::uint32_t sampleIndex, std::int32_t low, std::int32_t high) noexcept -> std::int32_t;
// Stream 0 → z = 2u - 1, stream 1 → angle = 2πu; randomSpherePoint adds radius = cbrt(u) from stream 2.
auto randomSphereDirection(std::uint32_t seed, std::uint32_t sampleIndex) noexcept -> LbVector;
auto randomSpherePoint(std::uint32_t seed, std::uint32_t sampleIndex) noexcept -> LbVector;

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
