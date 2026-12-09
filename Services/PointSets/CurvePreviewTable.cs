using System.Runtime.InteropServices;
using LiberaFx.Services.Compilation;
using LiberaFx.Services.Preview;

namespace LiberaFx.Services.PointSets;

// What the Point Set sheet shows: rows per domain, columns, cell values, and which columns can be edited.
public interface IPointSetSheetSource
{
    int Count(PointSetDomain domain);
    IReadOnlyList<PointSetColumn> ColumnsFor(PointSetDomain domain);
    double[] Values(PointSetDomain domain, int row, PointSetColumn column);
    bool IsEditable(PointSetDomain domain, PointSetColumn column) => false;
}

// A Procedural Spline in the viewer (#105): the knots as rows (the node's knot fields, editable), the segments as
// rows (their two knots and length), and the curve Core evaluates (libera_point_set_curve_preview): 33 samples at
// equal lengths a segment, so the viewer draws exactly what particles sample.
public sealed class CurvePreviewTable : IPointSetSheetSource
{
    public const int SampleFloats = 14, Steps = 32, SamplesPerSegment = Steps + 1;

    // Knot columns: offsets into the 16 knot floats; U (global u, -10) is derived and read-only.
    public static readonly PointSetColumn PositionColumn = new("Position", 3, 0, "Float3");
    public static readonly PointSetColumn ArriveColumn = new("Arrive", 3, 3, "Float3");
    public static readonly PointSetColumn LeaveColumn = new("Leave", 3, 6, "Float3");
    public static readonly PointSetColumn UpColumn = new("Up", 3, 9, "Float3");
    public static readonly PointSetColumn RollColumn = new("Roll", 1, 12, "Float");
    public static readonly PointSetColumn ScaleColumn = new("Scale", 3, 13, "Float3");
    public static readonly PointSetColumn UColumn = new("U", 1, -10, "Float");
    public static readonly IReadOnlyList<PointSetColumn> SegmentColumns = [new("Points", 2, -1, "UInt2"), new("Length", 1, -2, "Float")];

    private readonly float[] _samples;

    public CurvePreviewTable(string name, ProceduralCurve curve, float[] samples)
    {
        Name = name;
        Curve = curve;
        SegmentCount = curve.Closed ? curve.KnotCount : curve.KnotCount - 1;
        if (samples.Length != SegmentCount * SamplesPerSegment * SampleFloats)
            throw new ArgumentException("The samples do not match the curve.", nameof(samples));
        _samples = samples;
        TotalLength = SegmentCount > 0 ? Sample(SegmentCount - 1, Steps)[12] : 0;
    }

    public string Name { get; }
    public ProceduralCurve Curve { get; }
    public int KnotCount => Curve.KnotCount;
    public int SegmentCount { get; }
    public double TotalLength { get; }
    public bool Bezier => Curve.Type == ProceduralCurve.Bezier;

    // Evaluates the curve in the editor's native library.
    public static CurvePreviewTable Evaluate(string name, ProceduralCurve curve)
    {
        var library = NativeLibrary.Load(PreviewNativeLibrary.ResolveLibraryPath());
        var preview = Marshal.GetDelegateForFunctionPointer<Preview>(NativeLibrary.GetExport(library, "libera_point_set_curve_preview"));
        var result = preview(curve.Knots, (uint)curve.KnotCount, curve.Type, curve.Closed ? 1u : 0u, null, 0, out var floats);
        if (result != 4 /* insufficient work: the size */)
            throw new InvalidDataException($"Point Set '{name}': the curve cannot be evaluated (result {result}).");
        var samples = new float[floats];
        result = preview(curve.Knots, (uint)curve.KnotCount, curve.Type, curve.Closed ? 1u : 0u, samples, floats, out _);
        if (result != 0) throw new InvalidDataException($"Point Set '{name}': the curve cannot be evaluated (result {result}).");
        return new CurvePreviewTable(name, curve, samples);
    }

    // The same curve with other knots (an edit), evaluated again.
    public CurvePreviewTable With(float[] knots) => Evaluate(Name, Curve with { Knots = knots });

    // A sample of a segment (j = 0..32): position 0-2, normal 3-5, tangent 6-8, binormal 9-11, length 12, global u 13.
    public ReadOnlySpan<float> Sample(int segment, int step) =>
        _samples.AsSpan((segment * SamplesPerSegment + step) * SampleFloats, SampleFloats);

    // The frame at a knot: the start of its segment, or the end of the last one on an open curve.
    public ReadOnlySpan<float> KnotSample(int knot) =>
        !Curve.Closed && knot == KnotCount - 1 ? Sample(SegmentCount - 1, Steps) : Sample(knot, 0);

