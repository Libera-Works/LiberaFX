using System.Text.Json;

namespace LiberaFx.Models.Graph;

/// <summary>
/// #359: the pins of a Select node (docs/design/value-logic.md). The first wire on an input decides the type of all inputs and
/// of the output, without one the first wire on the output does; without any wire the node is a Float again. The chooser
/// takes a number or a Bool, and a Bool names the first two inputs False and True.
/// </summary>
public static class SelectSchema
{
    public const string Kind = "Select";
    public const string ChooserPort = "index";
    /// <summary>The wire of a Point Set card: which shape, its number in the Attribute Graph once compiled.</summary>
    public const string PointSetType = "PointSet";
    public const string RangeParameter = "outOfRange";
    public const string RuntimePrefix = "LogicRuntimeSelect";
    public const string RuntimeMatrixKind = RuntimePrefix + "Matrix";

    public static bool IsNode(GraphNodeKind kind) => kind.Value == Kind;
    /// <summary>The internal node that takes one of two values, which a Select becomes (SelectLowering).</summary>
    public static bool IsRuntime(GraphNodeKind kind) => kind.Value.StartsWith(RuntimePrefix, StringComparison.Ordinal);

    /// <summary>A value a Select can pass on.</summary>
    public static bool Carries(string? type) =>
        type is "Float" or "FloatX2" or "FloatX3" or "FloatX4" or "Color" or "Bool" or "Location" or PointSetType || GraphMatrixTypes.IsMatrix(type);

    public static bool Chooses(string? type) => type is "Float" or "Bool";

    public static bool IsValuePort(string? port) => port is { Length: > 2 } && port.StartsWith("in", StringComparison.Ordinal) && char.IsAsciiDigit(port[2]);

    /// <summary>Whether a value of this type can go on the input, <paramref name="open"/> while no other input has a wire.</summary>
    public static bool Accepts(GraphNodeDefinition effective, string? port, string? type, bool open) =>
        port == ChooserPort ? Chooses(type) :
        IsValuePort(port) && Carries(type) && (open || GraphMatrixTypes.Compatible(type, effective.GetInputPortType(port)));

    /// <summary>An input without a wire has a number on its pin; a Bool (False), a Matrix (identity), a Location (none) and a Point Set (it needs its wire) do not.</summary>
    public static bool ShowsNumber(GraphNodeDefinition effective, string parameter)
    {
        if (!IsValuePort(parameter)) return parameter != ChooserPort || effective.GetInputPortType(ChooserPort) == "Float";
        return effective.InputPorts!.Any(port => port.Id == parameter) &&
            effective.PortType is not ("Bool" or "Location" or PointSetType) && !GraphMatrixTypes.IsMatrix(effective.PortType);
    }

    /// <summary>The wires' types; a type that a Select does not take leaves the node as it is, so that the wire is the error.</summary>
    public static GraphNodeDefinition Resolve(GraphNodeDefinition effective, string? chooser, string? value)
    {
        var byBool = chooser == "Bool";
        var type = Carries(value) ? value! : "Float";
        if (!byBool && type == effective.PortType) return effective;
        return effective with
        {
            PortType = type,
            InputPorts = effective.InputPorts!.Select(port => port.Id switch
            {
                ChooserPort => byBool ? port with { PortType = "Bool" } : port,
                "in0" when byBool => port with { PortType = type, Name = "False", ToolTip = "False", DisplayNameKey = "ValueLogic.Port.False" },
                "in1" when byBool => port with { PortType = type, Name = "True", ToolTip = "True", DisplayNameKey = "ValueLogic.Port.True" },
                _ => port with { PortType = type }
            }).ToArray(),
            OutputPorts = effective.OutputPorts!.Select(port => port with { PortType = type }).ToArray()
        };
    }

    public static double Number(GraphNodeSnapshot node, string parameter) =>
        node.Parameters?.FirstOrDefault(item => item.Id == parameter)?.Value is { ValueKind: JsonValueKind.Number } value ? value.GetDouble() : 0;
}
