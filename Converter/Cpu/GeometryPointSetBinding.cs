using System.Text.Json;
using LiberaFx.Models.Graph;

namespace LiberaFx.Converter.Cpu;

/// <summary>
/// #192 Copy to Points on a Point Set, Sweep along one, a Fill (#651) of one, and a model that starts from one: resolves the name to the index in the table of the scope (the hidden "set"
/// parameter) and refuses a set whose points move or change in number, because a model reads them once. Only a Sweep follows
/// the spline of the game, whose sections stay as many (the hidden "follows").
/// </summary>
internal static class GeometryPointSetBinding
{
    /// <summary>Whether a Procedural Model of this scope reads a Point Set.</summary>
    public static bool ReadsPointSets(GraphSnapshot scope) => scope.Nodes.Any(ReadsPointSets);

    public static bool ReadsPointSets(GraphNodeSnapshot model) => ProceduralGraph.IsModel(model.Kind) && model.ChildGraph is { } child &&
        ProceduralGeometryGraph.PointSetReaders(child).Any();

    public static GraphSnapshot Bind(GraphSnapshot graph, PointSetTable table) =>
        graph.Nodes.Any(Contains) ? graph with { Nodes = [.. graph.Nodes.Select(node => Bind(node, table))] } : graph;

    // A model in the Attribute graph is the source of a Point Set: PointSetTable binds it with BindSource.
    private static bool Contains(GraphNodeSnapshot node) => !GraphLayers.IsLayer(node.Kind) &&
        (ProceduralGraph.IsModel(node.Kind) ? ReadsPointSets(node) : node.ChildGraph is { } child && child.Nodes.Any(Contains));

    /// <summary>The model of a Point Set: the index of each set that it reads, in the order of the slots of its plan.</summary>
    public static int[] ReadBySource(GraphNodeSnapshot model, PointSetTable table) =>
        [.. ProceduralGeometryGraph.PointSetsOf(ProceduralGeometryGraph.Rows(ProceduralResourceSchema.ReadEffective(Bind(model, table)))).Select(read => read.Set.Index)];

    private static GraphNodeSnapshot Bind(GraphNodeSnapshot node, PointSetTable table)
    {
        if (!Contains(node)) return node;
        var child = node.ChildGraph!;
        if (!ProceduralGraph.IsModel(node.Kind)) return node with { ChildGraph = Bind(child, table) };
        var readers = ProceduralGeometryGraph.PointSetReaders(child).Select(reader => reader.Id).ToHashSet();
        return node with { ChildGraph = child with { Nodes = [.. child.Nodes.Select(reader => readers.Contains(reader.Id) ? Resolved(reader, table) : reader)] } };
    }

    private static GraphNodeSnapshot Resolved(GraphNodeSnapshot reader, PointSetTable table)
    {
        if (ProceduralGeometryGraph.FillOf(reader) is { Fill: not null, More: { Count: > 0 } more })
        {
            var index = more.Select(set => (double)IndexOf(reader, set.Name, table)).ToArray();
            reader = reader with
            {
                Parameters = [.. reader.Parameters!.Where(value => !ProceduralGeometryGraph.MoreLinesIndex.Contains(value.Id)),
                    .. index.Select((value, number) => new NodeParameterSnapshot(ProceduralGeometryGraph.MoreLinesIndex[number], "float", JsonSerializer.SerializeToElement(value)))]
            };
        }
        return Resolved(reader, IndexOf(reader, Name(reader), table), table);
    }

    private static string Name(GraphNodeSnapshot reader) =>
        reader.Parameters?.FirstOrDefault(value => value.Id == ProceduralGeometryGraph.PointSet)?.Value is { ValueKind: JsonValueKind.String } text ? (text.GetString() ?? "").Trim() : "";

