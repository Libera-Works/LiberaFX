using System.Text.Json;

namespace LiberaFx.Models.Graph;

/// <summary>
/// What the stack of a Procedural Model does to its graph (#192). Every edit keeps the branches, the nodes that do not
/// reach the result, and the places of the others. An edit that the graph cannot have is an error text.
/// </summary>
public static class GeometryGraphEdits
{
    /// <summary>The node of <paramref name="row"/> with the row's name and values.</summary>
    public static GraphSnapshot Set(GraphSnapshot graph, GeometryRow row)
    {
        var own = GraphNodeDefinition.Find(row.Kind)!.Parameters.Select(parameter => parameter.Id).ToHashSet();
        return With(graph, row.Id, node => node with
        {
            Name = row.Name,
            Parameters = [.. (node.Parameters ?? []).Where(value => !own.Contains(value.Id)), .. ProceduralGeometryGraph.Values(row)]
        });
    }

    /// <summary>A Shape, a Sweep, a Revolve, a Fill or a Point Set as another of them, with the values of a new node. Its place, name and wires stay.</summary>
    public static GraphSnapshot SetSource(GraphSnapshot graph, Guid id, GraphNodeKind kind)
    {
        var made = Create(kind);
        return With(graph, id, node => node with
        {
            Kind = kind, Parameters = made.Parameters,
            Name = node.Name == GraphNodeDefinition.Find(node.Kind)?.Name ? made.Name : node.Name
        });
    }

    /// <summary>A new node that reads <paramref name="after"/>, for everything that read it. A second input gets a new Shape with few points.</summary>
    public static GraphSnapshot Insert(GraphSnapshot graph, Guid after, GraphNodeKind kind, out Guid id)
    {
        var made = Create(kind);
        id = made.Id;
        var source = Node(graph, after);
        var (x, y) = FreePlace(graph, source.X + Width(source), source.Y);
        graph = graph with { Nodes = [.. graph.Nodes, made with { X = x, Y = y }] };
        graph = PutAfter(graph, after, id);
        foreach (var port in GraphNodeDefinition.Find(kind)!.InputPorts!.Skip(1).Take(1))
        {
            graph = AddShape(graph, id, port.Id, source);
        }
        // The result stays the last one to the right.
        var right = Node(graph, id).X + ProceduralGeometryGraph.ColumnWidth;
        return graph.Nodes.FirstOrDefault(node => ProceduralGeometryGraph.IsResult(node.Kind)) is { } result && result.X < right &&
            graph.Connections.Any(edge => edge.SourceNodeId == made.Id && edge.TargetNodeId == result.Id) ? With(graph, result.Id, node => node with { X = right }) : graph;
    }

    /// <summary>
    /// Where a Copy to Points has its points from: a Point Set by name, or (null) its Points input, which gets a new Shape
    /// when nothing is wired to it. What only that input read goes when it is not read any more.
    /// </summary>
    public static GraphSnapshot SetPoints(GraphSnapshot graph, Guid id, string? pointSet)
    {
        var before = Needed(graph);
        string[] own = [ProceduralGeometryGraph.PointsFrom, ProceduralGeometryGraph.PointSet, ProceduralGeometryGraph.PointSetIndex];
        NodeParameterSnapshot[] values = pointSet is null ? [] :
            [Value(ProceduralGeometryGraph.PointsFrom, ProceduralGeometryGraph.FromPointSet), Value(ProceduralGeometryGraph.PointSet, pointSet)];
        graph = With(graph, id, node => node with { Parameters = [.. (node.Parameters ?? []).Where(value => !own.Contains(value.Id)), .. values] });
        bool IsPoints(GraphConnectionSnapshot edge) => edge.TargetNodeId == id && edge.TargetPortId == ProceduralGeometryGraph.PointsPort;
        if (pointSet is null)
            return graph.Connections.Any(IsPoints) ? graph
                : AddShape(graph, id, ProceduralGeometryGraph.PointsPort, Node(graph, FirstSource(graph, id)?.SourceNodeId ?? id));
        graph = graph with { Connections = [.. graph.Connections.Where(edge => !IsPoints(edge))] };
        return Without(graph, [.. before.Except(Needed(graph))]);
    }

    /// <summary>Without the node: what read it reads its first input. What only this node read goes with it.</summary>
    public static GraphSnapshot Remove(GraphSnapshot graph, Guid id)
    {
        var node = Node(graph, id);
        var before = Needed(graph);
        if (FirstSource(graph, id) is null)
            foreach (var reader in graph.Connections.Where(edge => edge.SourceNodeId == id && before.Contains(edge.TargetNodeId))
                         .Select(edge => Node(graph, edge.TargetNodeId)).Distinct())
                if (reader.Kind.Value != ProceduralGeometryGraph.MergeKind || graph.Connections.All(edge => edge.TargetNodeId != reader.Id || edge.SourceNodeId == id))
                    throw new InvalidDataException($"'{reader.Name}' needs '{node.Name}'. Remove '{reader.Name}' first.");
        graph = TakeOut(graph, id);
        return Without(graph, [.. before.Except(Needed(graph)), id]);
    }

