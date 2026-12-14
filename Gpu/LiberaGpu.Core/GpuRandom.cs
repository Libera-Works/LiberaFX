namespace LiberaGpu.Core;

/// <summary>
/// #213: the one random rule of LIBERA FX in C#, value for value the CPU's (Runtime/include/liberafx/math/LbRandomMath.h)
/// and the GPU interpreter's (Runtime/Shared/Shaders/GpuShared/Random.lsl). Unsigned 32-bit wrapping arithmetic only;
/// see docs/design/shared-random.md.
/// </summary>
public static class GpuRandom
{
    /// <summary>Sample Indices of the built-in draws (reserved): emitter shape, Point Set sample, particle value.</summary>
    public const uint ShapeSample = 0xffffff01u, PointSetSample = 0xffffff02u, ParticleSample = 0xffffff03u;
    /// <summary>The stream a particle's Seed is drawn from.</summary>
    public const uint ParticleSeedStream = 0x53454544u;

    public static uint Mix(uint x) => GpuNoise.Hash(x);

    public static uint Word(uint seed, uint sampleIndex, uint stream = 0) =>
        unchecked(Mix(seed ^ Mix(sampleIndex + 0x9e3779b9u) ^ Mix(stream + 0x85ebca6bu)));

    /// <summary>(word &gt;&gt; 8) × 2^-24: in [0, 1) and exact in binary32.</summary>
    public static float Unit(uint seed, uint sampleIndex, uint stream = 0) =>
        (Word(seed, sampleIndex, stream) >> 8) * (1f / 16777216f);

    /// <summary>A Random node's Node Seed (0..65535) picks its own sequence: its draws use stream nodeSeed × 65536 + lane,
    /// so the GPU writes the same draw as random(seed, sample, nodeSeed * 65536u + lane).</summary>
    public const uint NodeSeedMax = 0xffffu;
    public static uint NodeSeedStream(uint nodeSeed) => nodeSeed << 16;

    /// <summary>The stream an instance's system Seed is drawn from.</summary>
    public const uint InstanceSeedStream = 0x494e5354u;

    /// <summary>An instance's system Seed: the authored Seed mixed with the instance seed (Fixed Seed, the game's, or
    /// the spawn's).</summary>
    public static uint InstanceSystemSeed(uint systemSeed, uint instanceSeed) => Word(systemSeed, instanceSeed, InstanceSeedStream);

    /// <summary>A spawned instance's seed from the generator pool's 64-bit spawn seed.</summary>
    public static uint InstanceSeedOf(ulong spawnSeed) => (uint)spawnSeed ^ (uint)(spawnSeed >> 32);

    /// <summary>A particle's 24-bit Seed from the system Seed and its id (1-based order of birth).</summary>
    public static uint ParticleSeed(uint systemSeed, ulong id) =>
        Word(systemSeed ^ (uint)(id >> 32), (uint)id, ParticleSeedStream) >> 8;

    /// <summary>The particle's random value (Particle Points UV0.y, material value, Render Particle Seed).</summary>
    public static float ParticleValue(uint particleSeed) => Unit(particleSeed, ParticleSample);
}
