namespace LiberaFx.Converter.Gpu;

/// <summary>
/// #270 F-Curve table (docs/design/vm-speed.md, "F-Curve tables"): <see cref="Samples"/> evenly spaced samples of a
/// curve over [start, end], stored as 8, 16 or 24 bit levels above <see cref="Bias"/> in steps of 256 * <see cref="Unit"/>
/// (a power of two), packed low bits first into <see cref="Words"/>. <see cref="Lookup"/> is the one lookup every
/// evaluator repeats operation for operation (Core LbCurveLut.h, the CurveLut section of GpuShared/GpuInterpreterCore.lsl): exact integer interpolation in
/// 256 steps, an integer round to float and an exact multiply, so the only rounding is the final add (24 bit tables
/// round the integer first) and the bits are the same on every platform and GPU.
/// A step (a Constant key's jump, or two keys at one time) snaps to the nearest sample: with <see cref="Steps"/> the
/// words after the levels are one marker bit per sample, and a marked sample holds its value up to the next sample
/// instead of interpolating (a hard edge at most one sample from the key).
/// </summary>
public sealed record GpuCurveTable(float TimeMin, float StepsPerSecond, float Unit, float Bias, int Samples, int Bits,
    uint[] Words, bool Steps = false)
{
    public const int DefaultSamples = 512;
    public const int DefaultBits = 16;
    public const int MinSamples = 2;
    public const int MaxSamples = 8192;
    /// <summary>Interpolation steps between two samples.</summary>
    public const int SubSteps = 256;

    public static bool ValidBits(int bits) => bits is 8 or 16 or 24;

    private static readonly AsyncLocal<(int Samples, int Bits)?> ResolutionValue = new();

    /// <summary>The effect's table resolution and precision while a package compiles (the editor's F-Curve table
    /// settings, <see cref="UseResolution"/>); GPU particle F-Curves bake with it.</summary>
    public static (int Samples, int Bits) Resolution => ResolutionValue.Value ?? (DefaultSamples, DefaultBits);

    public static IDisposable UseResolution(int samples, int bits)
    {
        var previous = ResolutionValue.Value;
        ResolutionValue.Value = (samples, bits);
        return new Scope(() => ResolutionValue.Value = previous);
    }

    private sealed class Scope(Action dispose) : IDisposable
    {
        public void Dispose() => dispose();
    }

    /// <summary>The words of the packed levels as a key (two tables with the same header and words are one).</summary>
    public bool SameAs(GpuCurveTable other) => TimeMin.Equals(other.TimeMin) && StepsPerSecond.Equals(other.StepsPerSecond) &&
        Unit.Equals(other.Unit) && Bias.Equals(other.Bias) && Samples == other.Samples && Bits == other.Bits &&
        Steps == other.Steps && Words.AsSpan().SequenceEqual(other.Words);

    public static int WordCount(int samples, int bits) => (samples * bits + 31) / 32;

    /// <summary>The words of a table: the levels, then with steps one marker bit per sample.</summary>
    public static int WordCount(int samples, int bits, bool steps) => WordCount(samples, bits) + (steps ? (samples + 31) / 32 : 0);

    /// <summary>Samples <paramref name="evaluate"/> at <paramref name="samples"/> times over [start, end] (an empty
    /// range becomes [start, start + 1]) and quantizes them to <paramref name="bits"/> bit levels. Each time in
    /// <paramref name="steps"/> is a jump: it snaps to the nearest sample k, sample k - 1 holds (marker) and sample k
    /// reads the value just after the jump.</summary>
    public static GpuCurveTable Bake(Func<double, double> evaluate, double start, double end,
        int samples = DefaultSamples, int bits = DefaultBits, IEnumerable<double>? steps = null)
    {
        if (samples < MinSamples || samples > MaxSamples) throw new ArgumentOutOfRangeException(nameof(samples));
        if (!ValidBits(bits)) throw new ArgumentOutOfRangeException(nameof(bits));
        if (!(end > start)) end = start + 1;
        double TimeOf(int index) => start + (end - start) * index / (samples - 1);
        var values = new double[samples];
        for (var index = 0; index < samples; index++) values[index] = evaluate(TimeOf(index));
        var markers = new bool[samples];
        var stepped = false;
        foreach (var time in steps ?? [])
        {
            if (!(time > start) || time > end) continue;
            var k = (int)Math.Clamp(Math.Round((time - start) / (end - start) * (samples - 1), MidpointRounding.AwayFromZero), 1, samples - 1);
            markers[k - 1] = stepped = true;
            // Snapped before the jump: the sample reads the value just after it.
            if (TimeOf(k) <= time) values[k] = evaluate(Math.BitIncrement(time));
        }
        var bias = (float)values.Min();
        var range = values.Max() - bias;
        var levels = (1u << bits) - 1;
        // The smallest power of two with levels * 256 * unit >= range: products by it stay exact.
        var unit = 1f;
        if (range > 0)
        {
            var exponent = Math.Max(-126, (int)Math.Ceiling(Math.Log2(range / ((double)levels * SubSteps))));
            while ((double)levels * SubSteps * Math.ScaleB(1, exponent) < range) exponent++;
            unit = (float)Math.ScaleB(1, exponent);
        }
        var levelSize = (double)unit * SubSteps;
        var words = new uint[WordCount(samples, bits, stepped)];
        var markerWord = WordCount(samples, bits);
        for (var index = 0; index < samples; index++)
            if (markers[index]) words[markerWord + index / 32] |= 1u << (index % 32);
        for (var index = 0; index < samples; index++)
        {
            var level = range > 0 ? (uint)Math.Clamp(Math.Round((values[index] - bias) / levelSize), 0, levels) : 0u;
            var bit = index * bits;
            var offset = bit % 32;
            words[bit / 32] |= level << offset;
            if (offset + bits > 32) words[bit / 32 + 1] |= level >> (32 - offset);
        }
        return new GpuCurveTable((float)start, (float)((double)(samples - 1) * SubSteps / (end - start)), unit, bias,
            samples, bits, words, stepped);
    }

    /// <summary>The stored level of sample <paramref name="index"/>.</summary>
    public uint Level(int index)
    {
        var bit = index * Bits;
        var offset = bit % 32;
        var value = Words[bit / 32] >> offset;
        if (offset + Bits > 32) value |= Words[bit / 32 + 1] << (32 - offset);
        return value & ((1u << Bits) - 1);
    }

    /// <summary>Whether sample <paramref name="index"/> holds its value up to the next sample (a snapped step).</summary>
    public bool Holds(int index) => Steps && (Words[WordCount(Samples, Bits) + index / 32] >> (index % 32) & 1u) != 0;

    /// <summary>Sample <paramref name="index"/> as the lookup reads it at the sample's own step.</summary>
    public float Sample(int index) => Bias + RoundToFloat(Level(index) * (uint)SubSteps) * Unit;

    /// <summary><paramref name="value"/> rounded to the nearest float (ties to even) with integer operations; exact
    /// below 2^24. The top bit comes from the float's exponent, corrected by an integer check.</summary>
    public static float RoundToFloat(uint value)
    {
        if (value < (1u << 24)) return value;
        var top = (int)((BitConverter.SingleToUInt32Bits((float)value) >> 23) - 127);
        top = top > 31 ? 31 : top;
        if ((value >> top) == 0) top--;
        var shift = top - 23;
        var mantissa = value >> shift;
        var rest = value - (mantissa << shift);
        var half = 1u << (shift - 1);
        if (rest > half || (rest == half && (mantissa & 1u) != 0)) mantissa++;
        return mantissa * BitConverter.UInt32BitsToSingle((uint)(127 + shift) << 23);
    }

    /// <summary>q = (t - TimeMin) * StepsPerSecond clamped to [0, (Samples - 1) * 256] (NaN reads 0), truncated;
    /// i = min(q / 256, Samples - 2); f = q - 256 i, 0 when sample i holds and f &lt; 256;
    /// Bias + RoundToFloat(a (256 - f) + b f) * Unit.</summary>
    public float Lookup(float time)
    {
        var q = (time - TimeMin) * StepsPerSecond;
        q = q >= 0f ? q : 0f;
        var last = (float)((Samples - 1) * SubSteps);
        q = q < last ? q : last;
        var steps = (uint)q;
        var index = Math.Min(steps / SubSteps, (uint)(Samples - 2));
        var fraction = steps - index * SubSteps;
        if (fraction < SubSteps && Holds((int)index)) fraction = 0;
        var mixed = Level((int)index) * (SubSteps - fraction) + Level((int)index + 1) * fraction;
        return Bias + RoundToFloat(mixed) * Unit;
    }
}
