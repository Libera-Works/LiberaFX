using System.Text.Json;
using LiberaFx.Converter.Cpu;

namespace LiberaFx.Models.Graph;

/// <summary>
/// #542: Graph Groups in the graph of a Procedural Texture or Material. Before the graph becomes rows, the nodes of each group stand in the place
/// of the group, so nothing after this knows groups. Nodes keep their ids: they are unique in a document, and a group's pins name them.
/// </summary>
public static class PictureGroups
{
    private const string Value = "value";

    public static bool Has(GraphSnapshot? graph) => graph?.Nodes.Any(node => node.Kind == GraphNodeKind.GraphGroup) == true;

    /// <summary>The effect with every picture in it flattened, or the same object when none has a group.</summary>
    public static GraphSnapshot Lower(GraphSnapshot graph)
    {
        if (!Holds(graph)) return graph;
        return graph with
        {
            Nodes = [.. graph.Nodes.Select(node => node.ChildGraph is not { } child ? node
                : IsPicture(node.Kind) ? Has(child) ? node with { ChildGraph = Flatten(child) } : node : node with { ChildGraph = Lower(child) })]
        };
    }
    private static bool IsPicture(GraphNodeKind kind) => ProceduralResourceSchema.Name(kind) is "ProceduralTexture" or "ProceduralMaterial";
    private static bool Holds(GraphSnapshot graph) => graph.Nodes.Any(node => node.ChildGraph is { } child && (IsPicture(node.Kind) ? Has(child) : Holds(child)));

    /// <summary>
    /// Whether a wire may join these types in this place although they differ: every value of a picture has four channels, so a group's pin of
    /// another width takes it too. One number, also of a choice, is in all four, and from four the first counts. A direction takes no number and no pair (#464).
    /// </summary>
    public static bool Takes(NodePlace place, string source, string target) =>
        place is NodePlace.ProceduralTexture or NodePlace.ProceduralMaterial && Takes(source, target);
    /// <summary>The same where only the nodes say that this is the graph of a picture: the text form reads a group by itself.</summary>
    public static bool Takes(IEnumerable<GraphNodeSnapshot> level, string source, string target) => Takes(source, target) && level.Any(node => ImageNodeCatalog.Has(node.Kind));
    private static bool Takes(string source, string target) => (IsPictureValue(source) || source == "Bool" || GraphEnumBranchSchema.IsEnumPort(source)) && IsPictureValue(target) && PictureTypes.Takes(source, target);
    private static bool IsPictureValue(string type) => type is "Float" or "Int32" or "FloatX2" or "FloatX3" or "FloatX4" or "Color";

    /// <summary>The graph without groups and reroutes, or the same object when it has none. Not strict: a value of a use that cannot be put in is left out.</summary>
    public static GraphSnapshot Flatten(GraphSnapshot graph, bool strict = true)
    {
        // A reroute only hands a value on; so does a second name for a line of a text (`b = a`).
        if (HasReroute(graph))
            try { graph = RerouteLowering.Lower(graph); }
            catch (InvalidDataException) when (!strict) { }
        if (!Has(graph)) return graph;
        try { graph = GroupExposedItems.Materialize(graph); }
        catch (InvalidDataException) when (!strict) { }
        var nodes = new List<GraphNodeSnapshot>();
        var wires = new List<GraphConnectionSnapshot>();
        var singles = new HashSet<GraphConnectionSnapshot>(ReferenceEqualityComparer.Instance);
        Collect(graph, top: true, nodes, wires, singles);

        var byId = new Dictionary<Guid, GraphNodeSnapshot>();
        foreach (var node in nodes) byId.TryAdd(node.Id, node);
        // The last wire counts: a group's own wires come before those around it, so the wire outside replaces the default inside (#360).
        var into = new Dictionary<Guid, GraphConnectionSnapshot>();
        foreach (var wire in wires.Where(wire => byId.TryGetValue(wire.TargetNodeId, out var target) && IsBoundary(target))) into[wire.TargetNodeId] = wire;

        // What a wire comes from, through the boundaries that only hand a value on.
        (Guid Node, string? Port) Source(Guid node, string? port)
        {
            for (var steps = 0; steps <= byId.Count; steps++)
            {
                if (!byId.TryGetValue(node, out var at) || !IsBoundary(at) || !into.TryGetValue(node, out var wire)) return (node, byId.GetValueOrDefault(node) is { } end && IsBoundary(end) ? Value : port);
                if (IsSingle(at) && !singles.Contains(wire)) return (node, Value);
                (node, port) = (wire.SourceNodeId, wire.SourcePortId);
            }
            return strict ? throw new InvalidDataException($"'{byId[node].Name}' reads its own value: the groups are wired in a circle.") : (Guid.Empty, null);
        }
        var result = new List<GraphNodeSnapshot>();
        foreach (var node in nodes)
            if (!IsBoundary(node)) result.Add(node);
            else if (!into.ContainsKey(node.Id)) result.Add(Constant(node));
            else if (IsSingle(node) && !singles.Contains(into[node.Id])) result.Add(Image(node, "ImageChannel"));
        var kept = new List<GraphConnectionSnapshot>();
        foreach (var wire in wires)
        {
            var boundary = byId.TryGetValue(wire.TargetNodeId, out var target) && IsBoundary(target);
            if (boundary && (!IsSingle(target!) || into[wire.TargetNodeId] != wire || singles.Contains(wire))) continue;
            var (source, port) = Source(wire.SourceNodeId, wire.SourcePortId);
            kept.Add(new(source, wire.TargetNodeId, boundary ? ChannelInput : wire.TargetPortId, port));
        }
        return graph with { Nodes = result, Connections = kept };
    }