    public (float X, float Y, float Z) Knot(int knot, int offset = 0) =>
        (Curve.Knots[knot * 16 + offset], Curve.Knots[knot * 16 + offset + 1], Curve.Knots[knot * 16 + offset + 2]);

    public int Count(PointSetDomain domain) => domain == PointSetDomain.Point ? KnotCount : SegmentCount;

    // Catmull-Rom curves have no handles, so their knots hide Arrive and Leave.
    public IReadOnlyList<PointSetColumn> ColumnsFor(PointSetDomain domain) => domain == PointSetDomain.Primitive ? SegmentColumns
        : Bezier ? [PositionColumn, ArriveColumn, LeaveColumn, UpColumn, RollColumn, ScaleColumn, UColumn]
        : [PositionColumn, UpColumn, RollColumn, ScaleColumn, UColumn];

    public bool IsEditable(PointSetDomain domain, PointSetColumn column) => domain == PointSetDomain.Point && column.Offset >= 0;

    public double[] Values(PointSetDomain domain, int row, PointSetColumn column)
    {
        if (domain == PointSetDomain.Primitive)
        {
            var end = Sample(row, Steps)[12];
            return column.Offset == -1 ? [row, (row + 1) % KnotCount] : [end - Sample(row, 0)[12]];
        }
        if (column.Offset == -10) return [KnotSample(row)[13]];
        var values = new double[column.Width];
        for (var lane = 0; lane < column.Width; lane++) values[lane] = Curve.Knots[row * 16 + column.Offset + lane];
        return values;
    }

    // Edits: each returns the new knot array (16 floats a knot); the caller re-evaluates and writes the node.
    public float[] WithValue(int knot, PointSetColumn column, int lane, float value)
    {
        if (column.Offset < 0 || lane < 0 || lane >= column.Width || knot < 0 || knot >= KnotCount || !float.IsFinite(value))
            throw new ArgumentOutOfRangeException(nameof(column), "Only a knot field takes a finite value.");
        var knots = (float[])Curve.Knots.Clone();
        knots[knot * 16 + column.Offset + lane] = value;
        return knots;
    }

    public float[] Moved(int knot, int offset, float dx, float dy, float dz)
    {
        var knots = (float[])Curve.Knots.Clone();
        knots[knot * 16 + offset] += dx;
        knots[knot * 16 + offset + 1] += dy;
        knots[knot * 16 + offset + 2] += dz;
        return knots;
    }

    // A new knot after `knot`: halfway along its segment (on the curve), or past the end of an open curve by the last step.
    public float[] Inserted(int knot)
    {
        knot = Math.Clamp(knot, 0, KnotCount - 1);
        var added = new float[16];
        Array.Copy(Curve.Knots, knot * 16, added, 0, 16);
        if (knot < SegmentCount)
        {
            var middle = Sample(knot, Steps / 2);
            var tangent = (X: middle[6], Y: middle[7], Z: middle[8]);
            var length = (Sample(knot, Steps)[12] - Sample(knot, 0)[12]) / 6;
            added[0] = middle[0]; added[1] = middle[1]; added[2] = middle[2];
            // Bezier handles along the tangent, a third of a half segment each.
            added[3] = -tangent.X * length; added[4] = -tangent.Y * length; added[5] = -tangent.Z * length;
            added[6] = tangent.X * length; added[7] = tangent.Y * length; added[8] = tangent.Z * length;
        }
        else
        {
            var (x, y, z) = Knot(knot);
            var (px, py, pz) = Knot(knot - 1);
            added[0] = 2 * x - px; added[1] = 2 * y - py; added[2] = 2 * z - pz;
        }
        var knots = new float[Curve.Knots.Length + 16];
        Array.Copy(Curve.Knots, 0, knots, 0, (knot + 1) * 16);
        Array.Copy(added, 0, knots, (knot + 1) * 16, 16);
        Array.Copy(Curve.Knots, (knot + 1) * 16, knots, (knot + 2) * 16, Curve.Knots.Length - (knot + 1) * 16);
        return knots;
    }

    // Without the given knots; a curve keeps at least two.
    public float[]? Removed(IReadOnlySet<int> knots)
    {
        var kept = Enumerable.Range(0, KnotCount).Where(knot => !knots.Contains(knot)).ToArray();
        if (kept.Length < 2 || kept.Length == KnotCount) return null;
        return kept.SelectMany(knot => Curve.Knots.Skip(knot * 16).Take(16)).ToArray();
    }

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    private delegate int Preview(float[] knots, uint count, uint type, uint closed, float[]? samples, uint capacity, out uint floats);
}
