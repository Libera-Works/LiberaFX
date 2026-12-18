using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;
using LiberaFx.Services.Native;

namespace LiberaFx.Models.Graph;

/// <summary>
/// #291: an authored F-Curve evaluated by Core (libera_curve_sample, weighted tangents included). The editor previews
/// curves and bakes their tables (<see cref="FCurveLut"/>) through it, in the editor and in the command-line converter
/// alike; C# keeps no copy of the evaluation.
/// </summary>
public sealed class CoreCurve
{
    [StructLayout(LayoutKind.Sequential)]
    private struct Key
    {
        public double Time, Value, InSlope, OutSlope, InWeight, OutWeight;
        public uint Interpolation, Reserved;
    }

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    private delegate int SampleFunction(Key[] keys, uint keyCount, double[] times, [Out] double[] values, uint count);

    private static readonly ConditionalWeakTable<FCurveSnapshot, CoreCurve> Cache = new();
    private readonly Key[] _keys;

    public CoreCurve(IReadOnlyList<FCurveKey> keys)
    {
        _keys = new Key[keys.Count];
        for (var index = 0; index < keys.Count; index++)
        {
            var key = keys[index];
            _keys[index] = new Key
            {
                Time = key.TimeSeconds, Value = key.Value, InSlope = key.InSlope, OutSlope = key.OutSlope,
                InWeight = key.InWeight, OutWeight = key.OutWeight, Interpolation = (uint)key.Interpolation
            };
        }
    }

    /// <summary>The curve of a snapshot (snapshots do not change, so one stays with each).</summary>
    public static CoreCurve Of(FCurveSnapshot curve) => Cache.GetValue(curve, snapshot => new CoreCurve(snapshot.Keys));

    public double Evaluate(double timeSeconds) => Evaluate([timeSeconds])[0];

    public double[] Evaluate(double[] timesSeconds)
    {
        var values = new double[timesSeconds.Length];
        var result = CoreLibrary.Function<SampleFunction>("libera_curve_sample")(_keys, (uint)_keys.Length, timesSeconds, values,
            (uint)timesSeconds.Length);
        if (result != 0) throw new InvalidDataException($"The F-Curve cannot be evaluated (Core result {result}).");
        return values;
    }
}