    private static bool HasReroute(GraphSnapshot graph) => graph.Nodes.Any(node => node.Kind.Value is "Reroute" or "NamedRerouteDeclaration" or "NamedRerouteUsage" || node.Kind == GraphNodeKind.GraphGroup && node.ChildGraph is { } child && HasReroute(child));

    // The nodes of this level and of the groups in it. A wire at a group goes to the boundary node that its pin stands for.
    /// <param name="singles">Gets the wires to one number that come from one number: all four channels of it are the same, so no first one has to be taken out of it.</param>
    private static void Collect(GraphSnapshot graph, bool top, List<GraphNodeSnapshot> nodes, List<GraphConnectionSnapshot> wires, HashSet<GraphConnectionSnapshot> singles)
    {
        IReadOnlyDictionary<Guid, GraphNodeDefinition>? types = null;
        bool IsOne(GraphConnectionSnapshot wire)
        {
            try { return (types ??= GraphPolymorphism.Resolve(graph)).GetValueOrDefault(wire.SourceNodeId)?.GetOutputPortType(wire.SourcePortId) is "Float" or "Int32" or "Bool"; }
            // What is wrong with the graph is said where it is read.
            catch (Exception error) when (error is InvalidDataException or InvalidOperationException or KeyNotFoundException or ArgumentException) { types = new Dictionary<Guid, GraphNodeDefinition>(); return false; }
        }
        var byId = graph.Nodes.ToLookup(node => node.Id);
        var groups = new Dictionary<Guid, GraphSnapshot>();
        foreach (var node in graph.Nodes)
            if (node.Kind == GraphNodeKind.GraphGroup && node.ChildGraph is { } child)
            {
                if (groups.TryAdd(node.Id, child)) Collect(child, false, nodes, wires, singles);
            }
            else if (top || node.Kind != GraphNodeKind.Comment) nodes.Add(node);
        Guid? Boundary(Guid group, string? port, bool input) => groups[group].Nodes.FirstOrDefault(node => input
            ? GroupBoundarySchema.IsInput(node.Kind) && GroupBoundarySchema.InputPortId(node.Id) == port
            : GroupBoundarySchema.IsOutput(node.Kind) && GroupBoundarySchema.OutputPortId(node.Id) == port)?.Id;
        foreach (var wire in graph.Connections)
        {
            var (source, sourcePort, target, targetPort) = (wire.SourceNodeId, wire.SourcePortId, wire.TargetNodeId, wire.TargetPortId);
            // A pin that the group no longer has keeps its wire on the group, and the reader says what is wrong there.
            if (groups.ContainsKey(source) && Boundary(source, sourcePort, false) is { } output) (source, sourcePort) = (output, Value);
            if (groups.ContainsKey(target))
            {
                if (Boundary(target, targetPort, true) is not { } input) continue;
                (target, targetPort) = (input, Value);
            }
            wires.Add(new(source, target, targetPort, sourcePort));
            // The pin that it ends at: of a group in this graph, or of this graph.
            var pin = target == wire.TargetNodeId ? byId[target].FirstOrDefault() : groups[wire.TargetNodeId].Nodes.First(node => node.Id == target);
            if (pin is not null && IsBoundary(pin) && IsSingle(pin) && IsOne(wire)) singles.Add(wires[^1]);
        }
    }

    private static readonly string ChannelInput = GraphNodeDefinition.Find(new("ImageChannel"))!.InputPorts![0].Id;

    private static bool IsBoundary(GraphNodeSnapshot node) => node.PortCategory == GraphPortCategory.Parameter && !GraphMatrixTypes.IsMatrix(node.PortType) &&
        (GroupBoundarySchema.IsInput(node.Kind) || GroupBoundarySchema.IsOutput(node.Kind));

    // One number: every channel of a picture then has it. A wire gives its first channel.
    private static bool IsSingle(GraphNodeSnapshot node) => node.PortType is "Float" or "Int32" or "Bool" || GraphEnumBranchSchema.IsEnumPort(node.PortType);

    private static GraphNodeSnapshot Image(GraphNodeSnapshot node, string kind, IReadOnlyList<NodeParameterSnapshot>? values = null)
    {
        var definition = GraphNodeDefinition.Find(new(kind))!;
        return new(node.Id, definition.Kind, node.Name, node.X, node.Y, definition.PortType, definition.PortCategory, Parameters: values);
    }

    private static GraphNodeSnapshot Constant(GraphNodeSnapshot node)
    {
        var value = node.Parameters?.FirstOrDefault(item => item.Id == Value)?.Value ??
            GraphNodeDefinition.Find(node.Kind)?.Parameters.FirstOrDefault(item => item.Id == Value)?.DefaultValue;
        float[] four = value switch
        {
            { ValueKind: JsonValueKind.Number } number => [.. Enumerable.Repeat(number.GetSingle(), 4)],
            { ValueKind: JsonValueKind.True } => [1, 1, 1, 1],
            { ValueKind: JsonValueKind.Array } list => [.. list.EnumerateArray().Select(item => item.GetSingle()).Concat(new float[4]).Take(4)],
            _ => new float[4]
        };
        return Image(node, "ImageConstant", [.. four.Select((number, index) => new NodeParameterSnapshot(
            ProceduralGraph.ParameterId(ProceduralResourceSchema.PixelParameterName(1, index)!), "float", JsonSerializer.SerializeToElement(number)))]);
    }
}
