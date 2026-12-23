using System.Text.Json;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.PointSets;

namespace LiberaFx.Services.CardPictures;

public enum ReferencedKind
{
    /// <summary>A Point Set whose points the editor can make: dots, or a line.</summary>
    Points,
    /// <summary>A Procedural Texture, Material or Model: its result.</summary>
    Procedural,
    /// <summary>An asset of the engine: its name and icon.</summary>
    Engine,
    /// <summary>Points that only the running effect or the game has.</summary>
    WhilePlaying,
    /// <summary>A Point Set without a source, or with a chain that is not finished.</summary>
    Unfinished,
    /// <summary>No Point Set has this name.</summary>
    NotFound
}

/// <summary>
/// #363: one thing that a card shows a small picture of. <paramref name="Source"/> is the node that makes it; the
/// <paramref name="Textures"/> are those wired to a Procedural Material, by slot.
/// </summary>
public sealed record ReferencedResource(ReferencedKind Kind, string Name, GraphNodeSnapshot? Source = null, IReadOnlyList<GraphNodeSnapshot?>? Textures = null)
{
    /// <summary>Points only: the cards that choose among the points of the source, see <see cref="WeightedPoints.ChainOf"/>.</summary>
    public GraphSnapshot? Chain { get; init; }

    /// <summary>The same source, not edited since: its picture can stay. Moving a card changes neither of these objects.</summary>
    internal bool IsDrawnFromSame(ReferencedResource other) => Kind == other.Kind && Same(Source, other.Source) &&
        (Textures ?? []).Count == (other.Textures ?? []).Count && (Textures ?? []).Zip(other.Textures ?? []).All(pair => Same(pair.First, pair.Second));

    private static bool Same(GraphNodeSnapshot? one, GraphNodeSnapshot? other) => one?.Id == other?.Id &&
        ReferenceEquals(one?.ChildGraph, other?.ChildGraph) && ReferenceEquals(one?.Parameters, other?.Parameters);
}

/// <summary>#363: what the cards of a graph refer to, by a wire or by the name of a Point Set.</summary>
public static class ReferencedResources
{
    /// <summary>
    /// The cards of <paramref name="level"/>, a graph of <paramref name="document"/>, with what each shows: a Procedural
    /// Texture, Material or Model its own result; other cards the results wired to them and the Point Sets they name.
    /// </summary>
    public static IReadOnlyDictionary<Guid, IReadOnlyList<ReferencedResource>> Of(GraphSnapshot document, GraphSnapshot level) => OfLevel(level, new PointSets(document).Find);

    /// <summary>The same with another way to find a Point Set by its name.</summary>
    internal static IReadOnlyDictionary<Guid, IReadOnlyList<ReferencedResource>> OfLevel(GraphSnapshot level, Func<string, ReferencedResource> pointSet)
    {
        level = WithoutReroutes(level);
        var nodes = new Dictionary<Guid, GraphNodeSnapshot>();
        foreach (var node in level.Nodes) nodes.TryAdd(node.Id, node);
        var incoming = level.Connections.ToLookup(edge => edge.TargetNodeId);
        var found = new Dictionary<Guid, IReadOnlyList<ReferencedResource>>();
        foreach (var node in nodes.Values)
        {
            var shown = new List<ReferencedResource>();
            if (IsProcedural(node)) shown.Add(Result(node, nodes, incoming));
            else
            {
                shown.AddRange(incoming[node.Id].Select(edge => nodes.GetValueOrDefault(edge.SourceNodeId)).OfType<GraphNodeSnapshot>().DistinctBy(source => source.Id)
                    .Where(source => IsProcedural(source) || IsEngine(source)).Select(source => IsProcedural(source) ? Result(source, nodes, incoming) : Engine(source)));
                shown.AddRange(PointSetNames(node).Select(pointSet));
            }
            if (shown.Count > 0) found[node.Id] = shown;
        }
        return found;
    }

    /// <summary>The Point Set <paramref name="name"/> of a document, for a card that keeps the name elsewhere than in its parameters.</summary>
    public static ReferencedResource PointSet(GraphSnapshot document, string name) => new PointSets(document).Find(name);

    /// <summary>The Point Sets that a node names, without fields that its other values switch off.</summary>
    internal static IReadOnlyList<string> PointSetNames(GraphNodeSnapshot node)
    {
        if (GraphNodeDefinition.Find(node.Kind) is not { } definition) return [];
        JsonElement Value(string id) => node.Parameters?.FirstOrDefault(value => value.Id == id)?.Value ?? definition.Parameters.First(value => value.Id == id).DefaultValue;
        return [.. definition.Parameters.Where(parameter => parameter.Id is "pointSet" or "fitTo" &&
                (parameter.EnabledWhen is not { } condition || condition.IsMet(Value(condition.Parameter))))
            .Select(parameter => Value(parameter.Id)).Where(value => value.ValueKind == JsonValueKind.String).Select(value => value.GetString()!.Trim())
            .Where(name => name.Length > 0).Distinct(StringComparer.Ordinal)];
    }

