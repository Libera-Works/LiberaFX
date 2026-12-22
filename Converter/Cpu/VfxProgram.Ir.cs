using System.Buffers.Binary;
using LiberaFx.Models.Graph;

namespace LiberaFx.Converter.Cpu;

public sealed partial class VfxProgram
{
    /// <summary>
    /// #270: the converter-internal IR between the typed program and the bytecode writer: one plan per node (its
    /// operation, its sources as node values or constants, its outputs). Passes (<see cref="RunIrPasses"/>)
    /// work on its data flow; the writer turns it into the LFXB stream. It is never stored in a package.
    /// </summary>
    private sealed class ProgramIr(Plan[] plans, List<byte[]> typeRecords, Dictionary<Guid, int> indexById)
    {
        public Plan[] Plans { get; } = plans;
        public List<byte[]> TypeRecords { get; } = typeRecords;
        public Dictionary<Guid, int> IndexById { get; } = indexById;
        // What the passes did (VfxIrReport).
        public int MergedReads { get; set; }
        public int SharedValues { get; set; }
        public int RemovedUnused { get; set; }
        public int UnusedMayFail { get; set; }
    }

    // #270: the typed program as IR plans, one per node (docs/design/vm-speed.md, "Converter IR"). Never stored.
    private ProgramIr BuildIr()
    {
        var count = _typedInstructions.Length;
        if (count > MaxInstructions) throw new InvalidDataException("Too many runtime nodes.");
        if (_valueTypes.Length != count)
            throw new InvalidDataException("The bytecode requires one value-type record per node.");
        var indexById = _typedInstructions.Select((item, index) => (item.NodeId, index)).ToDictionary(item => item.NodeId, item => item.index);
        var customById = _customInstructions.ToDictionary(item => item.NodeId);
        var logicalById = _logicalInstructions.ToDictionary(item => item.NodeId);
        var tableById = _tableInstructions.ToDictionary(item => item.NodeId);
        var curveById = _curveInstructions.ToDictionary(item => item.NodeId);
        var typeRecords = new List<byte[]>();
        var typeKeys = new Dictionary<string, int>();
        var plans = new Plan[count];

        for (var index = 0; index < count; index++)
        {
            var node = _typedInstructions[index];
            var types = _valueTypes[index];
            var plan = plans[index] = new Plan();
            Operand Source(int source, int port, int lane = 0) => new() { Node = source, Port = port, Lane = lane };
            Operand Const(int slot, VmType type, byte flags, double[] values, bool pmap = true, bool connected = false)
            {
                plan.Constants.Add(new() { Slot = slot, Type = type, Flags = (byte)(flags | (connected ? 2 : 0)),
                    Values = values.Take(VmOperations.TypeWords[(int)type]).ToArray(), Pmap = pmap });
                return new() { Constant = plan.Constants.Count - 1 };
            }
            // An input slot with a parameter: the constant always exists; a producer masks it.
            Operand Slot(int slot, VmType type, byte flags, int source, int port, double[] defaults)
            {
                var constant = Const(slot, type, flags, defaults, connected: source >= 0);
                return source >= 0 ? Source(source, port) : constant;
            }
            void Out(GraphValueType type, int field = 0) =>
                plan.Outputs.Add(new() { Type = VmTypeOf(type), Flags = ValueFlags(type), Field = field });
            void Table(VmOp op, params Operand[] sources)
            {
                plan.Op = op;
                plan.Sources.AddRange(sources);
                var info = VmOperations.Table[(int)op];
                plan.ResultWords = info.ResultWords;
                if (plan.Outputs.Count == 0)
                    for (var output = 0; output < info.Outputs.Length; output++)
                        plan.Outputs.Add(new() { Type = info.Outputs[output], Field = info.OutputOffsets[output] });
            }
            VmOp Named(string name) => Enum.Parse<VmOp>(name);
            int width = node.OutputWidth;
            string F(int lanes) => "F" + lanes;

            if (tableById.TryGetValue(node.NodeId, out var table))
            {
                if (table.Op == VmOp.None)
                {
                    // Break Matrix (3x4, 4x4) has no parameter slots: its rows alias the source or a constant.
                    var sources = table.Inputs.Select(input => input.SourceIndex >= 0 ? Source(input.SourceIndex, input.SourcePort) :
                        Const(input.Slot, input.Type, 0, input.Defaults, pmap: false)).ToArray();
                    plan.Kind = 1;
                    plan.Sources.AddRange(sources);
                    foreach (var output in table.Outputs)
                        plan.Outputs.Add(output.Constant is { } constant
                            ? new() { Type = output.Type, AliasConstant = Const(0, output.Type, 0, constant, pmap: false).Constant }
                            : new() { Type = output.Type, Field = output.Field, AliasOperand = output.AliasInput });
                    continue;
                }
                Table(table.Op, table.Inputs.Select(input => Slot(input.Slot, input.Type,
                    table.Color && input.Type == VmType.Float4 ? ParameterFlags(GraphValueType.Color) : (byte)0, input.SourceIndex,
                    input.SourcePort, input.Defaults)).ToArray());
                plan.Outputs.Clear();
                foreach (var output in table.Outputs)
                    plan.Outputs.Add(output.Constant is { } constant
                        ? new() { Type = output.Type, AliasConstant = Const(0, output.Type, 0, constant, pmap: false).Constant }
                        : new() { Type = output.Type, Field = output.Field, Flags = table.Color ? ValueFlags(GraphValueType.Color) : (byte)0 });
                continue;
            }
            if (customById.TryGetValue(node.NodeId, out var custom))
            {
                var isLogical = custom.Opcode == (byte)VfxOpcode.LogicalEventSignal;
                plan.Kind = isLogical ? (byte)4 : custom.Opcode == 41 ? (byte)3 : (byte)2;
                plan.Op = isLogical ? VmOp.Logical : custom.Opcode == 41 ? VmOp.CallSignal : VmOp.CallParameter;
                plan.Branches = checked((byte)custom.BranchCount);
                var inputTypes = new List<VmType>();
                var colorMask = 0;
                for (var slot = 0; slot < custom.Inputs.Length; slot++)
                {
                    var input = custom.Inputs[slot];
                    var type = slot < types.InputTypes.Length ? types.InputTypes[slot] : GraphValueType.Vector4;
                    if (type == GraphValueType.Color) colorMask |= 1 << slot;
                    inputTypes.Add(VmTypeOf(type));
                    plan.Sources.Add(Slot(slot, VmTypeOf(type), ParameterFlags(type), input.SourceIndex, input.SourceComponent,
                        input.Defaults));
                }
                var outputs = plan.Kind == 3 ? [] : custom.Outputs ?? [new VfxCustomOutput(
                    types.OutputType != GraphValueType.None ? types.OutputType : custom.OutputIsColor ? GraphValueType.Color :
                        GraphValueTypeSchema.TryGetValueType(custom.OutputWidth switch
                        { 1 => "Float", 2 => "FloatX2", 3 => "FloatX3", _ => "FloatX4" }, out var fallback) ? fallback : GraphValueType.Float,
                    custom.OutputIsColor)];
                var field = 0;
                var outputColorMask = 0;
                for (var output = 0; output < outputs.Length; output++)
                {
                    var type = outputs[output].IsColor ? GraphValueType.Color : outputs[output].Type;
                    if (type == GraphValueType.Color) outputColorMask |= 1 << output;
                    Out(type, field);
                    field += (GraphValueTypeSchema.Width(type) + 3) / 4 * 4;
                }
                plan.ResultWords = field;
                plan.TypeRecord = TypeRecord(custom.TypeId, custom.AbiVersion, plan.Kind, inputTypes,
                    plan.Outputs.Select(output => output.Type).ToList(), custom.BranchCount, colorMask, outputColorMask);
                continue;
            }
            switch (node.Opcode)
            {
                case VfxOpcode.Scalar or VfxOpcode.Vector2 or VfxOpcode.Vector3 or VfxOpcode.Vector4 or VfxOpcode.Color:
                    Out(types.OutputType);
                    Table(Named("Move" + F(width)), Slot(0, FloatType(width), ParameterFlags(types.OutputType),
                        node.InputA, node.InputASourceComponent, node.DefaultA));
                    break;
                case VfxOpcode.Int32:
                    Out(GraphValueType.Int32);
                    Table(VmOp.MoveI32, Slot(0, VmType.Int32, 0, node.InputA, node.InputASourceComponent, node.DefaultA));
                    break;
                case VfxOpcode.EnumValue:
                    plan.Kind = 6;
                    Out(GraphValueType.Enum);
                    Table(VmOp.MoveI32, Slot(0, VmType.Int32, 4, node.InputA, node.InputASourceComponent, node.DefaultA));
                    break;
                case VfxOpcode.Add or VfxOpcode.Subtract or VfxOpcode.Multiply or VfxOpcode.Divide or
                    >= VfxOpcode.AddVector2 and <= VfxOpcode.DivideVector4 or
                    VfxOpcode.Int32Add or VfxOpcode.Int32Subtract or VfxOpcode.Int32Multiply or VfxOpcode.Int32Divide:
                {
                    var integer = IsInt32Arithmetic(node.Opcode);
                    var name = node.Opcode.ToString() switch
                    {
                        var text when text.StartsWith("Int32", StringComparison.Ordinal) => text[5..],
                        var text when text.EndsWith("Vector2") || text.EndsWith("Vector3") || text.EndsWith("Vector4") => text[..^7],
                        var text => text
                    };
                    var type = integer ? VmType.Int32 : FloatType(width);
                    Out(types.OutputType);
                    Table(Named(name + (integer ? "I32" : F(width))),
                        Slot(0, type, 0, node.InputA, node.InputASourceComponent, node.DefaultA),
                        Slot(1, type, 0, node.InputB, node.InputBSourceComponent, node.DefaultB));
                    break;
                }
                case VfxOpcode.ScalarToVector2 or VfxOpcode.ScalarToVector3 or VfxOpcode.ScalarToVector4:
                    Out(types.OutputType);
                    Table(Named("Broadcast" + F(width)), Source(node.InputA, node.InputASourceComponent));
                    break;
                case VfxOpcode.BreakVector2 or VfxOpcode.BreakVector3 or VfxOpcode.BreakVector4:
                    plan.Kind = 1;
                    plan.Sources.Add(Source(node.InputA, node.InputASourceComponent));
                    for (var lane = 0; lane < width; lane++)
                        plan.Outputs.Add(new() { Type = VmType.Float, Field = lane, AliasOperand = 0 });
                    break;
                case VfxOpcode.Vector2ToVector3 or VfxOpcode.Vector2ToVector4 or VfxOpcode.Vector3ToVector4:
                    Out(types.OutputType);
                    Table(Named($"ExtendF{node.InputAWidth}F{width}"), Source(node.InputA, node.InputASourceComponent),
                        Const(0, VmType.Float, 0, node.DefaultA));
                    break;
                case VfxOpcode.Vector3ToVector2 or VfxOpcode.Vector4ToVector2 or VfxOpcode.Vector4ToVector3:
                    Out(types.OutputType);
                    Table(Named($"TruncateF{node.InputAWidth}F{width}"), Source(node.InputA, node.InputASourceComponent));
                    break;
                case VfxOpcode.MaskVector2 or VfxOpcode.MaskVector3 or VfxOpcode.MaskVector4:
                    Out(types.OutputType);
                    Table(Named("Mask" + F(width)), Source(node.InputA, node.InputASourceComponent),
                        Const(0, FloatType(width), 8, node.DefaultA));
                    break;
                case VfxOpcode.ColorToVector4 or VfxOpcode.Vector4ToColor:
                    Out(types.OutputType);
                    Table(VmOp.MoveF4, Source(node.InputA, node.InputASourceComponent));
                    break;
                case VfxOpcode.FloatToInt32 or VfxOpcode.Int32ToFloat:
                    Out(types.OutputType);
                    Table(node.Opcode == VfxOpcode.FloatToInt32 ? VmOp.FloatToInt32 : VmOp.Int32ToFloat,
                        Source(node.InputA, node.InputASourceComponent));
                    break;
                case VfxOpcode.Time or VfxOpcode.PhaseTime or VfxOpcode.BranchTime or VfxOpcode.CurrentPhase:
                    plan.Kind = node.Opcode switch
                    {
                        VfxOpcode.Time => 11, VfxOpcode.PhaseTime => 10, VfxOpcode.BranchTime => 8, _ => 9
                    };
                    plan.Op = node.Opcode switch
                    {
                        VfxOpcode.Time => VmOp.Time, VfxOpcode.PhaseTime => VmOp.PhaseTime,
                        VfxOpcode.BranchTime => VmOp.BranchTime, _ => VmOp.CurrentPhase
                    };
                    Out(node.Opcode == VfxOpcode.CurrentPhase ? GraphValueType.Enum : GraphValueType.Float);
                    plan.ResultWords = 1;
                    break;
                case VfxOpcode.FCurve:
                    plan.Kind = 5;
                    plan.Op = VmOp.Curve;
                    Out(GraphValueType.Float);
                    plan.ResultWords = 1;
                    if (node.InputA >= 0) plan.Sources.Add(Source(node.InputA, node.InputASourceComponent));
                    break;
                case VfxOpcode.EnumSelect:
                    plan.Kind = 7;
                    plan.Op = VmOp.EnumSelect;
                    Out(types.OutputType);
                    plan.ResultWords = GraphValueTypeSchema.Width(types.OutputType);
                    break;
                default:
                    throw new InvalidDataException($"Opcode {node.Opcode} has no VM encoding.");
            }
        }

        int TypeRecord(Guid typeId, int abi, byte kind, List<VmType> inputs, List<VmType> outputs, int branches,
            int inputColors, int outputColors)
        {
            if (inputs.Count > 16 || outputs.Count > 8 || branches > 8)
                throw new InvalidDataException("A custom node exceeds 16 inputs, 8 outputs or 8 Signal branches.");
            var record = new byte[56];
            typeId.TryWriteBytes(record, bigEndian: true, out _);
            BinaryPrimitives.WriteUInt32LittleEndian(record.AsSpan(16), checked((uint)abi));
            record[20] = kind;
            record[21] = (byte)inputs.Count;
            record[22] = (byte)outputs.Count;
            record[23] = (byte)branches;
            for (var input = 0; input < inputs.Count; input++) record[24 + input] = (byte)inputs[input];
            for (var output = 0; output < outputs.Count; output++) record[40 + output] = (byte)outputs[output];
            BinaryPrimitives.WriteUInt16LittleEndian(record.AsSpan(48), (ushort)inputColors);
            record[50] = (byte)outputColors;
            var key = Convert.ToHexString(record);
            if (!typeKeys.TryGetValue(key, out var index))
            {
                index = typeRecords.Count;
                typeRecords.Add(record);
                typeKeys.Add(key, index);
            }
            return index;
        }
        return new ProgramIr(plans, typeRecords, indexById);
    }
}
