using System.Runtime.InteropServices;
using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Graph;

/// <summary>#270: the F-Curve table (FCurveLut): the integer round to float, sample reads, the clamp, the error bound per
/// precision and the effect/node settings. CPU/GPU bit identity is checked by the native and engine tests on top.</summary>
internal static class CurveLutTests
{
    public static void Run()
    {
        VerifyRoundToFloat();
        VerifySamplesAndClamp();
        VerifyErrorBounds();
        VerifyOvershoot();
        VerifyPool();
        VerifySteps();
        VerifySettings();
        VerifyCoreCurveSample();
        VerifyWeightedExpansion();
        Console.WriteLine("F-Curve table rounding, sampling, clamp, error bounds, steps and settings checks passed.");
    }

    [StructLayout(LayoutKind.Sequential)]
    private struct NativeCurveKey
    {
        public double Time, Value, InSlope, OutSlope, InWeight, OutWeight;
        public uint Interpolation, Reserved;
    }

    [DllImport("liberafx_native", CallingConvention = CallingConvention.Cdecl)]
    private static extern int libera_curve_sample(NativeCurveKey[] keys, uint keyCount, double[] times, [Out] double[] values, uint count);

    /// <summary>#291: the editor evaluates and bakes F-Curves through Core (libera_curve_sample), and C# keeps no copy of
    /// the evaluation. Random curves of every interpolation, weighted and unweighted, sampled at the keys, between them
    /// and outside them, and their whole tables, must give the bits the editor's own C# evaluator gave before #291 moved
    /// it to Core (the digest below), and FCurve.Evaluate must give Core's bits.</summary>
    private const string CurveDigest = "C9284060E236DA7F5AAE42145B44D93D3679A938AB79D30A44B2065A8C83246C";

    private static void VerifyCoreCurveSample()
    {
        var random = new Random(291);
        var interpolations = new[] { CurveInterpolation.Constant, CurveInterpolation.Linear, CurveInterpolation.Cubic };
        using var digest = System.Security.Cryptography.IncrementalHash.CreateHash(System.Security.Cryptography.HashAlgorithmName.SHA256);
        for (var curveIndex = 0; curveIndex < 400; curveIndex++)
        {
            var keys = new List<FCurveKey>();
            var time = random.NextDouble() * 4 - 2;
            for (var k = 0; k < random.Next(1, 9); k++)
            {
                var weighted = random.Next(3) == 0;
                keys.Add(new FCurveKey(Guid.NewGuid(), time, random.NextDouble() * 20 - 10, random.NextDouble() * 8 - 4,
                    random.NextDouble() * 8 - 4, interpolations[random.Next(3)],
                    weighted ? 0.01 + random.NextDouble() * 0.98 : FCurve.DefaultTangentWeight,
                    weighted ? 0.01 + random.NextDouble() * 0.98 : FCurve.DefaultTangentWeight));
                time += 0.001 + random.NextDouble() * 2;
            }
            var curve = new FCurveSnapshot(keys);
            FCurve.Validate(curve);
            var times = keys.Select(key => key.TimeSeconds)
                .Concat(Enumerable.Range(0, 64).Select(_ => keys[0].TimeSeconds - 1 + random.NextDouble() * (keys[^1].TimeSeconds - keys[0].TimeSeconds + 2)))
                .ToArray();
            var values = CoreSample(keys, times);
            for (var i = 0; i < times.Length; i++)
            {
                var expected = FCurve.Evaluate(curve, times[i]);
                if (BitConverter.DoubleToInt64Bits(expected) != BitConverter.DoubleToInt64Bits(values[i]))
                    throw new InvalidOperationException($"Core curve sample at {times[i]:R} gave {values[i]:R}, FCurve.Evaluate {expected:R} (curve {curveIndex}).");
                digest.AppendData(BitConverter.GetBytes(values[i]));
            }
            var table = FCurveLut.Bake(curve);
            foreach (var header in new[] { table.TimeMin, table.StepsPerSecond, table.Unit, table.Bias }) digest.AppendData(BitConverter.GetBytes(header));
            foreach (var word in table.Words) digest.AppendData(BitConverter.GetBytes(word));
        }
        var actual = Convert.ToHexString(digest.GetHashAndReset());
        if (actual != CurveDigest)
            throw new InvalidOperationException($"F-Curve samples and tables changed: digest {actual}, expected {CurveDigest}.");
    }

