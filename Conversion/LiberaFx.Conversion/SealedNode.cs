using System.Text.Json;
using System.Text.Json.Nodes;
using System.Text.RegularExpressions;

namespace LiberaFx.Conversion;

/// <summary>
/// A node that a step could not convert: a card with the raw node inside. For the reader it is a node of an unknown kind (#117), which
/// keeps its parameters, gets its pins from the wires and stops the export. Each opening tries it again.
/// </summary>
public static partial class SealedNode
{
    public const string KindPrefix = "Unconverted:";
    public const string ParameterId = "sealed";

    public static bool Is(string? kind) => kind is not null && kind.StartsWith(KindPrefix, StringComparison.Ordinal);

    /// <summary>What the card says about itself: the version and the kind of the node inside, and why it could not be converted.</summary>
    public static (int Version, string Reason, string Kind)? About(JsonElement content) =>
        content.ValueKind == JsonValueKind.Object && content.TryGetProperty("version", out var version) && version.TryGetInt32(out var number) &&
        content.TryGetProperty("reason", out var reason) && reason.ValueKind == JsonValueKind.String
            ? (number, reason.GetString()!, content.TryGetProperty("node", out var node) && node.ValueKind == JsonValueKind.Object && node.TryGetProperty("Kind", out var kind) ? kind.ToString() : "?") : null;

    internal static bool Is(JsonObject node) => Is(RawGraph.Text(node, "Kind"));

    /// <summary>The card in place of <paramref name="node"/>, whose form belongs to <paramref name="version"/>.</summary>
    internal static JsonObject Seal(JsonObject node, int version, string step, string reason)
    {
        var card = new JsonObject();
        // The place of the card and, in an inner graph, the port type. Unknown nodes of one kind share their pins, so each card has a kind of its own.
        foreach (var name in new[] { "Id", "Name", "X", "Y", "PortType", "PortCategory" })
            if (node.TryGetPropertyValue(name, out var value)) card[name] = value?.DeepClone();
        card["Kind"] = KindPrefix + RawGraph.Id(node).ToString("D");
        card["Parameters"] = new JsonArray(new JsonObject
        {
            ["Id"] = ParameterId, ["Type"] = "Json",
            ["Value"] = new JsonObject { ["version"] = version, ["step"] = step, ["reason"] = reason, ["node"] = node.DeepClone() }
        });
        return card;
    }

    /// <summary>The raw node, with the name, the position and the id that the card has now. Null when the card is damaged.</summary>
    internal static (JsonObject Node, int Version, string? Step)? Unseal(JsonObject card)
    {
        var content = (card["Parameters"] as JsonArray)?.OfType<JsonObject>()
            .FirstOrDefault(item => RawGraph.Text(item, "Id") == ParameterId)?["Value"] as JsonObject;
        if (content?["node"] is not JsonObject raw || content["version"] is not JsonValue number || !number.TryGetValue<int>(out var version)) return null;
        var (oldId, id) = (RawGraph.Id(raw), RawGraph.Id(card));
        var node = raw.DeepClone().AsObject();
        // A copy of the card: the ids inside are made new, or the graph would have two nodes with one id.
        if (oldId != id)
        {
            var ids = RawGraph.AllNodes(raw).Select(RawGraph.Id).Where(inner => inner != oldId).ToDictionary(inner => inner, inner => GraphLevel.NewId("sealed", inner, id.ToString("D")));
            ids[oldId] = id;
            node = Renamed(node, ids)!.AsObject();
        }
        foreach (var name in new[] { "Id", "Name", "X", "Y" })
            if (card.TryGetPropertyValue(name, out var value)) node[name] = value?.DeepClone();
        return (node, version, RawGraph.Text(content, "step"));
    }

    // Also in a text that holds JSON, and in the names of properties.
    private static JsonNode? Renamed(JsonNode? value, Dictionary<Guid, Guid> ids)
    {
        string Text(string text) => text.Length < 36 ? text
            : Ids().Replace(text, match => ids.TryGetValue(Guid.Parse(match.Value), out var other) ? other.ToString("D") : match.Value);
        return value switch
        {
            JsonObject item => new JsonObject(item.Select(pair => KeyValuePair.Create(Text(pair.Key), Renamed(pair.Value, ids)))),
            JsonArray items => new JsonArray(items.Select(item => Renamed(item, ids)).ToArray()),
            JsonValue single when single.TryGetValue<string>(out var text) => JsonValue.Create(Text(text)),
            _ => value?.DeepClone()
        };
    }

    [GeneratedRegex("[0-9a-fA-F]{8}-[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-[0-9a-fA-F]{12}")]
    private static partial Regex Ids();
}
