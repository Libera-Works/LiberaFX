using System.Text.Json;
using LiberaFx.Models.Graph;

namespace LiberaFx.Converter.Cpu;

/// <summary>
/// #461 The Matrix pin of a Constraint Shape (docs/design/constraint-domain.md §12). The nodes that feed it (Owner Matrix,
/// Transform, Compose, Multiply) are authored next to the shape, in a Constraint card of a particle or the Attribute Graph. This pass
/// moves them into the graph that holds the particle or the Attribute Graph, so that they are ordinary nodes of the effect to
/// every pass after it (Owner Matrix, the place of a placed effect), and gives each such shape four rows there. The runtime reads the rows by
/// their ids, which come from the shape's own (<see cref="Rows"/>). An effect without a wired pin is not changed.
/// </summary>
public static class ConstraintMatrixLowering
{
    public const string Port = "matrix";
    private const string Role = "shape", Mark = "matrixRows";

    private static bool IsShape(GraphNodeKind kind) =>
        CpuParticleSchema.Name(kind) == CpuParticleCompilation.ConstraintShapeKind || kind.Value == PointSetConstraintCompilation.ShapeKind;

    /// <summary>The nodes that may feed the pin; they do nothing else in these graphs.</summary>
    private static bool IsMatrixNode(GraphNodeKind kind) => kind.Value is OwnerMatrixLowering.KindName or "Transform" or "MatrixCompose" or "MatrixMultiply";

    /// <summary>The ids of the rows of a shape whose Matrix was wired; null for a shape that stands still.</summary>
    internal static Guid[]? Rows(GraphNodeSnapshot shape) =>
        shape.Parameters?.Any(parameter => parameter.Id == Mark) == true ? CpuEmitterMatrixLowering.RowIds(shape.Id, Role) : null;

    public static GraphSnapshot Lower(GraphSnapshot graph)
    {
        List<GraphNodeSnapshot>? nodes = null;
        var moved = new List<GraphNodeSnapshot>();
        var edges = new List<GraphConnectionSnapshot>();
        var shapes = new List<GraphNodeSnapshot>();
        for (var index = 0; index < graph.Nodes.Count; index++)
        {
            var node = graph.Nodes[index];
            if (node.ChildGraph is not { } child) continue;
            GraphSnapshot lowered;
            if (node.Kind == GraphLayers.AttributeKind) lowered = TakeOut(child, moved, edges, shapes);
            else if (CpuParticleSchema.IsContainer(node.Kind))
            {
                var particle = node;
                foreach (var card in ParticleConnect.Constraints(node))
                    if (card.ChildGraph is { } cards && TakeOut(cards, moved, edges, shapes) is var kept && !ReferenceEquals(kept, cards))
                        particle = ParticleConnect.WithGraph(particle, card.Id, kept);
                lowered = particle.ChildGraph!;
            }
            else lowered = Lower(child);
            if (ReferenceEquals(lowered, child)) continue;
            nodes ??= [.. graph.Nodes];
            nodes[index] = node with { ChildGraph = lowered };
        }
        if (nodes is null) return graph;
        var result = graph with { Nodes = [.. nodes, .. moved], Connections = [.. graph.Connections, .. edges] };
        foreach (var shape in shapes) result = CpuEmitterMatrixLowering.Bind(result, shape, Role).Graph;
        return result;
    }

    // The graph of the cards without its matrix nodes and their wires.
    private static GraphSnapshot TakeOut(GraphSnapshot cards, List<GraphNodeSnapshot> moved, List<GraphConnectionSnapshot> edges, List<GraphNodeSnapshot> shapes)
    {
        var fed = cards.Nodes.Where(node => IsShape(node.Kind) && cards.Connections.Any(edge => edge.TargetNodeId == node.Id && edge.TargetPortId == Port))
            .Select(node => node.Id).ToHashSet();
        var reached = new HashSet<Guid>();
        var open = new Stack<Guid>(cards.Connections.Where(edge => fed.Contains(edge.TargetNodeId) && edge.TargetPortId == Port).Select(edge => edge.SourceNodeId));
        while (open.TryPop(out var id))
            if (reached.Add(id))
                foreach (var edge in cards.Connections.Where(edge => edge.TargetNodeId == id)) open.Push(edge.SourceNodeId);
        // A matrix node that feeds no shape does nothing.
        bool Leaves(GraphNodeSnapshot node) => reached.Contains(node.Id) || IsMatrixNode(node.Kind);
        if (fed.Count == 0 && !cards.Nodes.Any(Leaves)) return cards;
        moved.AddRange(cards.Nodes.Where(node => reached.Contains(node.Id)));
        shapes.AddRange(cards.Nodes.Where(node => fed.Contains(node.Id)));
        edges.AddRange(cards.Connections.Where(edge => reached.Contains(edge.TargetNodeId)));
        edges.AddRange(cards.Connections.Where(edge => fed.Contains(edge.TargetNodeId) && edge.TargetPortId == Port)
            .Select(edge => edge with { TargetPortId = Role + "Matrix" }));
        var left = cards.Nodes.Where(node => !Leaves(node)).Select(node => !fed.Contains(node.Id) ? node : node with
        {
            Parameters = [.. node.Parameters ?? [], new NodeParameterSnapshot(Mark, "bool", JsonSerializer.SerializeToElement(true))]
        }).ToArray();
        var stay = left.Select(node => node.Id).ToHashSet();
        return cards with { Nodes = left, Connections = cards.Connections.Where(edge => stay.Contains(edge.SourceNodeId) && stay.Contains(edge.TargetNodeId)).ToArray() };
    }
}
