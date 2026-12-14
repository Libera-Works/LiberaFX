using LiberaFx.Models.Graph;
using Source = LiberaFx.Services.Compilation.CameraLoweringBuilder.Source;

namespace LiberaFx.Services.Compilation;

/// <summary>
/// #205 Compose Vector2 / Compose Vector3 and #206 Transform Between Points lower into ordinary vector and matrix
/// nodes before anything compiles (docs/design/two-point-transform.md), so the CPU VM, CPU and GPU Render Graphs and
/// every engine evaluate them with nothing new:
/// <list type="bullet">
/// <item><b>Compose Vector2/3</b>: Compose Vector4 (unused lanes 0) followed by Vector4 to Vector2/3.</item>
/// <item><b>Transform Between Points</b>: a column-vector 3x4 matrix (Compose Matrix rows) whose Length axis column is
/// the unit direction Start → End times the distance, whose other two columns are scaled by Width, and whose
/// translation is the midpoint (Pivot Center) or Start. The axis after the Length axis (Y for X and Z, Z for Y) is Up
/// projected off the direction; the last axis completes a right-handed frame. Up parallel to the direction falls back
/// to +Z, then +X. Start = End gives no rotation and length 0.</item>
/// </list>
/// Lowered node ids derive from the authored node, so a compile is deterministic.
/// </summary>
public static class TwoPointTransformLowering
{
    public const string ComposeVector2Kind = "ComposeVector2";
    public const string ComposeVector3Kind = "ComposeVector3";
    public const string TwoPointKind = "TwoPointTransform";
    /// <summary>Below this distance (metres) Start and End are the same point.</summary>
    public const double SamePointDistance = 1e-6;
    /// <summary>Below this |Up × direction| Up counts as parallel to the direction.</summary>
    public const double ParallelTolerance = 1e-4;

    /// <summary>The id of a node this lowering adds beside <paramref name="authored"/> for <paramref name="role"/>
    /// (deterministic; tests and fixtures name the lowered rows, length and direction by it).</summary>
    public static Guid LoweredId(Guid authored, string role) =>
        new(System.Security.Cryptography.SHA256.HashData(System.Text.Encoding.UTF8.GetBytes(
            $"LiberaFx.{Space}.v1:{authored:D}:{role}")).AsSpan(0, 16), true);

    private const string Space = "TwoPointTransform";

    public static bool IsNode(GraphNodeKind kind) => kind.Value is ComposeVector2Kind or ComposeVector3Kind or TwoPointKind;

    public static GraphSnapshot Lower(GraphSnapshot graph)
    {
        if (!Contains(graph)) return graph;
        var authored = graph.Nodes.Where(node => IsNode(node.Kind)).ToArray();
        var nodes = graph.Nodes.Where(node => !IsNode(node.Kind))
            .Select(node => node.ChildGraph is { } child ? node with { ChildGraph = Lower(child) } : node).ToList();
        var edges = graph.Connections.ToList();
        foreach (var node in authored)
        {
            var b = new CameraLoweringBuilder(Space, node, nodes, edges);
            var incoming = edges.Where(edge => edge.TargetNodeId == node.Id).ToArray();
            Source? Input(string port) => incoming.FirstOrDefault(edge => edge.TargetPortId == port) is { } edge
                ? new Source(edge.SourceNodeId, edge.SourcePortId) : null;
            var outputs = node.Kind.Value == TwoPointKind ? LowerTwoPoint(node, b, Input) : LowerCompose(node, b, Input);
            CameraLoweringBuilder.Redirect(node, outputs, edges);
        }
        return graph with { Nodes = nodes.ToArray(), Connections = edges.ToArray() };
    }

    private static bool Contains(GraphSnapshot graph) =>
        graph.Nodes.Any(node => IsNode(node.Kind) || node.ChildGraph is { } child && Contains(child));

    private static Dictionary<string, Source> LowerCompose(GraphNodeSnapshot node, CameraLoweringBuilder b,
        Func<string, Source?> input)
    {
        var three = node.Kind.Value == ComposeVector3Kind;
        var compose = b.Node("ComposeVector4", "compose",
            ("r", "float", CameraLoweringBuilder.Number(node, "x")),
            ("g", "float", CameraLoweringBuilder.Number(node, "y")),
            ("b", "float", three ? CameraLoweringBuilder.Number(node, "z") : 0d),
            ("a", "float", 0d));
        foreach (var (port, lane) in three ? new[] { ("x", "r"), ("y", "g"), ("z", "b") } : [("x", "r"), ("y", "g")])
            if (input(port) is { } source) b.Wire(source, compose, lane);
        var kind = three ? "Vector4ToVector3" : "Vector4ToVector2";
        var vector = b.Op(kind, "vector", ("a", new Source(compose, CameraLoweringBuilder.OutputPort("ComposeVector4"))));
        return new(StringComparer.Ordinal) { ["value"] = vector };
    }

