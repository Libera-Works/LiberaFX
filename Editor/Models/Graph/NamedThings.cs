using System.Text.Json;

namespace LiberaFx.Models.Graph;

/// <summary>
/// The things that cards name in a value (#648): a card that makes one has "gives" at its value, a card that takes one has the same word as the
/// kind of the value's editor. Who looks for a name, or renames it, asks here and does not compare cards or the ids of their values.
/// </summary>
public static class NamedThings
{
    public const string PointSet = "pointSet", Field = "field", Topology = "topology", Attribute = "attribute", PointAttribute = "pointAttribute",
        Variable = "variable", ParticleSystem = "system", Event = "event";

    /// <summary>The ids of the values in which a card takes the name of such a thing.</summary>
    public static IEnumerable<string> Values(GraphNodeKind kind, string thing) =>
        GraphNodeDefinition.Find(kind)?.Parameters.Where(value => value.Names == thing).Select(value => value.Id) ?? [];

    /// <summary>The names that a card takes, without the empty ones.</summary>
    public static IEnumerable<string> Taken(GraphNodeSnapshot node, string thing) =>
        Values(node.Kind, thing).Select(id => Text(node, id)).Where(name => name.Length > 0);

    public static bool Gives(GraphNodeKind kind, string thing) => GraphNodeDefinition.Find(kind)?.Parameters.Any(value => value.Gives == thing) == true;

    /// <summary>The name that a card gives, or an empty one.</summary>
    public static string Given(GraphNodeSnapshot node, string thing) =>
        GraphNodeDefinition.Find(node.Kind)?.Parameters.FirstOrDefault(value => value.Gives == thing) is { } value ? Text(node, value.Id) : "";

    /// <summary>The card with other names for the things that it takes. <paramref name="renamed"/> gives null for a name that stays.</summary>
    public static GraphNodeSnapshot Renamed(GraphNodeSnapshot node, string thing, Func<string, string?> renamed)
    {
        var values = Values(node.Kind, thing).ToArray();
        return values.Length == 0 || node.Parameters is null ? node : node with
        {
            Parameters = node.Parameters.Select(value => values.Contains(value.Id) && value.Value.ValueKind == JsonValueKind.String &&
                renamed(value.Value.GetString()!.Trim()) is { } name ? value with { Value = JsonSerializer.SerializeToElement(name) } : value).ToArray()
        };
    }

    /// <summary>A card of an effect or of a particle that reads a Point Set: it names one, or it gives a value of the Location that another card picked.
    /// The cards of other graphs, such as a Derived Field, get their points another way.</summary>
    public static bool ReadsPointSet(GraphNodeKind kind) => GraphNodeDefinition.Find(kind) is { IsInternalRuntime: false } card &&
        (card.Parameters.Any(value => value.Names == PointSet) && InProgram(card) ||
         card.InputPorts?.Any(port => port.PortType == "Location") == true && card.OutputPorts?.Any(port => port.Category != GraphPortCategory.Signal) == true);

    /// <summary>A card of an effect or of a particle that reads a Field by its name.</summary>
    public static bool ReadsField(GraphNodeKind kind) => GraphNodeDefinition.Find(kind) is { } card && card.Parameters.Any(value => value.Names == Field) && InProgram(card);

    private static bool InProgram(GraphNodeDefinition card) => card.Places.IsUsable(NodePlace.Effect) || card.Places.IsUsable(NodePlace.Emission) ||
        card.Places.IsUsable(NodePlace.CpuSpawn) || card.Places.IsUsable(NodePlace.CpuUpdate);

    private static string Text(GraphNodeSnapshot node, string id) =>
        node.Parameters?.FirstOrDefault(parameter => parameter.Id == id)?.Value is { ValueKind: JsonValueKind.String } value ? value.GetString()!.Trim() : "";
}
