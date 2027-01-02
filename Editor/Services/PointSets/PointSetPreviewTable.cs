using System.Globalization;
using LiberaFx.Services.Procedural;

namespace LiberaFx.Services.PointSets;

public enum PointSetDomain { Point, Primitive }

// One attribute column: a name, its lanes and where it starts in a Core vertex (18 floats).
public sealed record PointSetColumn(string Name, int Width, int Offset, string Type);

// The editor's copy of a Point Set, made from the same Core vertex data the runtime samples:
// positions relative to the model pivot (as LbPointSet does), triangles from the index buffer.
public sealed class PointSetPreviewTable : IPointSetSheetSource
{
    public static readonly IReadOnlyList<PointSetColumn> PointColumns =
    [
        new("Position", 3, 0, "Float3"), new("Normal", 3, 3, "Float3"), new("Tangent", 4, 6, "Float4"),
        new("UV0", 2, 10, "Float2"), new("UV1", 2, 12, "Float2"), new("Color", 4, 14, "Float4"),
    ];

    // Primitive columns are derived: corner point indices, area and the geometric normal.
    public static readonly IReadOnlyList<PointSetColumn> PrimitiveColumns =
    [
        new("Points", 3, -1, "UInt3"), new("Area", 1, -2, "Float"), new("Normal", 3, -3, "Float3"),
    ];

    private const int Stride = ProceduralMeshPreview.VertexFloats;
    private readonly float[] _vertices;
    private readonly int[] _indices;
    private readonly double[] _areas;

    public PointSetPreviewTable(string name, float[] vertices, int[] indices, float[]? pivot = null)
    {
        if (vertices.Length % Stride != 0) throw new ArgumentException("A Point Set vertex has 18 floats.", nameof(vertices));
        Name = name;
        _vertices = (float[])vertices.Clone();
        if (pivot is { Length: 3 })
            for (var i = 0; i < _vertices.Length; i += Stride)
                for (var lane = 0; lane < 3; lane++) _vertices[i + lane] -= pivot[lane];
        PointCount = _vertices.Length / Stride;
        _indices = indices.Length % 3 == 0 && indices.All(index => index >= 0 && index < PointCount)
            ? indices : throw new ArgumentException("Point Set triangles must index existing points.", nameof(indices));
        PrimitiveCount = _indices.Length / 3;
        _areas = new double[PrimitiveCount];
        for (var triangle = 0; triangle < PrimitiveCount; triangle++)
        {
            GeometricNormal(triangle, out var length);
            _areas[triangle] = length * .5;
            TotalArea += _areas[triangle];
        }
        if (PointCount > 0)
        {
            BoundsMin = [float.PositiveInfinity, float.PositiveInfinity, float.PositiveInfinity];
            BoundsMax = [float.NegativeInfinity, float.NegativeInfinity, float.NegativeInfinity];
            for (var point = 0; point < PointCount; point++)
                for (var lane = 0; lane < 3; lane++)
                {
                    BoundsMin[lane] = Math.Min(BoundsMin[lane], _vertices[point * Stride + lane]);
                    BoundsMax[lane] = Math.Max(BoundsMax[lane], _vertices[point * Stride + lane]);
                }
        }
    }

    internal static PointSetPreviewTable FromFrame(string name, ProceduralMeshPreviewFrame frame) =>
        new(name, frame.Vertices, frame.Indices, frame.Pivot);

    /// <summary>The lines of a set without triangles; the sheet lists its points only.</summary>
    public int LineCount { get; init; }

    // The attributes that baked points bring by name (#116): the k-th one is column Offset -10 - k.
    private const int FirstNamed = -10;
    private IReadOnlyList<Bake.BakeFile.PointColumn> _named = [];
    public IReadOnlyList<Bake.BakeFile.PointColumn> Named
    {
        get => _named;
        init => _named = value.All(column => column.Values.Length == PointCount * column.Width) ? value
            : throw new ArgumentException("A named attribute has its values for every point.", nameof(value));
    }

