namespace LiberaGpu.Core;

/// <summary>
/// Point Set reads in GPU programs (docs/design/point-sets-attributes.md). The GPU twin of the CPU
/// Point Set nodes: a Sample picks a Location (Float4: set * 4 + domain, index, u, v), a Read
/// interpolates an attribute there, a Count gives the points or triangles of a set. Sets are named
/// in the Attribute Graph and indexed through the scope's table, packed after the World Fields.
/// </summary>
public static class GpuPointSets
{
    // 6 Binormal and 7 Scale: a curve's frame and knot scale; other sets give normal x tangent and 1 (#105).
    public static IReadOnlyList<string> Attributes { get; } = ["Position", "Normal", "Tangent", "UV0", "UV1", "Color", "Binormal", "Scale"];
    // Picks: 0 vertex, 1 surface (random by area or length), then curve sets only: 2 curve (index = global u),
    // 3 sweep (effect time / duration), 4 uniform (spread over the particles spawned in this step).
    public static IReadOnlyList<string> Domains { get; } = ["vertex", "surface", "curve", "sweep", "uniform"];

    public static bool IsCurvePick(int domain) => domain is >= 2 and <= 4;

    public static GpuType AttributeType(int attribute) => attribute switch
    {
        0 or 1 or 6 or 7 => GpuType.Float3,
        3 or 4 => GpuType.Float2,
        _ => GpuType.Float4
    };

    public static bool IsPointSetOp(GpuOp op) => op is GpuOp.PointSetSample or GpuOp.PointSetRead or GpuOp.PointSetCount;

    /// <summary>Distinct Point Set names a program samples or counts, in first-use order.</summary>
    public static IReadOnlyList<string> Used(GpuProgram program) =>
        program.Kernels.SelectMany(kernel => kernel.Nodes)
            .Where(node => node.Op is GpuOp.PointSetSample or GpuOp.PointSetCount && node.Resource is not null)
            .Select(node => node.Resource!).Distinct(StringComparer.Ordinal).ToArray();

    public static bool Reads(GpuProgram program) => program.Kernels.Any(kernel => kernel.Nodes.Any(node => IsPointSetOp(node.Op)));

    internal static int Index(IReadOnlyList<string> table, string set)
    {
        for (var index = 0; index < table.Count; ++index)
            if (string.Equals(table[index], set, StringComparison.Ordinal)) return index;
        throw new InvalidOperationException($"Point Set '{set}' is not in the Attribute Graph.");
    }
}