    /// <summary>#291: the package holds weighted cubic segments split into unweighted keys (FCurve.ExpandWeightedCurves,
    /// for the CPU program, the GPU render graph and live parameter changes). Random curves must expand to the keys the
    /// editor's own C# expansion gave before #291 moved it to Core (the digest below): original keys come back as they
    /// are, added keys carry the default weights.</summary>
    private const string ExpansionDigest = "5D4512FA604CDA3DCD827916161353B9083488A75DF29C30EDBDBB663F4AB823";

    private static void VerifyWeightedExpansion()
    {
        var random = new Random(2910);
        var interpolations = new[] { CurveInterpolation.Constant, CurveInterpolation.Linear, CurveInterpolation.Cubic };
        using var digest = System.Security.Cryptography.IncrementalHash.CreateHash(System.Security.Cryptography.HashAlgorithmName.SHA256);
        for (var curveIndex = 0; curveIndex < 400; curveIndex++)
        {
            var keys = new List<FCurveKey>();
            var time = random.NextDouble() * 4 - 2;
            for (var k = 0; k < random.Next(1, 9); k++)
            {
                var weighted = random.Next(2) == 0;
                // Weights outside 0.01 .. 0.99 are clamped; slopes up to 1e4 reach the slope clamp on short spans.
                keys.Add(new FCurveKey(Guid.NewGuid(), time, random.NextDouble() * 20 - 10, (random.NextDouble() * 2 - 1) * Math.Pow(10, random.Next(5)),
                    (random.NextDouble() * 2 - 1) * Math.Pow(10, random.Next(5)), interpolations[random.Next(3)],
                    weighted ? random.NextDouble() * 1.2 - 0.1 : FCurve.DefaultTangentWeight,
                    weighted ? random.NextDouble() * 1.2 - 0.1 : FCurve.DefaultTangentWeight));
                time += (random.Next(4) == 0 ? 1e-7 : 0.001) + random.NextDouble() * 2;
            }
            var expanded = FCurve.ExpandWeightedCurves(keys);
            var original = 0;
            foreach (var key in expanded)
            {
                if (original < keys.Count && ReferenceEquals(key, keys[original])) original++;
                else if (key.InWeight != FCurve.DefaultTangentWeight || key.OutWeight != FCurve.DefaultTangentWeight ||
                         key.Interpolation != CurveInterpolation.Cubic)
                    throw new InvalidOperationException($"An added key of curve {curveIndex} is not an unweighted cubic key.");
                foreach (var number in new[] { key.TimeSeconds, key.Value, key.InSlope, key.OutSlope, key.InWeight, key.OutWeight })
                    digest.AppendData(BitConverter.GetBytes(number));
                digest.AppendData(BitConverter.GetBytes((int)key.Interpolation));
            }
            if (original != keys.Count) throw new InvalidOperationException($"Curve {curveIndex} lost an authored key in the expansion.");
            digest.AppendData(BitConverter.GetBytes(expanded.Count));
        }
        var actual = Convert.ToHexString(digest.GetHashAndReset());
        if (actual != ExpansionDigest)
            throw new InvalidOperationException($"Weighted F-Curve expansion changed: digest {actual}, expected {ExpansionDigest}.");
    }

    private static double[] CoreSample(IReadOnlyList<FCurveKey> keys, double[] times)
    {
        var native = keys.Select(key => new NativeCurveKey
        {
            Time = key.TimeSeconds, Value = key.Value, InSlope = key.InSlope, OutSlope = key.OutSlope,
            InWeight = key.InWeight, OutWeight = key.OutWeight, Interpolation = (uint)key.Interpolation
        }).ToArray();
        var values = new double[times.Length];
        if (libera_curve_sample(native, (uint)native.Length, times, values, (uint)times.Length) != 0)
            throw new InvalidOperationException("libera_curve_sample refused a valid curve.");
        return values;
    }

