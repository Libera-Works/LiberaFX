// Generated from Core/Shared/Shaders/GpuShared/Random.lsl and LinkRandom.lsl by Core/Source/Math/RandomCpp.cmake. DO NOT EDIT.
#pragma once

#include <cstdint>

namespace liberafx::math::random_rule
{
using uint = std::uint32_t;

// The one random rule of LIBERA FX (#213, docs/design/shared-random.md), for the GPU and the CPU: LbRandom.generated.h is this
// text as C++ (#395). After a change run cmake -P Core/Source/Math/RandomCpp.cmake and the same with
// Core/Source/Procedural/PixelShaderCpp.cmake. The tools read it from Core (libera_random_*). Integer operations only.
// Imported before GpuSupport.lsl by the modules that use it. No bindings.
// Portable Libera shader source: see docs/design/shader-sdk.md.

constexpr uint LiberaGpuHash(uint x) noexcept
{
    x ^= x >> 16u;
    x *= 0x7feb352du;
    x ^= x >> 15u;
    x *= 0x846ca68bu;
    return x ^ (x >> 16u);
}
// word(seed, sample, stream); unit = (word >> 8) * 2^-24, exact in binary32.
constexpr uint LiberaRandomWord(uint seed, uint sampleIndex, uint stream) noexcept
{
    return LiberaGpuHash(seed ^ LiberaGpuHash(sampleIndex + 0x9e3779b9u) ^ LiberaGpuHash(stream + 0x85ebca6bu));
}
constexpr float LiberaRandomUnit(uint seed, uint sampleIndex, uint stream) noexcept
{
    return float(LiberaRandomWord(seed, sampleIndex, stream) >> 8u) * (1.0f / 16777216.0f);
}
// A whole number from one to the other, both included, each as likely as the next: 2^32 words do not go evenly into every count, so the
// first few are refused and the next stream is asked. At worst every other word is refused, so 64 are enough.
constexpr int LiberaRandomInteger(uint seed, uint sampleIndex, uint stream, int one, int other) noexcept
{
    uint low = uint(one < other ? one : other);
    uint count = uint(one < other ? other : one) - low + 1u;
    uint word = LiberaRandomWord(seed, sampleIndex, stream);
    if (count == 0u) return int(word);
    uint refused = (0u - count) % count;
    for (uint next = 1u; next < 64u && word < refused; ++next)
        word = LiberaRandomWord(seed, sampleIndex, stream + next);
    return int(low + word % count);
}
// An instance's system Seed: the program Seed mixed with the instance seed (EmitterSeed), as the CPU's
// instanceSystemSeed.
constexpr uint LiberaInstanceSystemSeed(uint systemSeed, uint instanceSeed) noexcept { return LiberaRandomWord(systemSeed, instanceSeed, 0x494e5354u); }
// A particle's Seed (24 bits) from the system Seed and its id, the 1-based order of its birth (high word 0).
constexpr uint LiberaParticleSeed(uint systemSeed, uint id) noexcept { return LiberaRandomWord(systemSeed, id, 0x53454544u) >> 8u; }
// #562: a particle's id as the Float of the Particle ID pin: the nearest one, a tie to the even one, as the CPU rounds (exact up to
// 16,777,216). Both parts are exact, so only the sum rounds; a graphics card may round one large conversion another way.
constexpr float LiberaParticleIdValue(uint id) noexcept { return float(id & 0xffff0000u) + float(id & 0xffffu); }
// Reserved Sample Indices of the built-in draws (kLbRandom*Sample): 0xffffff01 emitter shape, 0xffffff02 Point Set
// sample, 0xffffff03 the particle's random value (Particle Points UV0.y, material value, Render Particle Seed).
constexpr float LiberaParticleRandom(uint seed) noexcept { return LiberaRandomUnit(seed, 0xffffff03u, 0u); }

// #479 the random value of a link between two particles (docs/design/ribbon-materials.md, Between two joined particles), for the
// GPU and, in LbRandom.generated.h, for the CPU. After Random.lsl. No bindings. After a change run cmake -P Core/Source/Math/RandomCpp.cmake.
// Portable Libera shader source: see docs/design/shader-sdk.md.

// From the particles' own random values: whole numbers of 24 bits, exact in both directions. Which one is first makes no difference.
constexpr float LiberaLinkRandom(float first, float second) noexcept
{
    uint a = uint(first * 16777216.0f);
    uint b = uint(second * 16777216.0f);
    if (a == 0u && b == 0u) return 0.0f; // points without random values
    return LiberaRandomUnit(a < b ? a : b, a < b ? b : a, 0x4c494e4bu);
}
}
