using LiberaFx.Models.Graph;
using Source = LiberaFx.Converter.Cpu.CameraLoweringBuilder.Source;

namespace LiberaFx.Converter.Cpu;

/// <summary>
/// #347 Even Directions: direction Number of Count, spread evenly over a sphere, its upper half (+Y) or a level circle. It becomes plain maths nodes
/// before anything compiles, so the CPU, the GPU and every engine need nothing new.
/// Sphere and half: each number is one step lower and turned by the golden angle; the turn goes through Fraction, so the angle stays below one
/// turn for any Number. The height goes through it too: a Number above Count begins at the top again. Count below 1 counts as 1. So every
/// input gives a direction of length 1.
/// </summary>
public static class EvenDirectionsLowering
{
    public const string Kind = "EvenDirections", Number = "number", Count = "count", Shape = "shape";
    public const string Sphere = "sphere", Half = "half", Circle = "circle";
    /// <summary>The golden angle as a part of a turn: (3 - Square Root(5)) / 2.</summary>
    private const double GoldenTurn = 0.38196601125010515;

    public static bool IsNode(GraphNodeKind kind) => kind.Value == Kind;

    public static GraphSnapshot Lower(GraphSnapshot graph)
    {
        if (!Contains(graph)) return graph;
        var nodes = graph.Nodes.Where(node => !IsNode(node.Kind)).Select(node => node.ChildGraph is { } child ? node with { ChildGraph = Lower(child) } : node).ToList();
        var edges = graph.Connections.ToList();
        foreach (var node in graph.Nodes.Where(node => IsNode(node.Kind))) Lower(node, nodes, edges);
        return graph with { Nodes = nodes, Connections = edges };
    }

    private static bool Contains(GraphSnapshot graph) => graph.Nodes.Any(node => IsNode(node.Kind) || node.ChildGraph is { } child && Contains(child));

    private static void Lower(GraphNodeSnapshot node, List<GraphNodeSnapshot> nodes, List<GraphConnectionSnapshot> edges)
    {
        var shape = TopologyLayer.Text(node, Shape) is { Length: > 0 } text ? text : Sphere;
        if (shape is not (Sphere or Half or Circle)) throw new InvalidDataException($"'{node.Name}': the Shape '{shape}' is not known.");
        var ids = new CameraLoweringBuilder("EvenDirections", node, nodes, edges);
        Source? Wire(string port) => edges.FirstOrDefault(edge => edge.TargetNodeId == node.Id && edge.TargetPortId == port) is { } edge ? new(edge.SourceNodeId, edge.SourcePortId) : null;
        // A node with a wire or a number on each of its two pins.
        Source Op(string kind, string role, object a, object? b = null)
        {
            var numbers = new List<(string, string, object)>();
            if (a is double first) numbers.Add(("a", "float", first));
            if (b is double second) numbers.Add(("b", "float", second));
            var id = ids.Node(kind, role, [.. numbers]);
            if (a is Source from) ids.Wire(from, id, "a");
            if (b is Source other) ids.Wire(other, id, "b");
            return new(id, CameraLoweringBuilder.OutputPort(kind));
        }

        object number = Wire(Number) is { } numbered ? numbered : CameraLoweringBuilder.Number(node, Number);
        object count = Wire(Count) is { } counted ? Op("Max", "count", counted, 1d) : Math.Max(CameraLoweringBuilder.Number(node, Count), 1);
        object height = 0d, radius = 1d;
        if (shape != Circle)
        {
            var place = Op("Fraction", "place", Op("Divide", "part", Op("Add", "middle", number, .5), count));
            height = shape == Half ? Op("Subtract", "height", 1d, place) : Op("Subtract", "height", 1d, Op("Multiply", "twice", place, 2d));
            radius = Op("Sqrt", "radius", Op("Subtract", "rest", 1d, Op("Multiply", "square", height, height)));
        }
        var turn = shape == Circle ? Op("Divide", "turn", number, count) : Op("Multiply", "turn", number, GoldenTurn);
        var angle = Op("Multiply", "angle", Op("Fraction", "within", turn), Math.Tau);
        var direction = ids.Node("ComposeVector3", "direction", height is double level ? [("y", "float", level)] : []);
        foreach (var (kind, port) in new[] { ("Cos", "x"), ("Sin", "z") })
        {
            var wave = Op(kind, kind, angle);
            ids.Wire(radius is Source ? Op("Multiply", kind + "Side", wave, radius) : wave, direction, port);
        }
        if (height is Source up) ids.Wire(up, direction, "y");
        CameraLoweringBuilder.Redirect(node, new Dictionary<string, Source> { ["value"] = new(direction, "value") }, edges);
    }
}
