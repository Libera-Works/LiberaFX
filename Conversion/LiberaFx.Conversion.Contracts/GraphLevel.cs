using System.Security.Cryptography;
using System.Text;
using System.Text.Json.Nodes;

namespace LiberaFx.Conversion;

/// <summary>One graph at any depth, as a step sees it.</summary>
public sealed class GraphLevel(JsonObject graph, JsonObject? owner, string stepId, Action<JsonObject, ConversionNoteKind, string> report)
{
    /// <summary>The object that holds Nodes and Connections: the project itself, or a ChildGraph with its settings.</summary>
    public JsonObject Graph { get; } = graph;

    /// <summary>The node that holds this graph; null at the top.</summary>
    public JsonObject? Owner { get; } = owner;

    public JsonArray Nodes => ArrayOf("Nodes");

    public JsonArray Connections => ArrayOf("Connections");

    /// <summary>
    /// The id of a node that the step makes. The same input gives the same id, so the states of the Undo history and the copies of a
    /// linked module still agree.
    /// </summary>
    public Guid NewId(Guid oldId, string role) => NewId(stepId, oldId, role);

    public static Guid NewId(string stepId, Guid oldId, string role) =>
        new(SHA256.HashData(Encoding.UTF8.GetBytes($"LiberaFx.conversion:{stepId}:{oldId:D}:{role}")).AsSpan(0, 16));

    /// <summary>A line of the report about a node of this level.</summary>
    public void Report(JsonObject node, ConversionNoteKind kind, string text)
    {
        if (kind == ConversionNoteKind.CouldNotConvert) throw new CouldNotConvertException(text);
        report(node, kind, text);
    }

    private JsonArray ArrayOf(string name)
    {
        if (Graph[name] is JsonArray array) return array;
        array = [];
        Graph[name] = array;
        return array;
    }
}
