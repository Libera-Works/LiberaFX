using System.Text.Json;
using LiberaFx.Models.Graph;
using Source = LiberaFx.Converter.Cpu.CameraLoweringBuilder.Source;

namespace LiberaFx.Converter.Cpu;

/// <summary>
/// #347 Color Ramp of the value graphs (the module Color over Life has one): Start at 0, End at 1 and up to 14 colours between them. It becomes one
/// Lerp for each key before anything compiles, so the CPU, both Render Graphs, the GPU and every engine need nothing new, and Start and End can be
/// wires. Without a colour between them it is the one Lerp from Start to End. Two keys at one place make a hard edge.
/// </summary>
public static class ColorRampLowering
{
    public const string Kind = "ColorRamp", Position = "position", Start = "start", End = "end", Keys = "keys", Between = "between";
    public const string Linear = "linear", Smooth = "smooth", Step = "step";
    public const int MaximumKeys = 14;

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

    /// <summary>The colours between Start and End, in the order of their places.</summary>
    public static PictureColorKey[] Read(GraphNodeSnapshot node)
    {
        var keys = node.Parameters?.FirstOrDefault(parameter => parameter.Id == Keys)?.Value is { ValueKind: JsonValueKind.Array } value ? ColorKeysParameter.Parse(value) : [];
        if (keys.Length > MaximumKeys) throw new InvalidDataException($"'{node.Name}' has {keys.Length} colours between Start and End. {MaximumKeys} is the limit.");
        if (keys.Any(key => key.Position is < 0 or > 1)) throw new InvalidDataException($"'{node.Name}': the place of a colour must be from 0 to 1.");
        return [.. keys.OrderBy(key => key.Position)];
    }

    private static void Lower(GraphNodeSnapshot node, List<GraphNodeSnapshot> nodes, List<GraphConnectionSnapshot> edges)
    {
        var between = TopologyLayer.Text(node, Between) is { Length: > 0 } text ? text : Linear;
        if (between is not (Linear or Smooth or Step)) throw new InvalidDataException($"'{node.Name}': '{between}' is no way to go from key to key.");
        var ids = new CameraLoweringBuilder("ColorRamp", node, nodes, edges);
        Source? Wire(string port) => edges.FirstOrDefault(edge => edge.TargetNodeId == node.Id && edge.TargetPortId == port) is { } edge ? new(edge.SourceNodeId, edge.SourcePortId) : null;
        Source Op(string kind, string role, Source a, params (string Id, string Type, object Value)[] numbers)
        {
            var id = ids.Node(kind, role, numbers);
            ids.Wire(a, id, "a");
            return new(id, CameraLoweringBuilder.OutputPort(kind));
        }
        // A colour is a wire or four numbers.
        object Color(string port) => Wire(port) is { } wire ? Op("ColorToVector4", port, wire) : CameraLoweringBuilder.Vector(node, port, new double[4]);

        var place = Op("Saturate", "place", Wire(Position) ?? ids.Float("number", CameraLoweringBuilder.Number(node, Position)));
        var keys = Read(node);
        var (now, from) = (Color(Start), 0d);
        for (var index = 0; index <= keys.Length; index++)
        {
            object next = index < keys.Length ? new double[] { keys[index].Red, keys[index].Green, keys[index].Blue, keys[index].Alpha } : Color(End);
            var to = index < keys.Length ? keys[index].Position : 1d;
            Source part;
            if (between == Step || to <= from) part = Op("Step", $"part{index}", place, ("b", "float", to));
            else if (between == Smooth) part = Op("Smoothstep", $"part{index}", place, ("b", "float", from), ("c", "float", to));
            else if (from == 0 && to == 1) part = place;
            else
            {
                var behind = from == 0 ? place : Op("Subtract", $"behind{index}", place, ("b", "float", from));
                part = Op("Saturate", $"part{index}", Op("Divide", $"share{index}", behind, ("b", "float", to - from)));
            }
            var lerp = ids.Node("LerpVector4", $"to{index}", [.. new[] { ("a", now), ("b", next) }.Where(item => item.Item2 is double[]).Select(item => (item.Item1, "vector4", item.Item2))]);
            if (now is Source before) ids.Wire(before, lerp, "a");
            if (next is Source wired) ids.Wire(wired, lerp, "b");
            ids.Wire(part, lerp, "c");
            (now, from) = (new Source(lerp, CameraLoweringBuilder.OutputPort("LerpVector4")), to);
        }
        CameraLoweringBuilder.Redirect(node, new Dictionary<string, Source> { ["value"] = Op("Vector4ToColor", "color", (Source)now) }, edges);
    }
}
