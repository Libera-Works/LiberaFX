using System.Text.Json;
using System.Text.Json.Nodes;

namespace LiberaFx.Conversion;

/// <summary>Reads the few members of a raw graph that the frame knows.</summary>
internal static class RawGraph
{
    public static string? Text(JsonObject item, string name) =>
        item[name] is JsonValue value && value.TryGetValue<string>(out var text) ? text : null;

    public static Guid Id(JsonObject node) => Guid.TryParse(Text(node, "Id"), out var id) ? id
        : throw new InvalidDataException("The file has a node without an id.");

    /// <summary>The nodes of one graph. An entry that is no node is left for the reader, which says what is wrong with it.</summary>
    public static JsonObject[] Nodes(JsonObject graph) =>
        graph["Nodes"] is JsonArray nodes ? nodes.OfType<JsonObject>().ToArray() : [];

    /// <summary>The node and all nodes in the graphs inside it.</summary>
    public static IEnumerable<JsonObject> AllNodes(JsonObject node)
    {
        yield return node;
        foreach (var graph in new[] { node["ChildGraph"] as JsonObject, LibraryCopy(node) })
            if (graph is not null)
                foreach (var inner in Nodes(graph).SelectMany(AllNodes)) yield return inner;
    }

    /// <summary>The copy of a Point Set library that a card holds as a text: a graph of its own. A change goes back with <see cref="SetLibraryCopy"/>.</summary>
    public static JsonObject? LibraryCopy(JsonObject node)
    {
        if (LibraryParameter(node) is not { } parameter || Text(parameter, "Value") is not { Length: > 0 } text) return null;
        try { return JsonNode.Parse(text, null, ConversionChain.Reading) as JsonObject; }
        catch (JsonException) { return null; } // the reader says what is wrong with it
    }

    public static void SetLibraryCopy(JsonObject node, JsonObject graph) => LibraryParameter(node)!["Value"] = graph.ToJsonString(ConversionChain.Writing);

    private static JsonObject? LibraryParameter(JsonObject node) =>
        (node["Parameters"] as JsonArray)?.OfType<JsonObject>().FirstOrDefault(item => Text(item, "Id") == "libraryGraph");

    /// <summary>The wires at a node, as text that can be compared.</summary>
    public static List<string> Wires(JsonObject graph, Guid node)
    {
        var id = node.ToString("D");
        bool At(JsonObject wire, string end) => string.Equals(Text(wire, end), id, StringComparison.OrdinalIgnoreCase);
        return graph["Connections"] is not JsonArray wires ? [] : wires.OfType<JsonObject>().Where(wire => At(wire, "SourceNodeId") || At(wire, "TargetNodeId"))
            .Select(wire => string.Join('|', Text(wire, "SourceNodeId"), Text(wire, "SourcePortId"), Text(wire, "TargetNodeId"), Text(wire, "TargetPortId")).ToLowerInvariant())
            .ToList();
    }

    public static void Replace(JsonArray nodes, JsonObject old, JsonObject other)
    {
        for (var index = 0; index < nodes.Count; index++)
            if (ReferenceEquals(nodes[index], old)) { nodes[index] = other; return; }
        throw new InvalidOperationException("The node is not in this graph.");
    }
}
