using System.Buffers.Binary;
using LiberaFx.Converter.Gpu;

// #213 (docs/design/shared-random.md): one random rule for the CPU and the GPU interpreter, read here from Core over
// the C ABI (#291). The known answers are the ones Core/tests/Math/QuaternionRandomTests.cpp checks.
internal static partial class Program
{
    private static void VerifySharedRandom()
    {
        Check(CoreGpu.RandomWord(0, 0, 0) == 0xa53296b4u && CoreGpu.RandomWord(1, 1000, 0) == 0x8958ec7fu &&
            CoreGpu.RandomWord(12345, 17, 2) == 0x788ba90bu && CoreGpu.RandomWord(0xdeadbeefu, 0xffffff01u, 1) == 0xceb3f855u,
            "Random words match the CPU's known answers.");
        Check(CoreGpu.RandomUnit(1, 1000) == 9001196f / 16777216f, "Unit is (word >> 8) x 2^-24.");
        Check(CoreGpu.ParticleSeed(1, 1) == 16331616u && CoreGpu.ParticleSeed(1, 2) == 14371907u &&
            CoreGpu.ParticleSeed(7, 1) == 11057181u && CoreGpu.ParticleSeed(1, (1ul << 32) + 5) == 1552995u,
            "Particle Seeds match the CPU's known answers.");
        Check(CoreGpu.RandomUnit(16331616, GpuRandom.ParticleSample) == 13180655f / 16777216f, "The particle value matches the CPU's particleRandom.");
        Check(CoreGpu.InstanceSystemSeed(1, 0) == 0x220d7d31u && CoreGpu.InstanceSystemSeed(1, 1) == 0x6098b74cu &&
            CoreGpu.InstanceSystemSeed(1, 0x12345678u) == 0x9c54a457u && CoreGpu.InstanceSystemSeed(7, 0) == 0x6fea3e40u &&
            CoreGpu.ParticleSeed(CoreGpu.InstanceSystemSeed(1, 0), 1) == 10894262u && GpuRandom.InstanceSeedOf(0x0000000100000002ul) == 3u,
            "Instance system Seeds match the CPU's known answers.");

        // random(seed, sample, stream) compiles to one Random instruction with the three operands; one argument means
        // sample 0 and stream 0.
        var spawn = GpuDsl.Compile("""
            @Lifetime = random(@Seed, 1000u);
            @Custom0 = random(@Seed, 7u, 2u);
            @Custom1 = random(@Seed);
            """, "spawn", KernelStage.Spawn);
        var randoms = spawn.Nodes.Where(n => n.Op == GpuOp.Random).ToArray();
        Check(randoms.Length == 3 && randoms.Select(n => n.Inputs.Count).SequenceEqual([2, 3, 1]), "random() takes seed, sample and stream.");
        var printed = GpuDsl.Emit(spawn).Text;
        Check(printed.Contains("random(@Seed, 1000u)", StringComparison.Ordinal) || printed.Contains("random(", StringComparison.Ordinal),
            $"random() prints back: {printed}");
        Check(GpuDsl.Compile(printed, "spawn", KernelStage.Spawn).Nodes.Count(n => n.Op == GpuOp.Random) == 3, "Printed random() parses back.");

        // The program Seed reaches packet header word 15 (byte 60); the default is 1, as a CPU Particle's.
        var program = GpuSamples.CreateEmitter(64);
        uint HeaderSeed(GpuProgram p) => GpuCompiler.Compile(p).RegisterKernels.Select(k =>
            BinaryPrimitives.ReadUInt32LittleEndian(k.SerializeLittleEndian().AsSpan(60))).Distinct().Single();
        Check(HeaderSeed(program) == 1u, "The default system Seed is 1.");
        Check(HeaderSeed(program with { Seed = 77 }) == 77u, "The program Seed is header word 15.");
        bool HasSeed(GpuProgram p) => System.Text.Json.JsonDocument.Parse(GpuCompiler.Serialize(p)).RootElement
            .EnumerateObject().Any(property => property.Name.Equals("seed", StringComparison.OrdinalIgnoreCase));
        Check(!HasSeed(program) && HasSeed(program with { Seed = 77 }), "The default Seed is not written to program JSON; another is.");
    }
}
