using System.Text.Json;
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

    /// <summary>
    /// #144: a typed matrix node (GraphTypedMatrixLowering kept it) as one table operation. Every input slot is the
    /// index of the input (GraphNodeDefinition.SlotInputs) and carries its default (identity for an unconnected matrix).
    /// </summary>
    private static VfxTableInstruction CompileMatrixNode(GraphNodeSnapshot node, GraphNodeDefinition definition, string domain,
        Func<string, int, (int Source, int Port)> input)
    {
        var type = MatrixVmType(domain);
        var suffix = type switch { VmType.Matrix3x3 => "M33", VmType.Matrix4x4 => "M44", _ => "M34" };
        VmOp Op(string name) => Enum.Parse<VmOp>(name);
        var ports = definition.SlotInputs.Select(port => port.Id).ToList();
        var outputs = new List<VfxTableOutput>();
        var inputs = new List<VfxTableInput>();

        double[] Defaults(string port, VmType inputType)
        {
            if (inputType is VmType.Matrix3x3 or VmType.Matrix3x4 or VmType.Matrix4x4) return Identity(inputType);
            var parameter = definition.Parameters.FirstOrDefault(item => item.Id == port);
            var value = node.Parameters?.FirstOrDefault(item => item.Id == port)?.Value ?? parameter?.DefaultValue;
            var words = VmOperations.TypeWords[(int)inputType];
            var result = new double[words];
            if (value is { ValueKind: JsonValueKind.Array } array)
            {
                var lanes = array.EnumerateArray().Select(item => item.GetDouble()).ToArray();
                Array.Copy(lanes, result, Math.Min(lanes.Length, words));
            }
            else if (value is { ValueKind: JsonValueKind.Number } number) result[0] = number.GetDouble();
            if (result.Any(item => !double.IsFinite(item)))
                throw new InvalidDataException($"Node '{node.Name}' has a nonfinite default for '{port}'.");
            return result;
        }

        void Add(string port, VmType inputType)
        {
            var words = VmOperations.TypeWords[(int)inputType];
            var (source, sourcePort) = input(port, words);
            var slot = ports.IndexOf(port);
            if (slot < 0) throw new InvalidDataException($"Node '{node.Name}' has no input '{port}'.");
            inputs.Add(new(slot, inputType, source, sourcePort, Defaults(port, inputType)));
        }

        VmOp Table(VmOp op, params string[] inputPorts)
        {
            var info = VmOperations.Table[(int)op];
            for (var index = 0; index < inputPorts.Length; index++) Add(inputPorts[index], info.Inputs[index]);
            for (var index = 0; index < info.Outputs.Length; index++) outputs.Add(new(info.Outputs[index], info.OutputOffsets[index]));
            return op;
        }

        VmOp op;
        switch (node.Kind.Value)
        {
            case "MatrixCompose":
                op = Table(Op("ComposeMatrix" + suffix), type == VmType.Matrix4x4
                    ? ["row0", "row1", "row2", "row3"] : ["row0", "row1", "row2"]);
                break;
            case "MatrixBreak":
                if (type == VmType.Matrix3x3)
                {
                    op = Table(VmOp.MatrixRowsM33, "matrix");
                    break;
                }
                op = VmOp.None;
                Add("matrix", type);
                for (var row = 0; row < 4; row++)
                    outputs.Add(row == 3 && type == VmType.Matrix3x4
                        ? new(VmType.Float4, 0, Constant: [0, 0, 0, 1])
                        : new(VmType.Float4, row * 4, AliasInput: 0));
                break;
            case "MatrixMultiply":
                op = Table(Op("MatrixMultiply" + suffix), "parent", "local");
                break;
            case "MatrixInverse":
                op = Table(Op("Inverse" + suffix), "matrix");
                break;
            case "TransformPoint":
                op = Table(Op("TransformPoint" + suffix), "matrix", "point");
                break;
            case "TransformDirection":
                op = Table(Op("TransformDirection" + suffix), "matrix", "direction");
                break;
            case "DecomposeTransform":
                if (type == VmType.Matrix3x3)
                    throw new InvalidDataException($"Node '{node.Name}' needs a 3x4 or 4x4 matrix; add To Matrix 3x4.");
                op = Table(Op("Decompose" + suffix), "matrix");
                break;
            case "MatrixAxes":
                op = Table(Op("MatrixAxes" + suffix), "matrix");
                break;
            case "Transform":
            {
                op = Table(VmOp.ComposeTransform, "position", "rotation", "scale");
                var order = node.Parameters?.FirstOrDefault(item => item.Id == "order")?.Value;
                var value = order is { ValueKind: JsonValueKind.Number } number && number.TryGetInt32(out var parsed) ? parsed : 0;
                if (value is < 0 or > 5) throw new InvalidDataException("Transform order must be a declared TransformOrder value.");
                // The order is a parameter, not a port: it takes the slot after the declared inputs.
                inputs.Add(new(ports.Count, VmType.Int32, -1, 0, [value], IsInt32: true));
                break;
            }
            case "ToMatrix4x4":
                op = Table(VmOp.ToMatrix4x4M34, "matrix");
                break;
            case "ToMatrix3x3":
                op = Table(VmOp.ToMatrix3x3M34, "matrix");
                break;
            case "ToMatrix3x4":
                op = Table(type switch
                {
                    VmType.Matrix3x3 => VmOp.ToMatrix3x4M33,
                    VmType.Matrix4x4 => VmOp.ToMatrix3x4M44,
                    _ => VmOp.MoveM34
                }, "matrix");
                if (outputs.Count == 1) outputs.Add(new(VmType.Float, 0, Constant: [1]));
                break;
            case var kind when SelectSchema.IsRuntime(node.Kind):
                op = Table(Op("Select" + definition.PortType switch
                {
                    "Float" => "F1", "FloatX2" => "F2", "FloatX3" => "F3", "FloatX4" or "Color" => "F4", _ => suffix
                }), "number", "limit", "below", "reached");
                return new(node.Id, op, inputs.ToArray(), outputs.ToArray(), Color: definition.PortType == "Color");
            case "MatrixRuntimeBoundary":
                op = Table(Op("Move" + suffix), "matrix");
                break;
            case "QuaternionToMatrix":
                // #156: normalizes first; a zero quaternion gives the identity (LbTypedMath quaternionToMatrix).
                op = Table(VmOp.QuaternionToMatrix, "q");
                break;
            default:
                throw new InvalidDataException($"Node '{node.Name}' ({node.Kind}) is not a typed matrix node.");
        }
        return new(node.Id, op, inputs.ToArray(), outputs.ToArray());
    }
}
