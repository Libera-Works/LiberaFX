using LiberaFx.Converter.Gpu;

namespace LiberaFx.Models.Graph;

/// <summary>
/// #270: an F-Curve baked into a table (LUT) when a package is converted (<see cref="GpuCurveTable"/>, the one bake and
/// lookup the CPU VM, the GPU interpreter and the editor share). Samples come from Core's evaluation of the
/// authored curve (<see cref="CoreCurve"/>, weighted tangents included, #291) over the keys' time range; outside it the end samples hold.
/// </summary>
public static class FCurveLut
{
    public const int DefaultSamples = GpuCurveTable.DefaultSamples;
    public const int DefaultBits = GpuCurveTable.DefaultBits;
    public const int MinSamples = GpuCurveTable.MinSamples;
    public const int MaxSamples = GpuCurveTable.MaxSamples;
    public const int SubSteps = GpuCurveTable.SubSteps;

    public static bool ValidBits(int bits) => GpuCurveTable.ValidBits(bits);

    public static int WordCount(int samples, int bits) => GpuCurveTable.WordCount(samples, bits);

    public static float RoundToFloat(uint value) => GpuCurveTable.RoundToFloat(value);

    public static GpuCurveTable Bake(FCurveSnapshot curve, int samples = DefaultSamples, int bits = DefaultBits)
    {
        var keys = curve.Keys;
        return GpuCurveTable.Bake(CoreCurve.Of(curve).Evaluate, keys.Count == 0 ? 0 : keys[0].TimeSeconds,
            keys.Count == 0 ? 1 : keys[^1].TimeSeconds, samples, bits, Steps(keys));
    }

    /// <summary>The jumps: the end of each Constant segment, and two keys at one time.</summary>
    public static IEnumerable<double> Steps(IReadOnlyList<FCurveKey> keys)
    {
        for (var index = 0; index + 1 < keys.Count; index++)
            if (keys[index].Interpolation == CurveInterpolation.Constant || keys[index + 1].TimeSeconds - keys[index].TimeSeconds <= 1e-9)
                yield return keys[index + 1].TimeSeconds;
    }
}