    private static void VerifyRoundToFloat()
    {
        // .NET converts uint to float with round to nearest, ties to even: the integer path must agree everywhere.
        var random = new Random(270);
        uint[] edges = [0, 1, (1u << 24) - 1, 1u << 24, (1u << 24) + 1, (1u << 24) + 2, (1u << 24) + 3, (1u << 25) + 2,
            (1u << 25) + 6, 0x7fffffffu, 0x80000000u, 0xffffff7fu, 0xffffff80u, 0xffffff81u, 0xffffffffu];
        foreach (var value in edges.Concat(Enumerable.Range(0, 200000).Select(_ => (uint)random.NextInt64(0, 1L << 32))))
        {
            var expected = (float)value;
            var actual = FCurveLut.RoundToFloat(value);
            if (BitConverter.SingleToUInt32Bits(expected) != BitConverter.SingleToUInt32Bits(actual))
                throw new InvalidOperationException($"F-Curve table rounding of {value} gave {actual:R}, not {expected:R}.");
        }
    }

    private static FCurveSnapshot Curve(params (double Time, double Value, CurveInterpolation Interpolation)[] keys) =>
        new(keys.Select(key => new FCurveKey(Guid.NewGuid(), key.Time, key.Value, 0, 0, key.Interpolation)).ToArray());

    private static void VerifySamplesAndClamp()
    {
        var curve = new FCurveSnapshot([
            new(Guid.NewGuid(), 0.5, -2, 0, 3, CurveInterpolation.Cubic),
            new(Guid.NewGuid(), 1.5, 4, -1, 0, CurveInterpolation.Linear),
            new(Guid.NewGuid(), 2.5, 1, 0, 0, CurveInterpolation.Linear)]);
        foreach (var bits in new[] { 8, 16, 24 })
        {
            var lut = FCurveLut.Bake(curve, 64, bits);
            for (var index = 0; index < lut.Samples; index++)
            {
                var time = (float)(0.5 + 2.0 * index / (lut.Samples - 1));
                // The sample's own time may truncate to the step before it; the read is then within one step.
                var read = lut.Lookup(time);
                var tolerance = Math.Abs(lut.Sample(Math.Min(index + 1, lut.Samples - 1)) - lut.Sample(Math.Max(index - 1, 0))) / 256 + 1e-6;
                if (Math.Abs(read - lut.Sample(index)) > tolerance)
                    throw new InvalidOperationException($"F-Curve table ({bits} bit) sample {index} reads {read}, not {lut.Sample(index)}.");
            }
            Same(lut.Lookup(-100f), lut.Sample(0), $"{bits} bit before the range");
            Same(lut.Lookup(0.5f), lut.Sample(0), $"{bits} bit at the first key");
            Same(lut.Lookup(2.5f), lut.Sample(lut.Samples - 1), $"{bits} bit at the last key");
            Same(lut.Lookup(1e30f), lut.Sample(lut.Samples - 1), $"{bits} bit after the range");
            Same(lut.Lookup(float.NaN), lut.Sample(0), $"{bits} bit NaN time");
            if (lut.Words.Length != FCurveLut.WordCount(64, bits))
                throw new InvalidOperationException($"F-Curve table ({bits} bit) has {lut.Words.Length} words.");
        }
        // One key, and keys on one time: the table holds the value everywhere.
        var flat = FCurveLut.Bake(Curve((1, 3.25, CurveInterpolation.Linear)));
        Same(flat.Lookup(0f), 3.25f, "a one-key curve");
        Same(flat.Lookup(7f), 3.25f, "a one-key curve after its key");
    }

    private static void Same(float actual, float expected, string what)
    {
        if (BitConverter.SingleToUInt32Bits(actual) != BitConverter.SingleToUInt32Bits(expected))
            throw new InvalidOperationException($"F-Curve table, {what}: {actual:R}, expected {expected:R}.");
    }

