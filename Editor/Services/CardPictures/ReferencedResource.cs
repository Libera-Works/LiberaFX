using System.Text.Json;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;
using LiberaFx.Models.Resources;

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

/// <summary>#481: the engine's asset that a card names: the path in the graph, and what each engine project has for it (#97).</summary>
public sealed record EngineAssetUse(string Path, IReadOnlyList<(EngineProjectIdentity Project, string Name)> Assigned);

/// <summary>
/// #363: one thing that a card shows a small picture of. <paramref name="Source"/> is the node that makes it; the
/// <paramref name="Textures"/> are those wired to a Procedural Material, by slot.
/// </summary>
public sealed record ReferencedResource(ReferencedKind Kind, string Name, GraphNodeSnapshot? Source = null, IReadOnlyList<GraphNodeSnapshot?>? Textures = null)
{
    /// <summary>Points only: the cards that choose among the points of the source, see <c>WeightedPoints.ChainOf</c>.</summary>
    public GraphSnapshot? Chain { get; init; }

    /// <summary>#467: the effect whose Point Sets the lines of the picture, or of its textures, come from. Null when they are drawn.</summary>
    internal GraphSnapshot? LinesOf { get; init; }

    /// <summary>#481: the asset of the engine, to ask that engine for its picture. Only the editor fills it in.</summary>
    internal EngineAssetUse? Asset { get; init; }

    /// <summary>The same source, not edited since: its picture can stay. Moving a card changes neither of these objects.</summary>
    internal bool IsDrawnFromSame(ReferencedResource other) => Kind == other.Kind && ReferenceEquals(LinesOf, other.LinesOf) && Same(Source, other.Source) &&
        (Textures ?? []).Count == (other.Textures ?? []).Count && (Textures ?? []).Zip(other.Textures ?? []).All(pair => Same(pair.First, pair.Second));

    private static bool Same(GraphNodeSnapshot? one, GraphNodeSnapshot? other) => one?.Id == other?.Id &&
        ReferenceEquals(one?.ChildGraph, other?.ChildGraph) && ReferenceEquals(one?.Parameters, other?.Parameters);
}

/// <summary>
/// #363: what the cards of a graph refer to, by a wire or by the name of a Point Set. The layout of the converter needs it too;
/// finding a Point Set in a document (ReferencedPointSets.cs) is only in the editor.
/// </summary>
public static class ReferencedResources
{
    /// <summary>The cards of a graph with what each shows; <paramref name="pointSet"/> finds a Point Set by its name.</summary>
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
            else if (IsEngine(node) && EngineAsset(node) is not null) shown.Add(Engine(node));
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

    /// <summary>The Point Sets that a node names, without fields that its other values switch off.</summary>
    internal static IReadOnlyList<string> PointSetNames(GraphNodeSnapshot node)
    {
        if (GraphNodeDefinition.Find(node.Kind) is not { } definition) return [];
        JsonElement Value(string id) => node.Parameters?.FirstOrDefault(value => value.Id == id)?.Value ?? definition.Parameters.First(value => value.Id == id).DefaultValue;
        return [.. definition.Parameters.Where(parameter => parameter.Names == NamedThings.PointSet &&
                (parameter.EnabledWhen is not { } condition || condition.IsMet(Value(condition.Parameter))))
            .Select(parameter => Value(parameter.Id)).Where(value => value.ValueKind == JsonValueKind.String).Select(value => value.GetString()!.Trim())
            .Where(name => name.Length > 0).Distinct(StringComparer.Ordinal)];
    }

    // Wires end at the node that makes the value, as in the compiler. The nodes stay the objects they were: see IsDrawnFromSame.
    internal static GraphSnapshot WithoutReroutes(GraphSnapshot graph)
    {
        try { return graph with { Connections = RerouteLowering.Lower(graph with { Nodes = [.. graph.Nodes.Select(node => node with { ChildGraph = null })] }).Connections }; }
        catch (InvalidDataException) { return graph; } // reroutes in a circle; the export says it
    }

    private static bool IsProcedural(GraphNodeSnapshot node) => MakesResult(node.Kind);

    /// <summary>A Procedural Texture, Material or Model.</summary>
    internal static bool MakesResult(GraphNodeKind kind) => ProceduralResourceSchema.Name(kind) is "ProceduralTexture" or "ProceduralMaterial" or "ProceduralModel";

    private static bool IsEngine(GraphNodeSnapshot node) => EngineCards.Is(node.Kind);

    /// <summary>
    /// #481: the asset that an Engine Texture, Material, Model or Mesh names: where the card keeps it, as in a resource binding, and its
    /// path. Null when none is chosen.
    /// </summary>
    internal static (string Location, string Path)? EngineAsset(GraphNodeSnapshot node)
    {
        if (GraphNodeDefinition.Find(node.Kind) is { TypeName: "EngineMaterial" } material)
        {
            try
            {
                return RenderNodeSchema.ReadMaterials(material, node.Parameters).FirstOrDefault(slot => slot.Path.Length > 0) is { } slot ? ($"material:{slot.Slot}", slot.Path) : null;
            }
            catch (InvalidDataException) { return null; } // the export says it
        }
        var location = PointSetTable.IsEngineMeshKind(node.Kind.Value) ? PointSetMeshResolution.Location : IsEngine(node) ? "assetPath" : null;
        return location is not null && node.Parameters?.FirstOrDefault(value => value.Id == location)?.Value is { ValueKind: JsonValueKind.String } path &&
            path.GetString() is { Length: > 0 } text ? (location, text) : null;
    }

    /// <summary>
    /// #481: the asset that an Engine Texture, Material, Model or Mesh names: where the card keeps it, as in a resource binding, and its
    /// path. Null when none is chosen.
    /// </summary>
    internal static (string Location, string Path)? EngineAsset(GraphNodeSnapshot node)
    {
        if (GraphNodeDefinition.Find(node.Kind) is { TypeName: "EngineMaterial" } material)
        {
            try
            {
                return RenderNodeSchema.ReadMaterials(material, node.Parameters).FirstOrDefault(slot => slot.Path.Length > 0) is { } slot ? ($"material:{slot.Slot}", slot.Path) : null;
            }
            catch (InvalidDataException) { return null; } // the export says it
        }
        var location = PointSetTable.IsEngineMeshKind(node.Kind.Value) ? PointSetMeshResolution.Location : IsEngine(node) ? "assetPath" : null;
        return location is not null && node.Parameters?.FirstOrDefault(value => value.Id == location)?.Value is { ValueKind: JsonValueKind.String } path &&
            path.GetString() is { Length: > 0 } text ? (location, text) : null;
    }

    private static ReferencedResource Engine(GraphNodeSnapshot node) => new(ReferencedKind.Engine, node.Name, node);

    private static ReferencedResource Result(GraphNodeSnapshot node, IReadOnlyDictionary<Guid, GraphNodeSnapshot> nodes, ILookup<Guid, GraphConnectionSnapshot> incoming) =>
        new(ReferencedKind.Procedural, node.Name, node, ProceduralResourceSchema.Name(node.Kind) != "ProceduralMaterial" ? null :
            [.. Enumerable.Range(0, ProceduralResourceSchema.TextureSlots).Select(slot => incoming[node.Id].FirstOrDefault(edge => edge.TargetPortId == "texture" + slot) is { } edge &&
                nodes.GetValueOrDefault(edge.SourceNodeId) is { } texture && ProceduralResourceSchema.Name(texture.Kind) == "ProceduralTexture" ? texture : null)]);
}