    // Wires end at the node that makes the value, as in the compiler. The nodes stay the objects they were: see IsDrawnFromSame.
    private static GraphSnapshot WithoutReroutes(GraphSnapshot graph)
    {
        try { return graph with { Connections = RerouteLowering.Lower(graph with { Nodes = [.. graph.Nodes.Select(node => node with { ChildGraph = null })] }).Connections }; }
        catch (InvalidDataException) { return graph; } // reroutes in a circle; the export says it
    }

    private static bool IsProcedural(GraphNodeSnapshot node) => ProceduralResourceSchema.Name(node.Kind) is "ProceduralTexture" or "ProceduralMaterial" or "ProceduralModel";

    private static bool IsEngine(GraphNodeSnapshot node) => GraphNodeDefinition.Find(node.Kind)?.TypeName is "EngineTexture" or "EngineMaterial" or "EngineModel";

    private static ReferencedResource Engine(GraphNodeSnapshot node) => new(ReferencedKind.Engine, node.Name, node);

    private static ReferencedResource Result(GraphNodeSnapshot node, IReadOnlyDictionary<Guid, GraphNodeSnapshot> nodes, ILookup<Guid, GraphConnectionSnapshot> incoming) =>
        new(ReferencedKind.Procedural, node.Name, node, ProceduralResourceSchema.Name(node.Kind) != "ProceduralMaterial" ? null :
            [.. Enumerable.Range(0, 4).Select(slot => incoming[node.Id].FirstOrDefault(edge => edge.TargetPortId == "texture" + slot) is { } edge &&
                nodes.GetValueOrDefault(edge.SourceNodeId) is { } texture && ProceduralResourceSchema.Name(texture.Kind) == "ProceduralTexture" ? texture : null)]);

    // The Attribute Graph is read once for all cards, and only when a card names a Point Set.
    private sealed class PointSets(GraphSnapshot document)
    {
        private readonly Dictionary<string, ReferencedResource> _found = new(StringComparer.Ordinal);
        private GraphSnapshot? _graph;

        public ReferencedResource Find(string name)
        {
            name = name.Trim();
            if (_found.TryGetValue(name, out var known)) return known;
            _graph ??= GraphLayers.Find(document, GraphLayer.Attribute)?.ChildGraph is { } graph ? ShapeCards.Expand(WithoutReroutes(graph)) : new([], []);
            return _found[name] = In(_graph, name, name) ?? new(OfAnEngineSpline(name) ? ReferencedKind.WhilePlaying : ReferencedKind.NotFound, name);
        }

        // The second and later splines of an Engine Spline have names of their own.
        private bool OfAnEngineSpline(string name)
        {
            try { return name.Contains('#') && PointSetTable.Names(document).Contains(name, StringComparer.Ordinal); }
            catch (InvalidDataException) { return false; }
        }

        // A card that reads a Point Set library carries a copy of its graph.
        private static ReferencedResource? OfLibrary(GraphNodeSnapshot card, string name)
        {
            try
            {
                return PointSetLibrary.EmbeddedGraph(card) is { } library && PointSetLibrary.ReadLink(card) is { } link
                    ? In(ShapeCards.Expand(WithoutReroutes(library)), link.Output, name) : null;
            }
            catch (Exception error) when (error is InvalidDataException or JsonException) { return null; } // the export says what is wrong
        }

        private static ReferencedResource? In(GraphSnapshot graph, string output, string name)
        {
            if (graph.Nodes.FirstOrDefault(node => node.Kind.Value == PointSetTable.OutputKind && PointSetTable.OutputName(node) == output) is not { } card) return null;
            GraphNodeSnapshot? source;
            try { source = PointSetTable.Source(graph, card.Id)?.Source; }
            catch (InvalidDataException) { source = null; } // the export says what is missing
            if (source is null) return new(ReferencedKind.Unfinished, name);
            if (PointSetLibrary.IsLibrary(source)) return OfLibrary(source, name) ?? new(ReferencedKind.Unfinished, name);
            return new(ShapeCards.IsModel(source) || source.Kind.Value == PointSetTable.ProceduralSplineKind ||
                    BakedPointSources.Find(source.Kind.Value) is not null ? ReferencedKind.Points
                : source.Kind.Value == PointSetTable.EngineMeshKind ? ReferencedKind.Engine : ReferencedKind.WhilePlaying, name, source) { Chain = WeightedPoints.ChainOf(graph, card) };
        }
    }
}
