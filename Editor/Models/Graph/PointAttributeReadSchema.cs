using System.Text.Json;

namespace LiberaFx.Models.Graph;

/// <summary>
/// Read Point Attribute (#107): reads a user attribute column of a Point Set by name at a Location. Its Value pin
/// takes the type chosen in its Type parameter (Float … Float4).
/// </summary>
public static class PointAttributeReadSchema
{
    public const string Kind = "PointSetReadAttribute";

    public static bool IsNode(GraphNodeKind kind) => kind.Value == Kind;

    public static string Name(IReadOnlyList<NodeParameterSnapshot>? parameters) => Text(parameters, "attribute").Trim();

    public static int Width(IReadOnlyList<NodeParameterSnapshot>? parameters)
    {
        var type = Text(parameters, "type");
        try { return PointAttributeColumns.WidthOf(type.Length == 0 ? "Float" : type); }
        catch (InvalidDataException) { return 1; }
    }

    public static string SchemaKey(IReadOnlyList<NodeParameterSnapshot>? parameters) => Width(parameters).ToString(System.Globalization.CultureInfo.InvariantCulture);

    public static GraphNodeDefinition Effective(GraphNodeDefinition definition, IReadOnlyList<NodeParameterSnapshot>? parameters)
    {
        if (!IsNode(definition.Kind)) return definition;
        var portType = PointAttributeColumns.PortTypeOf(Width(parameters));
        return definition with
        {
            PortType = portType,
            OutputPorts = definition.OutputPorts?.Select(port => port with { PortType = portType }).ToArray()
        };
    }

    private static string Text(IReadOnlyList<NodeParameterSnapshot>? parameters, string id) =>
        parameters?.FirstOrDefault(parameter => parameter.Id == id)?.Value is { ValueKind: JsonValueKind.String } value
            ? value.GetString() ?? "" : "";
}
