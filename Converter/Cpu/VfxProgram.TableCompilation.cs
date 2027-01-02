using System.Text.Json;
using LiberaFx.Converter.Ir;
using LiberaFx.Models.Graph;

namespace LiberaFx.Converter.Cpu;

public sealed partial class VfxProgram
{
    private static VmType MatrixVmType(string type) => type switch
    {
        GraphMatrixTypes.Matrix3x3 => VmType.Matrix3x3,
        GraphMatrixTypes.Matrix4x4 => VmType.Matrix4x4,
        _ => VmType.Matrix3x4
    };

    private static double[] Identity(VmType type) => type switch
    {
        VmType.Matrix3x3 => [1, 0, 0, 0, 1, 0, 0, 0, 1],
        VmType.Matrix3x4 => [1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0],
        _ => [1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1]
    };

    internal static GraphValueType GraphType(VmType type, bool color = false) => type switch
    {
        VmType.Float => GraphValueType.Float,
        VmType.Float2 => GraphValueType.Vector2,
        VmType.Float3 => GraphValueType.Vector3,
        VmType.Float4 => color ? GraphValueType.Color : GraphValueType.Vector4,
        VmType.Int32 => GraphValueType.Int32,
        VmType.Matrix3x3 => GraphValueType.Matrix3x3,
        VmType.Matrix3x4 => GraphValueType.Matrix3x4,
        VmType.Matrix4x4 => GraphValueType.Matrix4x4,
        _ => GraphValueType.None
    };

    internal static VmType VmTypeOf(GraphValueType type) => type switch
    {
        GraphValueType.Float => VmType.Float,
        GraphValueType.Vector2 => VmType.Float2,
        GraphValueType.Vector3 => VmType.Float3,
        GraphValueType.Vector4 or GraphValueType.Color => VmType.Float4,
        GraphValueType.Int32 or GraphValueType.Enum => VmType.Int32,
        GraphValueType.Matrix3x3 => VmType.Matrix3x3,
        GraphValueType.Matrix3x4 => VmType.Matrix3x4,
        GraphValueType.Matrix4x4 => VmType.Matrix4x4,
        _ => VmType.None
    };

    /// <summary>The type that the VM has for a pin; a pin for any matrix has the type of the node's matrix.</summary>
    private static VmType PinType(string? port, VmType matrix) => port == GraphMatrixTypes.Family ? matrix :
        GraphValueTypeSchema.TryGetValueType(port, out var type) ? VmTypeOf(type) : throw new InvalidDataException($"Port type '{port}' is not supported by the runtime.");

