using System.Text.Json;

namespace LiberaFx.Models.Graph;

/// <summary>
/// #180/#184: an Effect node plays another effect (.lfxproj) inside this one. It is a Spawnable Group whose hidden
/// "effectAsset" parameter references the source file. The file is the only source of the content: the project saves
/// just the reference and the node's pins (its interface), and the editor and the converter expand the child graph from
/// the file (EffectNodeAssets.Expand / ToTemplate): Game I/O became Spawn Inputs/Outputs, the effect's Owner Matrix
/// became the node's Matrix input, and the instance ends when idle like the effect's root (docs/design/effect-node.md).
/// </summary>
public static class EffectNodeSchema
{
    public const string ParameterId = "effectAsset";
    /// <summary>The hidden Spawn Input (Matrix) parameter that marks the Effect node's Matrix input.</summary>
    public const string OwnerParameterId = "effectOwner";
    public const string MatrixInputName = "Matrix";
    private static readonly JsonSerializerOptions Options = new(JsonSerializerDefaults.Web)
    {
        DefaultIgnoreCondition = System.Text.Json.Serialization.JsonIgnoreCondition.WhenWritingNull
    };

    /// <param name="Path">The source effect, relative to the parent project's folder ('/' separators), or absolute when the
    /// parent has never been saved.</param>
    /// <param name="AssetId">The source's asset identity (#141), so a moved file can be recognised; Empty when it had none.</param>
    /// <param name="Revision">In memory only: the content hash of the file (and the files it plays) the expanded child
    /// graph was made from. Null while the node holds only its interface (saved, or its file was not found).</param>
    public sealed record Link(string Path, Guid AssetId, string? Revision = null)
    {
        /// <summary>The child graph was expanded from the file (it is more than the saved interface).</summary>
        public bool IsExpanded => !string.IsNullOrEmpty(Revision);
    }

    public static Link? Read(GraphNodeSnapshot node) =>
        node.Kind == GraphNodeKind.SpawnableGroup ? Parse(Value(node.Parameters)) : null;

    /// <summary>Read, but null for a malformed link, so that a document with one opens. A build refuses it: EffectNodeAssets.RequireExpanded reads with <see cref="Read"/>.</summary>
    public static Link? TryRead(GraphNodeSnapshot node) =>
        node.Kind == GraphNodeKind.SpawnableGroup ? TryParse(Value(node.Parameters)) : null;

    public static bool IsEffect(GraphNodeSnapshot node) => TryRead(node) is not null;

    public static Link? Parse(string? json)
    {
        if (string.IsNullOrEmpty(json)) return null;
        var link = JsonSerializer.Deserialize<Link>(json, Options)
            ?? throw new InvalidDataException("Invalid Effect node link.");
        if (string.IsNullOrWhiteSpace(link.Path))
            throw new InvalidDataException("An Effect node link needs a path.");
        return link;
    }

    /// <summary>Parse, but null for a malformed link (display code; compilation uses Parse and reports it).</summary>
    public static Link? TryParse(string? json)
    {
        try { return Parse(json); }
        catch (Exception exception) when (exception is InvalidDataException or JsonException) { return null; }
    }

    public static string Serialize(Link link) => JsonSerializer.Serialize(link, Options);

    public static IReadOnlyList<NodeParameterSnapshot> WithLink(IReadOnlyList<NodeParameterSnapshot>? parameters, Link? link)
    {
        var list = (parameters ?? []).Where(item => item.Id != ParameterId).ToList();
        if (link is not null)
            list.Add(new(ParameterId, "string", JsonSerializer.SerializeToElement(Serialize(link))));
        return list.AsReadOnly();
    }

    public static GraphNodeSnapshot WithLink(GraphNodeSnapshot node, Link? link) =>
        node with { Parameters = WithLink(node.Parameters, link) };

    /// <summary>The Effect node's Matrix input inside its copy (the effect's Owner Matrix reads it).</summary>
    public static GraphNodeSnapshot? MatrixInput(GraphSnapshot? template) =>
        template?.Nodes.FirstOrDefault(node => node.Kind.Value == "SpawnInputMatrix" && IsOwnerInput(node));

    public static bool IsOwnerInput(GraphNodeSnapshot node) =>
        node.Parameters?.FirstOrDefault(item => item.Id == OwnerParameterId)?.Value is { ValueKind: JsonValueKind.True };

    /// <summary>#377: runs a step that resolves names (Point Sets, topologies) on the effect and on every effect placed in
    /// it, at any depth: each alone, as if it were the one that plays, with the placed ones taken out. So a name belongs to
    /// one effect: two copies never meet, and neither sees the parent's. <paramref name="step"/> gets the graph and the
    /// Effect node it stands in (null: the effect itself).</summary>
    public static GraphSnapshot EachEffect(GraphSnapshot graph, Func<GraphSnapshot, Guid?, GraphSnapshot> step, Guid? container = null)
    {
        var copies = new Dictionary<Guid, GraphSnapshot>();
        var result = step(WithoutCopies(graph, copies), container);
        if (copies.Count == 0) return result;
        foreach (var (id, copy) in copies.ToArray()) copies[id] = EachEffect(copy, step, id);
        return PutBack(result, copies);
    }

    /// <summary>The graph with every placed effect emptied (<paramref name="copies"/>: what was in them).</summary>
    public static GraphSnapshot WithoutCopies(GraphSnapshot graph, Dictionary<Guid, GraphSnapshot>? copies = null) =>
        Replace(graph, node =>
        {
            if (!IsEffect(node)) return null;
            copies?.Add(node.Id, node.ChildGraph!);
            return Emptied;
        });

    private static readonly GraphSnapshot Emptied = new([], []);

    private static GraphSnapshot PutBack(GraphSnapshot graph, Dictionary<Guid, GraphSnapshot> copies) =>
        Replace(graph, node => copies.GetValueOrDefault(node.Id));

    private static GraphSnapshot Replace(GraphSnapshot graph, Func<GraphNodeSnapshot, GraphSnapshot?> child)
    {
        List<GraphNodeSnapshot>? nodes = null;
        for (var index = 0; index < graph.Nodes.Count; index++)
        {
            var node = graph.Nodes[index];
            if (node.ChildGraph is not { } inner) continue;
            var replaced = child(node) ?? Replace(inner, child);
            if (ReferenceEquals(replaced, inner)) continue;
            nodes ??= [.. graph.Nodes];
            nodes[index] = node with { ChildGraph = replaced };
        }
        return nodes is null ? graph : graph with { Nodes = nodes.ToArray() };
    }

    /// <summary>A boundary's identity across copies of the same effect: what it is and its Game I/O name.</summary>
    public static string BoundaryKey(GraphNodeSnapshot node) =>
        IsOwnerInput(node) ? "owner" : (SpawnableGroupSchema.IsInput(node.Kind) || SpawnableGroupSchema.IsSignalInput(node.Kind) ? "in:" : "out:") + node.Name;

    private static string? Value(IReadOnlyList<NodeParameterSnapshot>? parameters) =>
        parameters?.FirstOrDefault(item => item.Id == ParameterId)?.Value is { ValueKind: JsonValueKind.String } value
            ? value.GetString() : null;
}