    /// <summary>The points that a card of BakedPointSources, or a frozen Point Set, keeps.</summary>
    internal static (PointSetPreviewTable Table, ProceduralMeshPreviewFrame Frame) FromBaked(string name, byte[] bytes)
    {
        var data = Bake.BakeFile.Read(bytes);
        const int channels = Bake.BakeFile.PointChannels;
        var vertices = new float[data.Values.Length / channels * Stride];
        for (var point = 0; point < vertices.Length / Stride; point++)
        {
            var from = data.Values.AsSpan(point * channels, channels);
            var to = vertices.AsSpan(point * Stride, Stride);
            from[..6].CopyTo(to); // position, normal
            to[9] = 1; // no tangent, as in Core (LbPointSetFreeze.cpp)
            from[10..12].CopyTo(to[10..]); // uv0
            from[6..10].CopyTo(to[14..]); // colour
        }
        var triangles = data.PointPrimitive == Bake.BakeFile.Primitive.Triangles ? Array.ConvertAll(data.Indices, index => (int)index) : [];
        return (new(name, vertices, triangles)
        {
            LineCount = data.PointPrimitive == Bake.BakeFile.Primitive.Lines ? data.Indices.Length / 2 : 0, Named = data.Columns
        }, ProceduralMeshPreview.FromVertices(vertices, triangles));
    }

    public string Name { get; }
    public int PointCount { get; }
    public int PrimitiveCount { get; }
    public double TotalArea { get; }
    public float[] BoundsMin { get; } = [0, 0, 0];
    public float[] BoundsMax { get; } = [0, 0, 0];
    public ReadOnlySpan<int> Indices => _indices;

    public int Count(PointSetDomain domain) => domain == PointSetDomain.Point ? PointCount : PrimitiveCount;

    // #106 Point Attributes: runs the compiled per-point graph (LFPA) in the editor's native library, as the runtime
    // does when it builds the set, and replaces the Color column and, when the card writes it, the Normal column (#491). Run before Weigh, as the runtime does.
    public bool Recolored { get; private set; }

    public void Recolor(byte[]? rule)
    {
        if (rule is null || PointCount == 0) return;
        var library = System.Runtime.InteropServices.NativeLibrary.Load(LiberaFx.Services.Preview.PreviewNativeLibrary.ResolveLibraryPath());
        var run = System.Runtime.InteropServices.Marshal.GetDelegateForFunctionPointer<AttributesPreview>(
            System.Runtime.InteropServices.NativeLibrary.GetExport(library, "libera_point_set_attributes_preview"));
        var colors = new float[PointCount * 4];
        var normals = new float[PointCount * 3];
        var result = run(rule, (uint)rule.Length, _vertices, (uint)PointCount, colors, normals);
        if (result != 0) throw new InvalidDataException($"Point Set '{Name}': Point Attributes cannot run (result {result}).");
        for (var point = 0; point < PointCount; point++)
        {
            for (var lane = 0; lane < 4; lane++) _vertices[point * Stride + 14 + lane] = colors[point * 4 + lane];
            for (var lane = 0; lane < 3; lane++) _vertices[point * Stride + 3 + lane] = normals[point * 3 + lane];
        }
        Recolored = true;
    }

    // Writes the (recoloured) Color column into Core vertices of the same points, for the 3D view.
    public void CopyColors(float[] vertices)
    {
        if (vertices.Length != PointCount * Stride) return;
        for (var point = 0; point < PointCount; point++)
            for (var lane = 0; lane < 4; lane++) vertices[point * Stride + 14 + lane] = _vertices[point * Stride + 14 + lane];
    }

    private delegate int AttributesPreview(byte[] rule, uint ruleBytes, float[] vertices, uint count, float[] colors, float[]? normals);

    // Point Set Weight: each point's weight (as LbPointSet::weight) and each triangle's pick weight (area * mean).
    public static readonly PointSetColumn WeightColumn = new("Weight", 1, -4, "Float");
    private double[]? _pointWeights, _primitiveWeights;
    public bool Weighted => _pointWeights is not null;