    private static void VerifyErrorBounds()
    {
        // A linear curve: the table's linear reading has no shape error, only the level and the time step.
        var curve = Curve((0, -1, CurveInterpolation.Linear), (2, 5, CurveInterpolation.Linear));
        var random = new Random(271);
        foreach (var bits in new[] { 8, 16, 24 })
        {
            var lut = FCurveLut.Bake(curve, FCurveLut.DefaultSamples, bits);
            var levelSize = lut.Unit * FCurveLut.SubSteps;
            // Half a level, at most one interpolation step (slope 3 / steps per second) and float rounding.
            var bound = levelSize / 2 + 3.0 / lut.StepsPerSecond + 5 * 1e-7;
            if (levelSize > 2.0 * 6 / ((1 << bits) - 1))
                throw new InvalidOperationException($"F-Curve table ({bits} bit) level {levelSize} is coarser than twice the range per level.");
            var worst = 0.0;
            for (var sample = 0; sample < 20000; sample++)
            {
                var time = (float)(random.NextDouble() * 2);
                worst = Math.Max(worst, Math.Abs(lut.Lookup(time) - FCurve.Evaluate(curve, time)));
            }
            if (worst > bound)
                throw new InvalidOperationException($"F-Curve table ({bits} bit) error {worst} exceeds {bound}.");
        }
    }

    // A cubic whose tangents carry it past its keys: the levels lie between the smallest and the largest sample, not
    // between the keys, so the overshoot is not cut off; the error at a sample stays within half a level.
    private static void VerifyOvershoot()
    {
        var curve = new FCurveSnapshot([
            new(Guid.NewGuid(), 0, 0, 0, 12, CurveInterpolation.Cubic),
            new(Guid.NewGuid(), 1, 1, 12, 0, CurveInterpolation.Linear)]);
        const int samples = 512;
        var exact = Enumerable.Range(0, samples).Select(index => FCurve.Evaluate(curve, index / (double)(samples - 1))).ToArray();
        if (exact.Max() < 1.2 || exact.Min() > -0.2) throw new InvalidOperationException("The curve of this check must leave the range of its keys on both sides.");
        foreach (var bits in new[] { 8, 16, 24 })
        {
            var lut = FCurveLut.Bake(curve, samples, bits);
            var levelSize = lut.Unit * (double)FCurveLut.SubSteps;
            if (levelSize > 2 * (exact.Max() - exact.Min()) / ((1 << bits) - 1))
                throw new InvalidOperationException($"F-Curve table ({bits} bit): level {levelSize} is coarser than twice the range per level.");
            for (var index = 0; index < samples; index++)
                if (Math.Abs(lut.Sample(index) - exact[index]) > levelSize / 2 + 1e-6)
                    throw new InvalidOperationException($"F-Curve table ({bits} bit): sample {index} is {lut.Sample(index)}, the curve {exact[index]}.");
        }
    }

    // A program stores equal tables once; another precision, sample count or time range is another table.
    private static void VerifyPool()
    {
        FCurveSnapshot Ramp(double end) => Curve((0, 0, CurveInterpolation.Linear), (end, 1, CurveInterpolation.Linear));
        var pool = new LiberaFx.Converter.Cpu.CurveLutPool();
        if (pool.ToBytes().Length != 0) throw new InvalidOperationException("A program without a table must have an empty CLUT block.");
        var first = pool.Add(FCurveLut.Bake(Ramp(1)));
        var bytes = pool.ToBytes();
        if (pool.Add(FCurveLut.Bake(Ramp(1))) != first || pool.Count != 1 || !pool.ToBytes().AsSpan().SequenceEqual(bytes))
            throw new InvalidOperationException("Two F-Curves with equal tables must share one.");
        var others = new[] { pool.Add(FCurveLut.Bake(Ramp(1), bits: 8)), pool.Add(FCurveLut.Bake(Ramp(1), samples: 64)), pool.Add(FCurveLut.Bake(Ramp(2))) };
        if (!others.SequenceEqual([1u, 2u, 3u]) || pool.Count != 4)
            throw new InvalidOperationException("Tables that differ in precision, samples or time range must stay apart.");
    }

