using System.Text.Json;

namespace LiberaFx.Models.Graph;

/// <summary>
/// #180: an Effect node plays another effect (.lfxproj) inside this one. It is a Spawnable Group whose hidden
/// "effectAsset" parameter links the source file, and whose child graph is a converted copy of that effect
/// (EffectNodeAssets.ToTemplate): Game I/O became Spawn Inputs/Outputs, the effect's Owner Matrix became the node's
/// Matrix input, and the instance ends when idle like the effect's root. Everything after that is a Spawnable Group,
/// so compilation, packages and the runtimes need nothing new besides the end-when-idle flag (docs/design/effect-node.md).
/// </summary>
public static class EffectNodeSchema
{
    public const string ParameterId = "effectAsset";
    /// <summary>The hidden Spawn Input (Matrix) parameter that marks the Effect node's Matrix input.</summary>
    public const string OwnerParameterId = "effectOwner";
    public const string MatrixInputName = "Matrix";
    private static readonly JsonSerializerOptions Options = new(JsonSerializerDefaults.Web);

    /// <param name="Path">The source effect, relative to the parent project's folder ('/' separators), or absolute when the
    /// parent has never been saved.</param>
    /// <param name="AssetId">The source's asset identity (#141), so a moved file can be recognised; Empty when it had none.</param>
    /// <param name="Revision">The content hash of the source file the embedded copy was made from.</param>
    /// <param name="Locked">Locked keeps the embedded copy; unlocked follows the file when it changes.</param>
    public sealed record Link(string Path, Guid AssetId, string Revision, bool Locked);

    public static Link? Read(GraphNodeSnapshot node) =>
        node.Kind == GraphNodeKind.SpawnableGroup ? Parse(Value(node.Parameters)) : null;

    public static bool IsEffect(GraphNodeSnapshot node) => Read(node) is not null;

    public static Link? Parse(string? json)
    {
        if (string.IsNullOrEmpty(json)) return null;
        var link = JsonSerializer.Deserialize<Link>(json, Options)
            ?? throw new InvalidDataException("Invalid Effect node link.");
        if (string.IsNullOrWhiteSpace(link.Path) || string.IsNullOrEmpty(link.Revision))
            throw new InvalidDataException("An Effect node link needs a path and a revision.");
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

    /// <summary>A boundary's identity across copies of the same effect: what it is and its Game I/O name.</summary>
    public static string BoundaryKey(GraphNodeSnapshot node) =>
        IsOwnerInput(node) ? "owner" : (SpawnableGroupSchema.IsInput(node.Kind) || SpawnableGroupSchema.IsSignalInput(node.Kind) ? "in:" : "out:") + node.Name;

    private static string? Value(IReadOnlyList<NodeParameterSnapshot>? parameters) =>
        parameters?.FirstOrDefault(item => item.Id == ParameterId)?.Value is { ValueKind: JsonValueKind.String } value
            ? value.GetString() : null;
}
