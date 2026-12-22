namespace LiberaFx.Converter.Gpu;

/// <summary>
/// Point Set reads in GPU programs (docs/design/point-sets-attributes.md). The GPU twin of the CPU
/// Point Set nodes: a Sample picks a Location (Float4: set * 4 + domain, index, u, v), a Read
/// interpolates an attribute there, a Count gives the points or triangles of a set. Sets are named
/// in the Attribute Graph and indexed through the scope's table, packed after the World Fields.
/// </summary>
public static class GpuPointSets
{
    // 6 Binormal and 7 Scale: a curve's frame and knot scale; other sets give normal x tangent and 1 (#105).
    // 8 BoneIndices and 9 BoneWeights (#101): a skinned set's four bones and weights; the packet carries them as runtime
    // columns 24 and 25, after the user columns (RuntimeColumn).
    public static IReadOnlyList<string> Attributes { get; } = ["Position", "Normal", "Tangent", "UV0", "UV1", "Color", "Binormal", "Scale", "BoneIndices", "BoneWeights"];
    public static bool IsBoneAttribute(int attribute) => attribute is 8 or 9;
    public static int RuntimeColumn(int attribute) => IsBoneAttribute(attribute) ? 24 + attribute - 8 : attribute;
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

    // #107 user attribute columns: a PointSetRead with Resource = the attribute name reads user column k as runtime
    // attribute FirstUserColumn + k (bound per scope by GpuPointSetBinding; unbound reads zeros). Type: Float..Float4.
    public const int FirstUserColumn = 8, MaximumUserColumns = 16;
    public static bool IsUserRead(GpuNode node) => node.Op == GpuOp.PointSetRead && node.Resource is not null;
    public static bool IsUserType(GpuType type) => type is GpuType.Float or GpuType.Float2 or GpuType.Float3 or GpuType.Float4;
    public static GpuType UserType(int width) => width switch
    {
        1 => GpuType.Float, 2 => GpuType.Float2, 3 => GpuType.Float3, 4 => GpuType.Float4,
        _ => throw new ArgumentOutOfRangeException(nameof(width))
    };
    public static int UserWidth(GpuType type) => type switch
    {
        GpuType.Float => 1, GpuType.Float2 => 2, GpuType.Float3 => 3, GpuType.Float4 => 4,
        _ => throw new ArgumentOutOfRangeException(nameof(type))
    };
    public static readonly IReadOnlyList<string> UserTypeNames = ["Float", "Float2", "Float3", "Float4"];

    /// <summary>Distinct user attribute names a program reads, in first-use order.</summary>
    public static IReadOnlyList<string> UsedAttributes(GpuProgram program) =>
        program.Kernels.SelectMany(kernel => kernel.Nodes).Where(IsUserRead).Select(node => node.Resource!)
            .Distinct(StringComparer.Ordinal).ToArray();

    public static bool IsPointSetOp(GpuOp op) => op is GpuOp.PointSetSample or GpuOp.PointSetRead or GpuOp.PointSetCount;

    /// <summary>Distinct Point Set names a program samples or counts, in first-use order.</summary>
    public static IReadOnlyList<string> Used(GpuProgram program) =>
        program.Kernels.SelectMany(kernel => kernel.Nodes)
            .Where(node => node.Op is GpuOp.PointSetSample or GpuOp.PointSetCount && node.Resource is not null)
            .Select(node => node.Resource!).Concat(Spawned(program)).Distinct(StringComparer.Ordinal).ToArray();

    // #192: the shape the Spawn step names, before the effect's compiler replaces it.
    private static IEnumerable<string> Spawned(GpuProgram program) =>
        program.Flow.Select(step => step?.SpawnShape?.PointSet?.Trim()).Where(name => name is { Length: > 0 }).Select(name => name!);

    public static bool Reads(GpuProgram program) => Spawned(program).Any() || program.Kernels.Any(kernel => kernel.Nodes.Any(node => IsPointSetOp(node.Op)));

    internal static int Index(IReadOnlyList<string> table, string set)
    {
        for (var index = 0; index < table.Count; ++index)
            if (string.Equals(table[index], set, StringComparison.Ordinal)) return index;
        throw new InvalidOperationException($"Point Set '{set}' is not in the Attribute Graph.");
    }
}
