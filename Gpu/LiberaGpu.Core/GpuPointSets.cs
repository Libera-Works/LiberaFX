namespace LiberaGpu.Core;

/// <summary>
/// Point Set reads in GPU programs (docs/design/point-sets-attributes.md). The GPU twin of the CPU
/// Point Set nodes: a Sample picks a Location (Float4: set * 4 + domain, index, u, v), a Read
/// interpolates an attribute there, a Count gives the points or triangles of a set. Sets are named
/// in the Attribute Graph and indexed through the scope's table, packed after the World Fields.
/// </summary>
public static class GpuPointSets
{
    public static IReadOnlyList<string> Attributes { get; } = ["Position", "Normal", "Tangent", "UV0", "UV1", "Color"];
    public static IReadOnlyList<string> Domains { get; } = ["vertex", "surface"];

    public static GpuType AttributeType(int attribute) => attribute switch
    {
        0 or 1 => GpuType.Float3,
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
