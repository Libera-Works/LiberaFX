// The one random rule of LIBERA FX (#213, docs/design/shared-random.md), for the GPU and the CPU: LbRandom.generated.h is this
// text as C++ (#395). After a change run cmake -P Core/Source/Math/RandomCpp.cmake and the same with
// Core/Source/Procedural/PixelShaderCpp.cmake. The tools read it from Core (libera_random_*). Integer operations only.
// Imported before GpuSupport.lsl by the modules that use it. No bindings.
// Portable Libera shader source: see docs/design/shader-sdk.md.

uint LiberaGpuHash(uint x)
{
    x ^= x >> 16u;
    x *= 0x7feb352du;
    x ^= x >> 15u;
    x *= 0x846ca68bu;
    return x ^ (x >> 16u);
}
// word(seed, sample, stream); unit = (word >> 8) * 2^-24, exact in binary32.
uint LiberaRandomWord(uint seed, uint sampleIndex, uint stream)
{
    return LiberaGpuHash(seed ^ LiberaGpuHash(sampleIndex + 0x9e3779b9u) ^ LiberaGpuHash(stream + 0x85ebca6bu));
}
float LiberaRandomUnit(uint seed, uint sampleIndex, uint stream)
{
    return float(LiberaRandomWord(seed, sampleIndex, stream) >> 8u) * (1.0 / 16777216.0);
}
// A whole number from one to the other, both included, each as likely as the next: 2^32 words do not go evenly into every count, so the
// first few are refused and the next stream is asked. At worst every other word is refused, so 64 are enough.
int LiberaRandomInteger(uint seed, uint sampleIndex, uint stream, int one, int other)
{
    uint low = uint(one < other ? one : other);
    uint count = uint(one < other ? other : one) - low + 1u;
    uint word = LiberaRandomWord(seed, sampleIndex, stream);
    if (count == 0u) return int(word);
    uint refused = (0u - count) % count;
    LIBERA_LOOP for (uint next = 1u; next < 64u && word < refused; ++next)
        word = LiberaRandomWord(seed, sampleIndex, stream + next);
    return int(low + word % count);
}
// An instance's system Seed: the program Seed mixed with the instance seed (EmitterSeed), as the CPU's
// instanceSystemSeed.
uint LiberaInstanceSystemSeed(uint systemSeed, uint instanceSeed) { return LiberaRandomWord(systemSeed, instanceSeed, 0x494e5354u); }
// A particle's Seed (24 bits) from the system Seed and its id, the 1-based order of its birth (high word 0).
uint LiberaParticleSeed(uint systemSeed, uint id) { return LiberaRandomWord(systemSeed, id, 0x53454544u) >> 8u; }
// #562: a particle's id as the Float of the Particle ID pin: the nearest one, a tie to the even one, as the CPU rounds (exact up to
// 16,777,216). Both parts are exact, so only the sum rounds; a graphics card may round one large conversion another way.
float LiberaParticleIdValue(uint id) { return float(id & 0xffff0000u) + float(id & 0xffffu); }
// Reserved Sample Indices of the built-in draws (kLbRandom*Sample): 0xffffff01 emitter shape, 0xffffff02 Point Set
// sample, 0xffffff03 the particle's random value (Particle Points UV0.y, material value, Render Particle Seed).
float LiberaParticleRandom(uint seed) { return LiberaRandomUnit(seed, 0xffffff03u, 0u); }