    /// <summary>
    /// A node that is an operation of the table, as the catalogue says (<see cref="VmNodes"/>). The slot of an operand is the place of its pin among the pins that
    /// hold a number (GraphNodeDefinition.SlotInputs); a value without a pin comes after them, and a pin that holds no number has no slot and needs a wire.
    /// </summary>
    /// <param name="input">Of a pin and the words of its type: the node that wires it, or -1, and that node's output.</param>
    private static VfxTableInstruction CompileTableNode(GraphNodeSnapshot node, GraphNodeDefinition definition, VmNode known, VmType matrix,
        Func<string?, int, (int Source, int Port)> input)
    {
        var op = known.Form(matrix);
        if (op == VmOp.None && known.Op is not (IrOp.Component or IrOp.MatrixRows or IrOp.MatrixConvert))
            throw new InvalidDataException($"Node '{node.Name}' does not take a {matrix}; add To Matrix 3x4.");
        VmOperationInfo? info = op == VmOp.None ? null : VmOperations.Table[(int)op];
        bool HoldsNumber(GraphInputPortDefinition port) => GraphMatrixTypes.IsMatrix(definition.GetInputPortType(port.Id)) || port.DefaultValue is not null ||
            definition.Parameters.Any(item => item.Id == port.Id) || known.Inputs.Any(item => item.Pin == port.Id && item.Value is not null);
        var slots = definition.SlotInputs.Where(HoldsNumber).Select(port => port.Id).ToList();
        var free = slots.Count;
        var inputs = new VfxTableInput[info?.Inputs.Length ?? known.Inputs.Length];
        for (var index = 0; index < inputs.Length; index++)
        {
            var (pin, value) = known.Inputs[index];
            var port = string.IsNullOrEmpty(pin) ? null : pin;
            var type = info is { } form ? form.Inputs[index] : PinType(definition.GetInputPortType(port), matrix);
            var (source, sourcePort) = pin is null ? (-1, 0) : input(port, VmOperations.TypeWords[(int)type]);
            var slot = port is null ? free++ : slots.IndexOf(port);
            // The compiler makes a choice at a limit with its number wired: one without has lost it on the way.
            if (source < 0 && (slot < 0 || known.Op == IrOp.SelectAtLimit && index == 0)) throw new InvalidDataException($"Node '{node.Name}' requires an input connection.");
            var flags = (byte)0;
            var number = slot < 0 ? [] : VmOperations.IsMatrix(type) ? Identity(type) : OwnNumber(node, definition, value ?? port!, type, out flags);
            inputs[index] = new(slot, type, source, sourcePort, number, flags);
        }

        var pins = definition.OutputPorts is null ? [node.PortType] : definition.OutputPorts
            .Where(port => definition.GetOutputPortCategory(port.Id) == GraphPortCategory.Parameter).Select(port => definition.GetOutputPortType(port.Id)!).ToArray();
        byte Flags(int pin) => pin < pins.Length && GraphValueTypeSchema.TryGetValueType(pins[pin], out var type) ? ValueFlags(type) : (byte)0;
        var outputs = new List<VfxTableOutput>();
        if (op == VmOp.None && known.Op == IrOp.MatrixConvert) info = VmOperations.Table[(int)(op = VmOp.MoveM34)]; // from a type to itself
        if (info is { } made)
            for (var index = 0; index < made.Outputs.Length; index++) outputs.Add(new(made.Outputs[index], made.OutputOffsets[index], Flags: Flags(index)));
        else if (known.Op == IrOp.MatrixRows)
            for (var row = 0; row < 4; row++)
                outputs.Add(row == 3 && matrix == VmType.Matrix3x4 ? new(VmType.Float4, 0, Constant: [0, 0, 0, 1]) : new(VmType.Float4, row * 4, AliasInput: 0));
        else
            for (var lane = 0; lane < VmOperations.TypeWords[(int)inputs[0].Type]; lane++) outputs.Add(new(VmType.Float, lane, AliasInput: 0));
        // A conversion of a matrix that cannot fail is always valid.
        if (known.Op == IrOp.MatrixConvert && outputs.Count < pins.Length) outputs.Add(new(VmType.Float, 0, Constant: [1]));
        if (!VmNodes.HasMatrix(node.Kind) && info is not null && VmOperations.TypeWords[(int)outputs[0].Type] != Width(node.PortType))
            throw new InvalidDataException($"Node '{node.Name}' declares an incompatible output type.");
        return new(node.Id, op, inputs, [.. outputs]);
    }

    /// <summary>The number that an operand has without a wire: the node's value with that name, or the default of the pin.</summary>
    private static double[] OwnNumber(GraphNodeSnapshot node, GraphNodeDefinition definition, string id, VmType type, out byte flags)
    {
        var parameter = definition.Parameters.FirstOrDefault(item => item.Id == id);
        // A file can hold a value with any type. The maths nodes take their default then; a matrix node and a choice at a limit say it.
        if (parameter is not null && (VmNodes.HasMatrix(node.Kind) || SelectSchema.IsRuntime(node.Kind)) &&
            node.Parameters?.FirstOrDefault(item => item.Id == id) is { } saved && saved.Type != parameter.Type)
            throw new InvalidDataException($"Node '{node.Name}' has a value of the type '{saved.Type}' for '{id}', which takes '{parameter.Type}'.");
        var value = parameter is null ? definition.InputPorts?.FirstOrDefault(port => port.Id == id)?.DefaultValue
            : node.Parameters?.FirstOrDefault(item => item.Id == id && item.Type == parameter.Type)?.Value ?? parameter.DefaultValue;
        if (value is not { } number || parameter is not null && !NodeParameter.IsValidValue(parameter.Type, number) ||
            GraphEnumDefinition.TryGetTypeId(parameter?.Type ?? "", out var enumeration) && !GraphEnumDefinition.All[enumeration].Values.Any(item => item.Value == number.GetInt32()))
            throw new InvalidDataException($"Node '{node.Name}' has an invalid value for '{id}'.");
        flags = parameter?.Type == "color" ? ParameterFlags(GraphValueType.Color) : (byte)0;
        switch (number.ValueKind)
        {
            case JsonValueKind.True or JsonValueKind.False: return [number.GetBoolean() ? 1 : 0];
            case JsonValueKind.Number: return [number.GetDouble()];
            case JsonValueKind.Array: return [.. number.EnumerateArray().Select(item => item.GetDouble())];
            default: // a lane for each lane of the result
                flags = 8;
                var text = number.GetString()!;
                var width = VmOperations.TypeWords[(int)type];
                return text.Length == width && text.All("xyzw".Contains) ? [.. text.Select(lane => (double)"xyzw".IndexOf(lane))]
                    : throw new InvalidDataException($"Node '{node.Name}' {id} must contain exactly {width} of x, y, z, or w.");
        }
    }
}