    private static Dictionary<string, Source> LowerTwoPoint(GraphNodeSnapshot node, CameraLoweringBuilder b,
        Func<string, Source?> input)
    {
        var axis = (int)Math.Round(CameraLoweringBuilder.Number(node, "lengthAxis"));
        var pivot = (int)Math.Round(CameraLoweringBuilder.Number(node, "pivot"));
        if (axis is < 0 or > 2) throw new InvalidDataException($"'{node.Name}': Length axis must be X, Y or Z.");
        if (pivot is < 0 or > 1) throw new InvalidDataException($"'{node.Name}': Pivot must be Center or Start.");
        Source Vector(string port, double[] fallback) =>
            input(port) ?? b.Vector3(port, CameraLoweringBuilder.Vector(node, port, fallback));
        var start = Vector("start", [0, 0, 0]);
        var end = Vector("end", [0, 0, 1]);
        var up = Vector("up", [0, 1, 0]);
        var width = input("width") ?? b.Float("width", CameraLoweringBuilder.Number(node, "width"));

        Source Unary(string kind, string role, Source a) => b.Op(kind, role, ("a", a));
        Source Binary(string kind, string role, Source a, Source c) => b.Op(kind, role, ("a", a), ("b", c));
        Source Lerp(string role, Source a, Source c, Source t) => b.Op("LerpVector3", role, ("a", a), ("b", c), ("c", t));
        Source AtLeast(string role, Source value, double edge) =>
            Binary("Step", role, value, b.Float(role + "Edge", edge));
        Source Unit(int lane) => b.Vector3("unit" + lane, [lane == 0 ? 1 : 0, lane == 1 ? 1 : 0, lane == 2 ? 1 : 0]);

        // The direction, or the Length axis itself when Start = End (no rotation).
        var delta = Binary("SubtractVector3", "delta", end, start);
        var length = Unary("LengthVector3", "length", delta);
        var direction = Unary("NormalizeVector3", "direction", delta);
        var along = Lerp("along", Unit(axis), direction, AtLeast("apart", length, SamePointDistance));

        // Side = Up × along, falling back to +Z, then +X, when Up is parallel to the direction.
        var upSide = Binary("CrossVector3", "upSide", Unary("NormalizeVector3", "upUnit", up), along);
        var zSide = Binary("CrossVector3", "zSide", Unit(2), along);
        var xSide = Binary("CrossVector3", "xSide", Unit(0), along);
        var fallback = Lerp("fallbackSide", xSide, zSide,
            AtLeast("zSideValid", Unary("LengthVector3", "zSideLength", zSide), ParallelTolerance));
        var side = Unary("NormalizeVector3", "side", Lerp("chosenSide", fallback, upSide,
            AtLeast("upSideValid", Unary("LengthVector3", "upSideLength", upSide), ParallelTolerance)));
        var toward = Binary("CrossVector3", "towardUp", along, side);

        Source Scaled(string role, Source vector, Source scalar) =>
            Binary("MultiplyVector3", role, vector, Unary("ScalarToVector3", role + "Scalar", scalar));
        var lengthColumn = Scaled("lengthColumn", along, length);
        var sideColumn = Scaled("sideColumn", side, width);
        var upColumn = Scaled("upColumn", toward, width);
        var negativeSide = Binary("MultiplyVector3", "negativeSide", sideColumn, b.Vector3("minusOne", [-1, -1, -1]));
        var columns = axis switch
        {
            0 => new[] { lengthColumn, upColumn, negativeSide },
            1 => [negativeSide, lengthColumn, upColumn],
            _ => [sideColumn, upColumn, lengthColumn]
        };
        var translation = pivot == 0
            ? Lerp("midpoint", start, end, b.Float("half", .5))
            : start;

        var lanes = columns.Append(translation)
            .Select((column, index) => b.Op("BreakVector3", "lanes" + index, ("a", column)).Node).ToArray();
        var matrix = b.Node("MatrixCompose", "matrix", ("type", "enum:b0af61d2-29f6-4cc9-a71e-000000000204", 1));
        string[] components = ["x", "y", "z"];
        string[] rowLanes = ["r", "g", "b", "a"];
        for (var row = 0; row < 3; row++)
        {
            var compose = b.Node("ComposeVector4", "row" + row);
            for (var column = 0; column < 4; column++)
                b.Wire(new Source(lanes[column], components[row]), compose, rowLanes[column]);
            b.Wire(new Source(compose, CameraLoweringBuilder.OutputPort("ComposeVector4")), matrix, "row" + row);
        }
        return new(StringComparer.Ordinal)
        {
            ["value"] = new Source(matrix, CameraLoweringBuilder.OutputPort("MatrixCompose")),
            ["length"] = length,
            ["direction"] = direction
        };
    }
}
