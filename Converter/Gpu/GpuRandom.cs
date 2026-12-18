namespace LiberaFx.Converter.Gpu;

/// <summary>
/// #213: the constants of the one random rule of LIBERA FX (docs/design/shared-random.md) that the converter writes into
/// programs: reserved Sample Indices and streams. The rule itself is Core's (Runtime/include/liberafx/math/LbRandomMath.h,
/// libera_random_* over the C ABI) and the GPU interpreter's (Runtime/Shared/Shaders/GpuShared/Random.lsl); C# computes
/// no random values (#291).
/// </summary>
public static class GpuRandom
{
    /// <summary>Sample Indices of the built-in draws (reserved): emitter shape, Point Set sample, particle value.</summary>
    public const uint ShapeSample = 0xffffff01u, PointSetSample = 0xffffff02u, ParticleSample = 0xffffff03u;
    /// <summary>The stream a particle's Seed is drawn from.</summary>
    public const uint ParticleSeedStream = 0x53454544u;

    /// <summary>A Random node's Node Seed (0..65535) picks its own sequence: its draws use stream nodeSeed × 65536 + lane,
    /// so the GPU writes the same draw as random(seed, sample, nodeSeed * 65536u + lane).</summary>
    public const uint NodeSeedMax = 0xffffu;
    public static uint NodeSeedStream(uint nodeSeed) => nodeSeed << 16;

    /// <summary>The stream an instance's system Seed is drawn from.</summary>
    public const uint InstanceSeedStream = 0x494e5354u;

    /// <summary>A spawned instance's seed from the generator pool's 64-bit spawn seed.</summary>
    public static uint InstanceSeedOf(ulong spawnSeed) => (uint)spawnSeed ^ (uint)(spawnSeed >> 32);
}
