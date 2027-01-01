using System.Text.Json;
using LiberaFx.Models.Graph;

namespace LiberaFx.Converter.Language;

/// <summary>
/// #621: <c>name = noise1.frequency</c> reads a value that stands on the card of another node, where the pin of that name is no output. It is a constant with that value and a
/// mark (<see cref="GraphNodeSnapshot.ReadsParameter"/>), so nothing after the editor knows of it, and the value follows the other card. A value that a wire gives is not read:
/// its number stands still while the effect plays another one.
/// </summary>
internal static class ParameterReads
{
    public const string Value = "value";
    /// <summary>In the layout of a line: the constant that its card looks like (<see cref="GraphNodeSnapshot.ConstantKind"/>).</summary>
    public const string ConstantKey = "constant";

    /// <summary>The constant with a value of this type; null for one that no calculation takes.</summary>
    public static GraphNodeDefinition? Constant(string type) => type switch
    {
        "float" => GraphNodeDefinition.Find(GraphNodeKind.Float),
        "int" => GraphNodeDefinition.Find(new("Int32")),
        "bool" => GraphNodeDefinition.Find(new("Bool")),
        "vector2" => GraphNodeDefinition.Find(new("FloatX2")),
        "vector3" => GraphNodeDefinition.Find(new("FloatX3")),
        "vector4" => GraphNodeDefinition.Find(new("FloatX4")),
        "color" => GraphNodeDefinition.TryFind("LiberaFx.Color", out var color) ? color : null, // its kind is its type id, not its name
        _ => null
    };

    /// <summary>The value with this name in the text; null when the node has none that can be read.</summary>
    public static NodeParameterDefinition? Find(NodePins pins, string text) => pins.Value(text) is { Hidden: false } found && Constant(found.Type) is not null ? found : null;

    public static JsonElement ValueOf(GraphNodeSnapshot node, NodeParameterDefinition parameter) =>
        node.Parameters?.FirstOrDefault(item => item.Id == parameter.Id && item.Type == parameter.Type)?.Value ?? parameter.DefaultValue;

    public static GraphNodeSnapshot Make(GraphNodeSnapshot source, NodeParameterDefinition parameter, Guid id, string name)
    {
        var constant = Constant(parameter.Type)!;
        return new(id, constant.Kind, name, source.X, source.Y, constant.PortType, constant.PortCategory,
            Parameters: [new(Value, parameter.Type, ValueOf(source, parameter))]) { ReadsParameter = new(source.Id, parameter.Id) };
    }

    /// <summary>The node with the value that the other one has now. Without its mark when there is nothing to read any more: the last number stays.</summary>
    public static GraphNodeSnapshot Follow(GraphNodeSnapshot node, IReadOnlyDictionary<Guid, GraphNodeSnapshot> graph)
    {
        if (node.ReadsParameter is not { } read) return node;
        if (!graph.TryGetValue(read.NodeId, out var source) || source.Id == node.Id || GraphNodeDefinition.Find(source.Kind) is not { } definition ||
            definition.Parameters.FirstOrDefault(item => item.Id == read.ParameterId) is not { } parameter || Constant(parameter.Type)?.Kind != node.Kind)
            return node with { ReadsParameter = null };
        var value = ValueOf(source, parameter);
        return node.Parameters is [{ Id: Value } own] && own.Type == parameter.Type && own.Value.GetRawText() == value.GetRawText()
            ? node : node with { Parameters = [new(Value, parameter.Type, value)] };
    }
}