    public void Weigh(LiberaFx.Converter.Cpu.PointSetWeighting? weighting)
    {
        // Bone groups and material sections need the engine's skin and sub-meshes, which the preview does not have.
        if (weighting is null || weighting.HasNames)
        {
            _pointWeights = _primitiveWeights = null;
            return;
        }
        var offset = PointColumns[weighting.Attribute].Offset + weighting.Lane;
        _pointWeights = new double[PointCount];
        for (var point = 0; point < PointCount; point++)
        {
            double value = _vertices[point * Stride + offset];
            _pointWeights[point] = weighting.High == weighting.Low ? (value >= weighting.Low ? 1 : 0)
                : Math.Clamp((value - weighting.Low) / ((double)weighting.High - weighting.Low), 0, 1);
        }
        _primitiveWeights = new double[PrimitiveCount];
        for (var triangle = 0; triangle < PrimitiveCount; triangle++)
            _primitiveWeights[triangle] = _areas[triangle] * (_pointWeights[_indices[triangle * 3]] +
                _pointWeights[_indices[triangle * 3 + 1]] + _pointWeights[_indices[triangle * 3 + 2]]) / 3;
    }

    // The columns shown for a domain: the attributes, then Weight when the set is weighted.
    public IReadOnlyList<PointSetColumn> ColumnsFor(PointSetDomain domain) =>
        [.. Columns(domain), .. domain == PointSetDomain.Point ? NamedColumns() : [], .. Weighted ? [WeightColumn] : Array.Empty<PointSetColumn>()];
    private IEnumerable<PointSetColumn> NamedColumns() =>
        _named.Select((column, index) => new PointSetColumn(column.Name, column.Width, FirstNamed - index, column.Width == 1 ? "Float" : "Float" + column.Width));
    public static IReadOnlyList<PointSetColumn> Columns(PointSetDomain domain) =>
        domain == PointSetDomain.Point ? PointColumns : PrimitiveColumns;

    public (float X, float Y, float Z) Position(int point) =>
        (_vertices[point * Stride], _vertices[point * Stride + 1], _vertices[point * Stride + 2]);

    public (int A, int B, int C) Triangle(int primitive) =>
        (_indices[primitive * 3], _indices[primitive * 3 + 1], _indices[primitive * 3 + 2]);

    public double Area(int primitive) => _areas[primitive];

    // The values of one cell, for a column of either domain.
    public double[] Values(PointSetDomain domain, int row, PointSetColumn column)
    {
        if (column.Offset == -4)
            return [(domain == PointSetDomain.Point ? _pointWeights : _primitiveWeights) is { } weights ? weights[row] : 1];
        if (domain == PointSetDomain.Point)
        {
            var values = new double[column.Width];
            if (column.Offset <= FirstNamed)
            {
                for (var lane = 0; lane < column.Width; lane++) values[lane] = _named[FirstNamed - column.Offset].Values[row * column.Width + lane];
                return values;
            }
            for (var lane = 0; lane < column.Width; lane++) values[lane] = _vertices[row * Stride + column.Offset + lane];
            return values;
        }
        return column.Offset switch
        {
            -1 => [_indices[row * 3], _indices[row * 3 + 1], _indices[row * 3 + 2]],
            -2 => [_areas[row]],
            _ => GeometricNormalValues(row),
        };
    }

    public string Format(PointSetDomain domain, int row, PointSetColumn column)
    {
        var values = Values(domain, row, column);
        var integer = column.Type.StartsWith("UInt", StringComparison.Ordinal);
        return string.Join("  ", values.Select(value => integer
            ? ((long)value).ToString(CultureInfo.InvariantCulture)
            : value.ToString("0.000", CultureInfo.InvariantCulture)));
    }

    private double[] GeometricNormalValues(int primitive)
    {
        var n = GeometricNormal(primitive, out var length);
        return length > 1e-12 ? [n.X / length, n.Y / length, n.Z / length] : [0, 1, 0];
    }

    private (double X, double Y, double Z) GeometricNormal(int primitive, out double length)
    {
        var (a, b, c) = Triangle(primitive);
        var pa = Position(a); var pb = Position(b); var pc = Position(c);
        double ux = pb.X - pa.X, uy = pb.Y - pa.Y, uz = pb.Z - pa.Z;
        double vx = pc.X - pa.X, vy = pc.Y - pa.Y, vz = pc.Z - pa.Z;
        // (b - a) x (c - a), as LbPointSet's fallback computes it.
        var n = (X: uy * vz - uz * vy, Y: uz * vx - ux * vz, Z: ux * vy - uy * vx);
        length = Math.Sqrt(n.X * n.X + n.Y * n.Y + n.Z * n.Z);
        return n;
    }
}
