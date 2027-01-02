using System.Text.Json;

namespace LiberaFx.Models.Graph;

/// <summary>
/// #464: what the value of a wire in the graph of a Procedural Texture or Material is: one number, a UV or an offset (two), a direction
/// (three), a colour or four numbers. While the picture is computed every value has four channels; a type says which of them
/// mean something, for the author, for the picture on the card and for <see cref="Takes"/>. The node files name it; the output
/// of a maths node has the widest type of its inputs, as <see cref="SingleValueRule"/> names them.
/// </summary>
public static class PictureTypes
{
    private static readonly string[] Widths = ["Float", "FloatX2", "FloatX3", "FloatX4", "Color"];

    /// <summary>The node with the types that its wires and values give to its outputs.</summary>
    public static GraphNodeDefinition Resolve(GraphNodeDefinition definition, GraphNodeSnapshot node, Func<string, string?> wired)
    {
        if (definition.OutputPorts is not { } outputs || !outputs.Any(port => port.SingleValue is { Always: false } rule && (rule.ByValues || rule.Inputs.Count > 0))) return definition;
        return definition with { OutputPorts = [.. outputs.Select(port => Type(port) is { } type && type != port.PortType ? port with { PortType = type } : port)] };

        string? Type(GraphOutputPortDefinition port) => port.SingleValue switch
        {
            // A Color Ramp of greys is a picture to colour something with, like any other.
            { ByValues: true } when definition.Kind.Value != "ImageColorRamp" => OfValues(definition, node),
            // An input without a wire has the number on the card, or else the UV.
            { Inputs: { Count: > 0 } inputs } => Widths[inputs.Max(id => Math.Max(0, Array.IndexOf(Widths,
                wired(id) ?? (definition.Parameters.Any(parameter => parameter.Id == id) ? "Float" : "FloatX2"))))],
            _ => null
        };
    }

    private static string? OfValues(GraphNodeDefinition definition, GraphNodeSnapshot node)
    {
        JsonElement? Value(string id) => (node.Parameters?.FirstOrDefault(item => item.Id == id)?.Value ?? definition.Parameters.FirstOrDefault(item => item.Id == id)?.DefaultValue) is
            { ValueKind: JsonValueKind.Number } value ? value : null;
        if (Value("parameterWidth") is { } width) return width.TryGetInt32(out var count) && count is >= 1 and <= 4 ? Widths[count - 1] : null;
        // A channel that is a pin of the card gets a number of its own while the effect plays.
        if (definition.Kind.Value == "ImageConstant" && ProceduralGraph.HasExposed(node.Parameters)) return "FloatX4";
        var channels = ((string[])["red", "green", "blue", "alpha"]).Select(id => Value(id)?.GetDouble()).ToArray();
        return channels.Distinct().Count() == 1 && channels[0] is not null ? "Float" : "FloatX4"; // as often an offset or a size as a colour
    }

    /// <summary>
    /// Whether an input takes the value although the types differ. One number is a UV along a line, a colour holds an offset, and a mask takes
    /// the first of any: pictures are made so. Only a direction needs three numbers, and one or two are none.
    /// </summary>
    public static bool Takes(string source, string target) => target != "FloatX3" || source is not ("Float" or "FloatX2" or "Int32" or "Bool") && !GraphEnumBranchSchema.IsEnumPort(source);

    /// <summary>The level has nodes of a picture: a graph on its own does not say where it stands.</summary>
    public static bool IsPicture(IEnumerable<GraphNodeSnapshot> level) => level.Any(node => Has(node.Kind));

    /// <summary>A node that stands in pictures only.</summary>
    public static bool Has(GraphNodeKind kind) => GraphNodeDefinition.Find(kind)?.Places.IsPictureOnly == true;
}