    // A step (a Constant key's jump, two keys at one time) lands on the sample nearest the key, as a hard edge: the
    // table reads only the values on either side, never one in between. A curve without steps stores no markers.
    private static void VerifySteps()
    {
        var constant = Curve((0, 0, CurveInterpolation.Constant), (0.3, 1, CurveInterpolation.Linear), (1, 3, CurveInterpolation.Linear));
        var doubled = Curve((0, 0, CurveInterpolation.Linear), (0.6001, 1, CurveInterpolation.Linear),
            (0.6001, -2, CurveInterpolation.Linear), (1, -2, CurveInterpolation.Linear));
        foreach (var (curve, jump) in new[] { (constant, 0.3), (doubled, 0.6001) })
            foreach (var samples in new[] { 17, 512, 2000 })
                foreach (var bits in new[] { 8, 16, 24 })
                {
                    var lut = FCurveLut.Bake(curve, samples, bits);
                    var dt = 1.0 / (samples - 1);
                    var edge = Math.Round(jump / dt, MidpointRounding.AwayFromZero) * dt;
                    var tolerance = lut.Unit * FCurveLut.SubSteps;
                    var before = FCurve.Evaluate(curve, Math.BitDecrement(jump));
                    var after = FCurve.Evaluate(curve, Math.BitIncrement(jump));
                    if (!lut.Steps || Math.Abs(edge - jump) > dt / 2 + 1e-12)
                        throw new InvalidOperationException($"F-Curve table ({samples}, {bits} bit): the step at {jump} is not marked.");
                    // Just before the snapped edge: the value before the jump; at it: the value after.
                    var held = lut.Lookup((float)edge - 1e-5f);
                    var landed = lut.Lookup((float)edge + 1e-6f);
                    if (Math.Abs(held - FCurve.Evaluate(curve, edge - dt)) > tolerance * 2 + 1e-6 && Math.Abs(held - before) > tolerance + 1e-6)
                        throw new InvalidOperationException($"F-Curve table ({samples}, {bits} bit): {held} before the step at {edge}.");
                    if (Math.Abs(landed - after) > tolerance + Math.Abs(FCurve.Evaluate(curve, edge + dt) - after) + 1e-6)
                        throw new InvalidOperationException($"F-Curve table ({samples}, {bits} bit): {landed} after the step at {edge}.");
                    // No value between the two sides across the held sample.
                    var low = Math.Min(before, after) + 0.25 * Math.Abs(after - before);
                    var high = Math.Max(before, after) - 0.25 * Math.Abs(after - before);
                    for (var time = edge - dt; time < edge; time += dt / 64)
                        if (lut.Lookup((float)time) is var value && value > low && value < high)
                            throw new InvalidOperationException($"F-Curve table ({samples}, {bits} bit): {value} at {time} is between the step's sides.");
                }
        if (FCurveLut.Bake(Curve((0, 0, CurveInterpolation.Linear), (1, 1, CurveInterpolation.Cubic))).Steps)
            throw new InvalidOperationException("F-Curve table: a curve without steps stores step markers.");
    }

    private static void VerifySettings()
    {
        var node = new GraphNodeSnapshot(Guid.NewGuid(), GraphNodeKind.FloatFCurve, "Curve", 0, 0, "Float",
            GraphPortCategory.Parameter, Parameters: [
                new(CurveLutSettings.ModeParameterId, "string", System.Text.Json.JsonSerializer.SerializeToElement("off")),
                new(CurveLutSettings.SamplesParameterId, "int", System.Text.Json.JsonSerializer.SerializeToElement(64)),
                new(CurveLutSettings.BitsParameterId, "string", System.Text.Json.JsonSerializer.SerializeToElement("24"))]);
        var resolved = CurveLutSettings.Default.For(node);
        if (resolved != new CurveLutSettings(false, 64, 24))
            throw new InvalidOperationException($"F-Curve table node overrides resolved to {resolved}.");
        using (CurveLutSettings.Use(new CurveLutSettings(true, 128, 8)))
        {
            var plain = CurveLutSettings.Current.For(node with { Parameters = [] });
            if (plain != new CurveLutSettings(true, 128, 8))
                throw new InvalidOperationException($"F-Curve table effect defaults resolved to {plain}.");
        }
        if (CurveLutSettings.Current != CurveLutSettings.Default)
            throw new InvalidOperationException("F-Curve table effect defaults outlived their scope.");
    }
}
