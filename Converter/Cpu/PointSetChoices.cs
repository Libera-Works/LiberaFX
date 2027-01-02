using System.Text.Json;
using LiberaFx.Models.Graph;

namespace LiberaFx.Converter.Cpu;

/// <summary>
/// #359: Point Sets on wires in the stages of CPU particles (docs/design/point-sets-attributes.md). A Point Set card becomes
/// the set's index in the scope's table, so a Select between cards chooses between numbers (SelectLowering), and the runtime
/// nodes of Sample, Info and the curve cards take the number as their "set" input. Every set a wire can bring is recorded as read.
/// </summary>
internal sealed class PointSetChoices
{
    public const string CardKind = "PointSet", Port = "pointSet";
    /// <summary>Whether the value of a node with this id is the name of a Point Set.</summary>
    public static bool IsName(string id) => id is Port or "fitTo" || ProceduralGeometryGraph.MoreLines.Contains(id);
    private readonly PointSetTable _table;
    private readonly HashSet<string> _used;
    private readonly Dictionary<Guid, GraphNodeSnapshot> _nodes;
    private readonly ILookup<Guid, GraphConnectionSnapshot> _incoming;

    /// <summary>The stage without reroutes when it has cards, so that a wire leads from a Select or a card to its reader.</summary>
    public GraphSnapshot Graph { get; }

    public PointSetChoices(GraphSnapshot graph, PointSetTable table, HashSet<string> used)
    {
        (_table, _used) = (table, used);
        Graph = graph.Nodes.Any(node => node.Kind.Value == CardKind) ? RerouteLowering.Lower(graph) : graph;
        _nodes = Graph.Nodes.ToDictionary(node => node.Id);
        _incoming = Graph.Connections.ToLookup(edge => edge.TargetNodeId);
    }

    /// <summary>Takes the wire of a reader's Point Set input out of the graph, or null: the reader uses the name on its card.</summary>
    public GraphConnectionSnapshot? Take(GraphNodeSnapshot reader, List<GraphConnectionSnapshot> edges, bool curve)
    {
        if (edges.SingleOrDefault(edge => edge.TargetNodeId == reader.Id && edge.TargetPortId == Port) is not { } wire) return null;
        edges.Remove(wire);
        Visit(wire.SourceNodeId, reader, curve, []);
        return wire;
    }

    private void Visit(Guid id, GraphNodeSnapshot reader, bool curve, HashSet<Guid> visited)
    {
        if (!visited.Add(id)) return;
        if (!_nodes.TryGetValue(id, out var source)) throw new InvalidDataException($"'{reader.Name}' takes its Point Set from a node that gives none.");
        if (source.Kind.Value == CardKind)
        {
            var name = Name(source);
            var set = _table.Sets[Index(source)];
            if (curve && set.Curve is null && set.CurveSlot is null)
                throw new InvalidDataException($"'{reader.Name}' reads a curve, but it can get Point Set '{name}', which is not one. Use a Procedural Spline or an Engine Spline.");
            _used.Add(name);
            return;
        }
        if (!SelectSchema.IsNode(source.Kind)) throw new InvalidDataException($"'{reader.Name}' takes its Point Set from '{source.Name}', which gives none. Wire a Point Set card, or a Select between them.");
        var definition = DynamicPinSchema.Effective(GraphNodeDefinition.Find(source.Kind)!, source.Parameters);
        foreach (var port in definition.InputPorts!.Where(port => SelectSchema.IsValuePort(port.Id)))
        {
            var wire = _incoming[id].FirstOrDefault(edge => edge.TargetPortId == port.Id)
                ?? throw new InvalidDataException($"'{source.Name}' chooses between Point Sets, but its input {port.Name} has no wire. Wire a Point Set card to it, or remove the input.");
            Visit(wire.SourceNodeId, reader, curve, visited);
        }
    }

    /// <summary>The graph with every card as the number of its set; one that names none and that nothing reads is only a 0.</summary>
    public GraphSnapshot WithNumbers(GraphSnapshot graph) => !graph.Nodes.Any(node => node.Kind.Value == CardKind) ? graph : graph with
    {
        Nodes = graph.Nodes.Select(node => node.Kind.Value != CardKind ? node : node with
        {
            Kind = new GraphNodeKind("Float"), PortType = "Float",
            Parameters = [new NodeParameterSnapshot("value", "float", JsonSerializer.SerializeToElement((double)Math.Max(0, _table.IndexOf(Name(node)))))]
        }).ToArray(),
        Connections = graph.Connections.Select(edge => _nodes.TryGetValue(edge.SourceNodeId, out var source) && source.Kind.Value == CardKind
            ? edge with { SourcePortId = null } : edge).ToArray()
    };

    private static string Name(GraphNodeSnapshot card) =>
        card.Parameters?.FirstOrDefault(item => item.Id == Port)?.Value is { ValueKind: JsonValueKind.String } value ? value.GetString()?.Trim() ?? "" : "";

    private int Index(GraphNodeSnapshot card)
    {
        var name = Name(card);
        if (name.Length == 0) throw new InvalidDataException($"'{card.Name}' needs a Point Set: choose one from the Attribute Graph.");
        var index = _table.IndexOf(name);
        return index >= 0 ? index : throw new InvalidDataException($"Point Set '{name}' is not in the Attribute Graph. Add a Point Set Output named '{name}'.");
    }
}
