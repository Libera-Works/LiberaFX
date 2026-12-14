using LiberaGpu.Core;

// #144 Fast math twin: GpuShaderMath.F* over the inputs of Core's determinism check (Runtime/Core/LbMathDeterminism.cpp,
// generator and specials ported here) hashes to Core's own per-function digests, so the C# twin gives the CPU's bits.
// The digests are the values liberafx_deterministic_math_tests prints ("digest FSin ..."); change both together.
internal static partial class Program
{
    private static readonly (string Name, Func<float, float, float> Function, ulong Digest)[] FastDigests =
    [
        ("FSin", (x, _) => GpuShaderMath.FSin(x), 0x0eb8092b4fa2fb52ul),
        ("FCos", (x, _) => GpuShaderMath.FCos(x), 0x3a3cc6e62fb988caul),
        ("FTan", (x, _) => GpuShaderMath.FTan(x), 0xe8c4705e746d22b8ul),
        ("FExp", (x, _) => GpuShaderMath.FExp(x), 0x04d3a9fed8a98765ul),
        ("FLog", (x, _) => GpuShaderMath.FLog(x), 0xb200e5ffef9a6467ul),
        ("FPow", (x, y) => GpuShaderMath.FPow(x, y), 0xea855a335a2a91b8ul),
        ("FAtan2", (x, y) => GpuShaderMath.FAtan2(x, y), 0xbe15f2309f2eb711ul),
        ("FSqrt", (x, _) => GpuShaderMath.FSqrt(x), 0x6a2b83dc46355a34ul),
        ("FRsqrt", (x, _) => GpuShaderMath.FRsqrt(x), 0x1455b452f5e13460ul),
    ];

    private sealed class DeterminismGenerator(ulong state)
    {
        private ulong state = state;
        public ulong Next()
        {
            var z = state += 0x9e3779b97f4a7c15ul;
            z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ul;
            z = (z ^ (z >> 27)) * 0x94d049bb133111ebul;
            return z ^ (z >> 31);
        }
        public float Uniform(float low, float high) => low + (float)(Next() >> 40) * (1f / 16777216f) * (high - low);
        public float LogUniform()
        {
            var exponent = (int)(Next() % 61) - 30;
            var mantissa = 1f + (float)(Next() >> 41) * (1f / 8388608f);
            var value = MathF.ScaleB(mantissa, exponent);
            return (Next() & 1) != 0 ? -value : value;
        }
        public float RawBits() => BitConverter.UInt32BitsToSingle((uint)Next());
    }

    private static readonly float[] DeterminismSpecials =
    [
        0f, -0f, 1f, -1f, 0.5f, -0.5f, 2f, 3.14159265f, -3.14159265f, 1.57079633f, 90f, 180f, 360f, -270f, 1e-30f, 1e30f,
        1.17549435e-38f, float.Epsilon, float.MaxValue, -float.MaxValue, float.PositiveInfinity, float.NegativeInfinity,
        float.NaN, 88.7f, -103.9f, 1e6f, 1e10f, 1e38f
    ];

    private static float DeterminismSample(DeterminismGenerator generator, uint index)
    {
        if (index < DeterminismSpecials.Length) return DeterminismSpecials[index];
        return (index % 4) switch
        {
            0 => generator.Uniform(-10f, 10f),
            1 => generator.Uniform(-1f, 1f),
            2 => generator.LogUniform(),
            _ => generator.RawBits()
        };
    }

    private static ulong FastDigest(int function, Func<float, float, float> evaluate)
    {
        const uint samples = 4096;
        var first = new DeterminismGenerator(0x1000ul + (ulong)function);
        var second = new DeterminismGenerator(0x2000ul + (ulong)function);
        var digest = 14695981039346656037ul;
        for (var index = 0u; index < samples; ++index)
        {
            var x = DeterminismSample(first, index);
            var y = DeterminismSample(second, (index * 7u + 3u) % samples);
            var value = evaluate(x, y);
            var bits = float.IsNaN(value) ? 0x7fc00000u : BitConverter.SingleToUInt32Bits(value);
            for (var shift = 0; shift < 32; shift += 8) digest = (digest ^ ((bits >> shift) & 0xff)) * 1099511628211ul;
        }
        return digest;
    }

    private static void RunFastMathTwinTests()
    {
        Run("#144 Fast math C# twin gives Core's bits", () =>
        {
            for (var index = 0; index < FastDigests.Length; index++)
            {
                var (name, function, expected) = FastDigests[index];
                var actual = FastDigest(17 + index, function);
                Check(actual == expected, $"{name} digest {actual:x16} (Core {expected:x16})");
            }
            Check(GpuMath.Fast(GpuOp.FSin, float.NaN, 0) == 0 && GpuMath.Fast(GpuOp.FLog, -1, 0) == 0 &&
                GpuMath.Fast(GpuOp.FExp, 200, 0) == 0, "GPU policy: nonfinite in or out is zero");
        });
    }
}