    // The set that the reader names, if it can read it.
    private static int IndexOf(GraphNodeSnapshot reader, string name, PointSetTable table)
    {
        if (name.Length == 0) throw new InvalidDataException($"'{reader.Name}' needs a Point Set: choose one from the Attribute Graph.");
        var index = table.IndexOf(name);
        if (index < 0) throw new InvalidDataException($"'{reader.Name}' reads the Point Set '{name}', which this effect does not have.");
        if (IsSweep(reader) && table.Sets[index] is { Curve: null, CurveSlot: null })
            throw new InvalidDataException($"'{reader.Name}' cannot use the Point Set '{name}' as its {(reader.Kind.Value == ProceduralGeometryGraph.RevolveKind ? "profile" : "path")}: it is not a spline.");
        if (reader.Kind.Value == ProceduralGeometryGraph.MeshKind && WithoutTriangles(table.Sets[index]) is { } points)
            throw new InvalidDataException($"'{reader.Name}' cannot start from the Point Set '{name}': {points}.");
        if (reader.Kind.Value == ProceduralGeometryGraph.FillKind && WithoutStillLines(table.Sets[index]) is { } lines)
            throw new InvalidDataException($"'{reader.Name}' cannot fill the Point Set '{name}': {lines}.");
        if (Moves(table.Sets[index]) is { } reason)
            throw new InvalidDataException($"'{reader.Name}' cannot read the Point Set '{name}': {reason}.");
        return index;
    }

    private static bool IsSweep(GraphNodeSnapshot reader) => reader.Kind.Value is ProceduralGeometryGraph.SweepKind or ProceduralGeometryGraph.RevolveKind;

    private static GraphNodeSnapshot Resolved(GraphNodeSnapshot reader, int index, PointSetTable table)
    {
        var sweep = IsSweep(reader);
        return reader with
        {
            Parameters = [.. (reader.Parameters ?? []).Where(value => value.Id is not (ProceduralGeometryGraph.PointSetIndex or ProceduralGeometryGraph.Follows or ProceduralGeometryGraph.PathCurves or ProceduralGeometryGraph.PathCorners)),
                new NodeParameterSnapshot(ProceduralGeometryGraph.PointSetIndex, "float", JsonSerializer.SerializeToElement((double)index)),
                .. sweep && table.Sets[index].CurveSlot is not null
                    ? new[] { new NodeParameterSnapshot(ProceduralGeometryGraph.Follows, "bool", JsonSerializer.SerializeToElement(true)) } : [],
                .. sweep && table.Sets[index].Curve?.Strips?.Count(strip => strip.Knots != 0) is > 1 and var curves // #116: known here, so that the limit names the node
                    ? new[] { new NodeParameterSnapshot(ProceduralGeometryGraph.PathCurves, "int", JsonSerializer.SerializeToElement(curves)) } : [],
                .. sweep && table.Sets[index].Curve?.Corners is > 0 and var corners // #429, for the same reason
                    ? new[] { new NodeParameterSnapshot(ProceduralGeometryGraph.PathCorners, "int", JsonSerializer.SerializeToElement(corners)) } : []]
        };
    }

    // Null for a set that can have triangles; a skinned one gets its own reason below.
    private static string? WithoutTriangles(PointSetDefinition set) =>
        set.Skinned ? "a skeleton moves it. Draw the engine's model instead; an emitter can follow it"
        : set.Curve is not null || set.CurveSlot is not null ? "it is a spline and has no triangles. Use a Fill, a Sweep or a Revolve"
        : null;

    // Null for lines that stand still: a Procedural Spline, the curves of a Text. Lines that move could need another number of triangles.
    private static string? WithoutStillLines(PointSetDefinition set) =>
        set.CurveSlot is not null ? "it is a spline of the game, which can move. A Fill needs lines that stand still, as those of a Procedural Spline or a Text"
        : set.Curve is null ? "it has no lines. Choose a Procedural Spline or a Text that gives Curves"
        : null;

    // Null for points that stand still and keep their number: a model, an engine mesh, a spline, baked points.
    private static string? Moves(PointSetDefinition set) =>
        set.Constraint is not null ? "a Constraint moves its points"
        : set.Events != 0 ? "its points are events, and their number changes"
        : set.ParticleSystem is not null ? "its points are particles, and their number changes"
        : set.Topology is not null ? "its points are those of a topology, and their number changes"
        : set.Skinned ? "a skeleton moves its points"
        : set.Shared is not null ? "its points come from another effect, and their number changes"
        : set.PointSlot is not null ? "its points come from the game, and their number changes"
        : set.Changes ? "its Procedural Model changes while playing"
        : null;
}
