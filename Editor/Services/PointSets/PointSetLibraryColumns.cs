using System.Buffers.Binary;
using System.Text;
using LiberaFx.Models.Graph;
using LiberaFx.Converter.Cpu;
using LiberaFx.Services.Bake;
using LiberaFx.Services.Gpu;
using LiberaFx.Converter.Gpu;

namespace LiberaFx.Services.PointSets;

/// <summary>
/// #244 (shared-libraries.md §5.4): the attribute layout of a soft Point Set library. A .lfxpts file lists the columns its
/// output gives (the built-in columns its source stores, then the columns of its points: the Letter of a Text, the values of a
/// Point File; a library holds no Point Attributes card, the effect's own card makes such columns); a package
/// slot lists the columns of the library the effect reads. A library fits a slot when it gives every column the slot
/// lists with the same type; extra columns are fine.
/// Encoding: u8 count, then per column u8 width (1..4 floats), u8 name length (1..64), ASCII name.
/// </summary>
public static class PointSetLibraryColumns
{
    public const int Maximum = 32;

    private static readonly PointAttributeColumns.Column[] Mesh =
    [
        new("Position", 3), new("Normal", 3), new("Tangent", 4), new("UV0", 2), new("UV1", 2), new("Color", 4)
    ];

    private static readonly PointAttributeColumns.Column[] Curve = [.. Mesh, new("Binormal", 3), new("Scale", 3)];

    // Frozen points (bake.md §2.1) store position, normal, colour and uv0 only.
    private static readonly PointAttributeColumns.Column[] Frozen = [new("Position", 3), new("Normal", 3), new("UV0", 2), new("Color", 4)];

    /// <summary>
    /// The built-in columns the source of a library payload stores: a Procedural Model or Engine Mesh (0, 3) all six, a
    /// Procedural Spline (5) also Binormal and Scale, frozen points (8) Position, Normal, UV0 and Color.
    /// </summary>
    public static IReadOnlyList<PointAttributeColumns.Column> BuiltIn(byte[] payload) => payload.Length == 0 ? Mesh : payload[0] switch
    {
        5 => Curve,
        8 => Frozen,
        _ => Mesh
    };

    /// <summary>The built-in columns of the payload's source followed by the columns that its points bring (#447).</summary>
    public static IReadOnlyList<PointAttributeColumns.Column> Of(byte[] payload) => [.. BuiltIn(payload), .. Own(payload)];

    // Source 5: the attributes of its parts. Source 8: u8 8, u32 length, the LFBK, which names its columns.
    private static IEnumerable<PointAttributeColumns.Column> Own(byte[] payload) => payload is [5, ..] ? ProceduralCurve.Columns(payload) : payload is not [8, _, _, _, _, ..] ? []
        : BakeFile.Read(payload.AsSpan(5, BinaryPrimitives.ReadInt32LittleEndian(payload.AsSpan(1)))).Columns
            .Select(column => new PointAttributeColumns.Column(column.Name, column.Width));

    public static void Write(BinaryWriter writer, IReadOnlyList<PointAttributeColumns.Column> columns)
    {
        if (columns.Count > Maximum) throw new InvalidDataException($"A Point Set library lists at most {Maximum} attributes.");
        writer.Write((byte)columns.Count);
        foreach (var column in columns)
        {
            var name = Encoding.ASCII.GetBytes(column.Name);
            if (column.Width is < 1 or > 4 || name.Length is 0 or > PointAttributeColumns.MaximumNameLength)
                throw new InvalidDataException($"Attribute '{column.Name}' cannot be written to a Point Set library.");
            writer.Write((byte)column.Width);
            writer.Write((byte)name.Length);
            writer.Write(name);
        }
    }

    public static IReadOnlyList<PointAttributeColumns.Column> Read(BinaryReader reader)
    {
        var count = reader.ReadByte();
        if (count > Maximum) throw new InvalidDataException("Invalid Point Set library attribute list.");
        var columns = new PointAttributeColumns.Column[count];
        for (var index = 0; index < count; index++)
        {
            var width = reader.ReadByte();
            var length = reader.ReadByte();
            if (width is < 1 or > 4 || length is 0 or > PointAttributeColumns.MaximumNameLength)
                throw new InvalidDataException("Invalid Point Set library attribute list.");
            columns[index] = new(Encoding.ASCII.GetString(reader.ReadBytes(length)), width);
        }
        return columns;
    }

    /// <summary>
    /// The columns a graph reads from Point Sets, by name: the wired outputs of Point Set Read (built-in columns), the
    /// names of Read Point Attribute (user columns) and the pointSetRead calls of GPU particles, in the graph and every
    /// nested graph.
    /// </summary>
    public static HashSet<string> Reads(GraphSnapshot graph)
    {
        var names = new HashSet<string>(StringComparer.Ordinal);
        Collect(graph, names, 0);
        return names;
    }

    private static void Collect(GraphSnapshot graph, HashSet<string> names, int depth)
    {
        if (depth > 32) return;
        graph = CurveNodes.Expand(graph);
        foreach (var node in graph.Nodes)
        {
            if (node.Kind.Value == "PointSetRead")
            {
                foreach (var edge in graph.Connections)
                    if (edge.SourceNodeId == node.Id && edge.SourcePortId is { } port) names.Add(port);
            }
            else if (node.Kind.Value == "PointSetReadAttribute")
                names.Add(PointAttributeReadSchema.Name(node.Parameters));
            else if (node.KindDomain == "GpuParticle")
                foreach (var kernel in GpuParticleEditorService.ReadState(node).Program.Kernels)
                    foreach (var read in kernel.Nodes.Where(gpu => gpu.Op == GpuOp.PointSetRead))
                    {
                        if (read.Resource is { } user) names.Add(user);
                        else if (read.ComponentIndex is { } attribute && attribute < GpuPointSets.Attributes.Count)
                            names.Add(GpuPointSets.Attributes[attribute]);
                    }
            if (node.ChildGraph is { } child) Collect(child, names, depth + 1);
        }
    }

    /// <summary>The columns of <paramref name="given"/> that <paramref name="reads"/> names (what a slot requires).</summary>
    public static IReadOnlyList<PointAttributeColumns.Column> Required(IReadOnlyList<PointAttributeColumns.Column> given,
        IReadOnlySet<string> reads) => given.Where(column => reads.Contains(column.Name)).ToArray();

    /// <summary>The first column of <paramref name="required"/> that <paramref name="given"/> lacks or types otherwise.</summary>
    public static string? Mismatch(IReadOnlyList<PointAttributeColumns.Column> required, IReadOnlyList<PointAttributeColumns.Column> given)
    {
        foreach (var column in required)
        {
            var found = given.FirstOrDefault(item => item.Name == column.Name);
            if (found is null) return $"has no attribute '{column.Name}' ({column.Type})";
            if (found.Width != column.Width) return $"has attribute '{column.Name}' as {found.Type}, not {column.Type}";
        }
        return null;
    }
}