    /// <summary>
    /// The node, with what its other inputs read, directly after <paramref name="place"/>, or directly before it (after it
    /// too when that is a Shape). A Shape starts a branch and does not move.
    /// </summary>
    public static GraphSnapshot Move(GraphSnapshot graph, Guid id, Guid place, bool before)
    {
        if (id == place || FirstSource(graph, id) is null) return graph;
        var (moved, target) = (Node(graph, id), Node(graph, place));
        graph = TakeOut(graph, id);
        if (!Needed(graph).Contains(place))
            throw new InvalidDataException($"'{target.Name}' is only there for '{moved.Name}', so '{moved.Name}' cannot go there.");
        if (before && FirstSource(graph, place) is { } source)
            return graph with { Connections = [.. graph.Connections.Where(edge => edge != source), source with { TargetNodeId = id, TargetPortId = FirstPort(graph, id) },
                source with { SourceNodeId = id }] };
        return PutAfter(graph, place, id);
    }

    private static GraphSnapshot Without(GraphSnapshot graph, HashSet<Guid> gone) => graph with
    {
        Nodes = [.. graph.Nodes.Where(item => !gone.Contains(item.Id))],
        Connections = [.. graph.Connections.Where(edge => !gone.Contains(edge.SourceNodeId) && !gone.Contains(edge.TargetNodeId))]
    };

    // A new Shape with few points in the second input of a Merge or a Copy to Points, below the first one.
    private static GraphSnapshot AddShape(GraphSnapshot graph, Guid reader, string port, GraphNodeSnapshot above)
    {
        var copies = Node(graph, reader).Kind.Value == ProceduralGeometryGraph.CopyKind;
        var shape = Create(new(ProceduralGeometryGraph.ShapeKind));
        shape = shape with { Parameters = [Value("shape", copies ? "Cylinder" : "Sphere"), Value("segmentsU", copies ? 8 : 16), Value("segmentsV", copies ? 1 : 8), Value("capped", !copies)] };
        var (x, y) = FreePlace(graph, above.X, above.Y + ProceduralGeometryGraph.RowHeight);
        return graph with
        {
            Nodes = [.. graph.Nodes, shape with { X = x, Y = y }],
            Connections = [.. graph.Connections, new(shape.Id, reader, port, "value")]
        };
    }

    private static NodeParameterSnapshot Value(string id, object value) =>
        new(id, value is string ? "string" : value is bool ? "bool" : "int", JsonSerializer.SerializeToElement(value));

    private static GraphNodeSnapshot Create(GraphNodeKind kind)
    {
        var definition = GraphNodeDefinition.Find(kind) ?? throw new InvalidDataException($"The geometry node '{kind.Value}' is missing.");
        return new(Guid.NewGuid(), kind, definition.Name, 0, 0, definition.PortType, definition.PortCategory,
            Parameters: kind.Value == ProceduralGeometryGraph.ShapeKind ? ProceduralGeometryGraph.NewShapeValues() : []);
    }

    private static GraphNodeSnapshot Node(GraphSnapshot graph, Guid id) => graph.Nodes.First(node => node.Id == id);

    private static GraphSnapshot With(GraphSnapshot graph, Guid id, Func<GraphNodeSnapshot, GraphNodeSnapshot> edit) =>
        graph with { Nodes = [.. graph.Nodes.Select(node => node.Id == id ? edit(node) : node)] };

    // The result and the nodes that reach it.
    private static HashSet<Guid> Needed(GraphSnapshot graph) => [.. ProceduralGeometryGraph.Reached(graph)
        .Concat(graph.Nodes.Where(node => ProceduralGeometryGraph.IsResult(node.Kind))).Select(node => node.Id)];

    private static string FirstPort(GraphSnapshot graph, Guid id) => GraphNodeDefinition.Find(Node(graph, id).Kind)!.InputPorts![0].Id;

    // The wire of the input that the node changes: a Merge's first wired one.
    private static GraphConnectionSnapshot? FirstSource(GraphSnapshot graph, Guid id) =>
        ProceduralGeometryGraph.Ports(Node(graph, id)).Select(port =>
            graph.Connections.FirstOrDefault(edge => edge.TargetNodeId == id && edge.TargetPortId == port.Id)).FirstOrDefault(edge => edge is not null);

    // Out of its branch: what read the node reads its first input, and that input is free.
    private static GraphSnapshot TakeOut(GraphSnapshot graph, Guid id)
    {
        var source = FirstSource(graph, id);
        return graph with
        {
            Connections = [.. graph.Connections.Where(edge => edge != source && (edge.SourceNodeId != id || source is not null))
                .Select(edge => edge.SourceNodeId == id ? edge with { SourceNodeId = source!.SourceNodeId } : edge)]
        };
    }

    // The wires to nodes that do not reach the result stay where they are.
    private static GraphSnapshot PutAfter(GraphSnapshot graph, Guid after, Guid id)
    {
        var needed = Needed(graph);
        return graph with
        {
            Connections = [.. graph.Connections.Select(edge => edge.SourceNodeId == after && edge.TargetNodeId != id && needed.Contains(edge.TargetNodeId)
                ? edge with { SourceNodeId = id } : edge), new(after, id, FirstPort(graph, id), "value")]
        };
    }

    private static double Width(GraphNodeSnapshot node) =>
        node.Kind.Value == ProceduralGeometryGraph.ShapeKind ? ProceduralGeometryGraph.ShapeWidth : ProceduralGeometryGraph.ColumnWidth;

    private static (double X, double Y) FreePlace(GraphSnapshot graph, double x, double y)
    {
        while (graph.Nodes.Any(node => !ProceduralGeometryGraph.IsResult(node.Kind) && Math.Abs(node.X - x) < ProceduralGeometryGraph.ColumnWidth - 20 &&
                   Math.Abs(node.Y - y) < ProceduralGeometryGraph.RowHeight - 20)) y += ProceduralGeometryGraph.RowHeight;
        return (x, y);
    }
}
