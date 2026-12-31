using System.Buffers.Binary;
using LiberaFx.Converter.Ir;
using LiberaFx.Models.Graph;

namespace LiberaFx.Converter.Cpu;

public sealed partial class VfxProgram
{
    /// <summary>A number in the constant pool. One of a slot (<see cref="Pmap"/>) is there also when a wire hides it.</summary>
    private sealed class Constant
    {
        public int Slot;
        public VmType Type;
        public byte Flags;
        public double[] Values = [];
        public bool Pmap;
        public uint Offset;

        public uint[] Bits() => [.. Values.Select(value => Type == VmType.Int32 ? unchecked((uint)checked((int)value)) : BitConverter.SingleToUInt32Bits((float)value))];
    }

    private static IrType TypeOf(VmType type) => VmOperations.IrTypes[(int)type];

    /// <summary>An output and where it stands: some words of an instruction's result, or a number.</summary>
    private readonly record struct Output(VmType Type, byte Flags, IrOperand Place);

    /// <summary>What the package keeps of one node, whether or not it has an instruction after the passes: the host and the metadata tails find it by its index.</summary>
    private sealed class NodeRow(int index, IrNode node)
    {
        public int Index { get; } = index;
        public IrNode Node { get; } = node;
        public byte Kind;
        public byte Branches;
        public int ResultWords;
        public int TypeRecord = -1;
        /// <summary>Its one instruction; null when its outputs only say where values stand.</summary>
        public IrInstruction? Call;
        /// <summary>For each input of <see cref="Call"/>: the node's own number, or null for a wire.</summary>
        public readonly List<Constant?> Numbers = [];
        /// <summary>The nodes that its wires come from (-1 for a number), in the order of the inputs.</summary>
        public readonly List<int> Reads = [];
        public readonly List<Constant> Constants = [];
        public readonly List<Output> Outputs = [];
    }

    /// <summary>
    /// #395 (docs/design/effect-ir.md, section 2): the program in the shared instruction IR, and beside it the rows of the package. A node gives one instruction, or none
    /// when its outputs are only places. Never stored; <see cref="WriteIr"/> writes the LFXB stream from it.
    /// </summary>
    private sealed class ProgramIr(NodeRow[] rows, List<byte[]> typeRecords, Dictionary<Guid, int> indexById)
    {
        public IrProgram Program { get; } = new();
        public NodeRow[] Rows { get; } = rows;
        public List<byte[]> TypeRecords { get; } = typeRecords;
        public Dictionary<Guid, int> IndexById { get; } = indexById;

        public bool HasCode(NodeRow row) => row.Call is { } call && !Program.Fates.ContainsKey(call.Id);
    }

    // The particle attribute reads (Position .. Custom Attribute, particle operations 0x10..0x19): within one evaluation every read of an attribute sees the same
    // particle, because Signal commands (the writes) run after every value (LbCpuParticleBatchPlan.h).
    private static readonly HashSet<Guid> IrAttributeReadTypes =
        Enumerable.Range(0x10, 10).Select(suffix => new Guid($"7c7e1000-2521-4bdb-b8a0-2100000000{suffix:x2}")).ToHashSet();

    // What the particle nodes read and write, under the names that the GPU's kernels use too. The nodes of World Fields, Point Sets and events have only numbers here.
    private static readonly Dictionary<Guid, IrUse[]> IrParticleUses = new (int Node, IrUse[] Uses)[]
    {
        (0x10, [new(IrUseKind.ReadsAttribute, "Position")]), (0x11, [new(IrUseKind.ReadsAttribute, "Velocity")]), (0x12, [new(IrUseKind.ReadsAttribute, "Color")]),
        (0x13, [new(IrUseKind.ReadsAttribute, "Size")]), (0x14, [new(IrUseKind.ReadsAttribute, "Lifetime")]), (0x15, [new(IrUseKind.ReadsAttribute, "Age")]),
        (0x16, [new(IrUseKind.ReadsAttribute, "Id")]), (0x17, [new(IrUseKind.ReadsAttribute, "Seed")]), (0x18, [new(IrUseKind.Uniform, "deltaTime")]),
        (0x19, [new(IrUseKind.ReadsAttribute, "Custom")]), (0x29, [new(IrUseKind.Uniform, "spawnIndex")]),
        (0x20, [new(IrUseKind.WritesAttribute, "Position")]), (0x21, [new(IrUseKind.WritesAttribute, "Velocity")]), (0x22, [new(IrUseKind.WritesAttribute, "Color")]),
        (0x23, [new(IrUseKind.WritesAttribute, "Size")]), (0x24, [new(IrUseKind.WritesAttribute, "Lifetime")]), (0x26, [new(IrUseKind.WritesAttribute, "Age")]),
        (0x25, [new(IrUseKind.ReadsAttribute, "Position"), new(IrUseKind.ReadsAttribute, "Velocity"), new(IrUseKind.Uniform, "deltaTime"),
            new(IrUseKind.WritesAttribute, "Position"), new(IrUseKind.WritesAttribute, "Velocity")]), (0x27, [new(IrUseKind.WritesAttribute, "Custom")]),
        (0x1a, [new(IrUseKind.ReadsOthers)]), (0x1b, [new(IrUseKind.ReadsOthers)]), (0x1c, [new(IrUseKind.ReadsOthers)]), (0x1d, [new(IrUseKind.ReadsOthers)]),
        (0x6a, [new(IrUseKind.ReadsOthers)]), (0x66, [new(IrUseKind.ReadsOthers)]), (0x67, [new(IrUseKind.ReadsOthers)]), (0x69, [new(IrUseKind.ReadsOthers)])
    }.ToDictionary(item => new Guid($"7c7e1000-2521-4bdb-b8a0-2100000000{item.Node:x2}"), item => item.Uses);

    /// <summary>The typed program as instructions.</summary>
    /// <param name="fixedNumbers">Nobody sets a parameter of this program while it runs, but for the pinned nodes'.</param>
    private ProgramIr Lower(VfxEncodeOptions options, bool fixedNumbers)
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
        var rows = new NodeRow[count];
        var ir = new ProgramIr(rows, typeRecords, indexById);
        var program = ir.Program;
        var pinned = PinnedNodes(options, indexById);

        for (var index = 0; index < count; index++)
        {
            var node = _typedInstructions[index];
            var types = _valueTypes[index];
            var row = rows[index] = new NodeRow(index, new IrNode(node.NodeId.ToString("D")));
            var inputs = new List<IrOperand>();
            void Source(int source, int port)
            {
                if (source < 0 || source >= index || port >= rows[source].Outputs.Count)
                    throw new InvalidDataException($"Node {index} reads an invalid value.");
                inputs.Add(rows[source].Outputs[port].Place);
                row.Numbers.Add(null);
                row.Reads.Add(source);
            }
            // A number of an output, or of a place: it stays apart from the numbers that instructions read.
            IrOperand Own(Constant constant)
            {
                row.Constants.Add(constant);
                return new(program.Add(IrCatalogue.Cpu.Parameter, TypeOf(constant.Type), [], row.Node, constant, [(uint)index, (uint)row.Constants.Count]), 0);
            }
            void Const(int slot, VmType type, byte flags, double[] values)
            {
                var constant = Number(slot, type, flags, values);
                row.Constants.Add(constant);
                inputs.Add(new(fixedNumbers && !pinned[index]
                    ? program.Add(IrCatalogue.Cpu.Constant, TypeOf(type), [], row.Node, constant, [flags, .. constant.Bits()])
                    : program.Add(IrCatalogue.Cpu.Parameter, TypeOf(type), [], row.Node, constant, [(uint)index, (uint)row.Constants.Count]), 0));
                row.Numbers.Add(constant);
                row.Reads.Add(-1);
            }
            // An input slot with a parameter: the number is in the package also when a wire hides it.
            void Slot(int slot, VmType type, byte flags, int source, int port, double[] defaults)
            {
                if (source < 0) { Const(slot, type, flags, defaults); return; }
                row.Constants.Add(Number(slot, type, (byte)(flags | 2), defaults));
                Source(source, port);
            }
            void Emit(IrOperation operation, IrType type, params uint[] words)
            {
                row.Call = program.Add(pinned[index] ? operation with { Flags = operation.Flags | IrFlags.HasEffect } : operation, type, inputs, row.Node, row,
                    [unchecked((uint)node.BranchGuardId), .. words], uses: [.. Uses(node, row, customById.TryGetValue(node.NodeId, out var made) ? made.TypeId : null, options)]);
            }
            void Out(GraphValueType type, int field = 0) => row.Outputs.Add(new(VmTypeOf(type), ValueFlags(type), new(row.Call!, field)));
            void Table(VmOp op)
            {
                var info = VmOperations.Table[(int)op];
                if (inputs.Count != info.Inputs.Length) throw new InvalidDataException($"Operation {op} has the wrong operand count.");
                row.ResultWords = info.ResultWords;
                Emit(VmOperations.Ir[(int)op], VmOperations.Results[(int)op][0]);
            }
            void System(VmOp op, byte kind, int words, IrType type)
            {
                row.Kind = kind;
                row.ResultWords = words;
                Emit(VmOperations.Ir[(int)op], type);
            }
            // The outputs are words of the one input: a place, no calculation.
            void Words(IrOperand input, VmType type, int field) =>
                row.Outputs.Add(new(type, 0, new(program.Add(IrCatalogue.Cpu.Component, TypeOf(type), [input], row.Node, words: [(uint)field]), 0)));
            void NeededByHost()
            {
                if (pinned[index]) program.Add(IrCatalogue.Cpu.HostRead, IrType.None, row.Outputs.Select(output => output.Place), row.Node, words: [(uint)index]);
            }
            VmOp Named(string name) => Enum.Parse<VmOp>(name);
            int width = node.OutputWidth;
            string F(int lanes) => "F" + lanes;

            if (tableById.TryGetValue(node.NodeId, out var table))
            {
                if (table.Op == VmOp.None)
                {
                    // Break Matrix (3x4, 4x4) has no parameter slots: its rows are words of the source or of a number.
                    row.Kind = 1;
                    var sources = new List<IrOperand>();
                    foreach (var input in table.Inputs)
                        if (input.SourceIndex < 0) sources.Add(Own(Number(input.Slot, input.Type, 0, input.Defaults, pmap: false)));
                        else { Source(input.SourceIndex, input.SourcePort); sources.Add(inputs[^1]); }
                    foreach (var output in table.Outputs)
                        if (output.Constant is { } constant) row.Outputs.Add(new(output.Type, 0, Own(Number(0, output.Type, 0, constant, pmap: false))));
                        else Words(sources[output.AliasInput], output.Type, output.Field);
                    NeededByHost();
                    continue;
                }
                foreach (var input in table.Inputs)
                    Slot(input.Slot, input.Type, table.Color && input.Type == VmType.Float4 ? ParameterFlags(GraphValueType.Color) : (byte)0,
                        input.SourceIndex, input.SourcePort, input.Defaults);
                Table(table.Op);
                foreach (var output in table.Outputs)
                    row.Outputs.Add(output.Constant is { } constant
                        ? new(output.Type, 0, Own(Number(0, output.Type, 0, constant, pmap: false)))
                        : new(output.Type, table.Color ? ValueFlags(GraphValueType.Color) : (byte)0, new(row.Call!, output.Field)));
                continue;
            }
            if (customById.TryGetValue(node.NodeId, out var custom))
            {
                var isLogical = custom.Opcode == (byte)VfxOpcode.LogicalEventSignal;
                row.Kind = isLogical ? (byte)4 : custom.Opcode == 41 ? (byte)3 : (byte)2;
                var op = isLogical ? VmOp.Logical : custom.Opcode == 41 ? VmOp.CallSignal : VmOp.CallParameter;
                row.Branches = checked((byte)custom.BranchCount);
                var inputTypes = new List<VmType>();
                var colorMask = 0;
                for (var slot = 0; slot < custom.Inputs.Length; slot++)
                {
                    var input = custom.Inputs[slot];
                    var type = slot < types.InputTypes.Length ? types.InputTypes[slot] : GraphValueType.Vector4;
                    if (type == GraphValueType.Color) colorMask |= 1 << slot;
                    inputTypes.Add(VmTypeOf(type));
                    Slot(slot, VmTypeOf(type), ParameterFlags(type), input.SourceIndex, input.SourceComponent, input.Defaults);
                }
                var outputs = row.Kind == 3 ? [] : custom.Outputs ?? [new VfxCustomOutput(
                    types.OutputType != GraphValueType.None ? types.OutputType : custom.OutputIsColor ? GraphValueType.Color :
                        GraphValueTypeSchema.TryGetValueType(custom.OutputWidth switch
                        { 1 => "Float", 2 => "FloatX2", 3 => "FloatX3", _ => "FloatX4" }, out var fallback) ? fallback : GraphValueType.Float,
                    custom.OutputIsColor)];
                var fields = new List<(GraphValueType Type, int Field)>();
                var field = 0;
                var outputColorMask = 0;
                for (var output = 0; output < outputs.Length; output++)
                {
                    var type = outputs[output].IsColor ? GraphValueType.Color : outputs[output].Type;
                    if (type == GraphValueType.Color) outputColorMask |= 1 << output;
                    fields.Add((type, field));
                    field += (GraphValueTypeSchema.Width(type) + 3) / 4 * 4;
                }
                row.ResultWords = field;
                row.TypeRecord = TypeRecord(custom.TypeId, custom.AbiVersion, row.Kind, inputTypes,
                    fields.Select(output => VmTypeOf(output.Type)).ToList(), custom.BranchCount, colorMask, outputColorMask);
                Emit(IrAttributeReadTypes.Contains(custom.TypeId) ? VmOperations.ReadAttribute : VmOperations.Ir[(int)op], fields is [var first, ..] ? TypeOf(VmTypeOf(first.Type)) : IrType.None, (uint)row.TypeRecord);
                foreach (var (type, at) in fields) Out(type, at);
                continue;
            }
            switch (node.Opcode)
            {
                case VfxOpcode.Scalar or VfxOpcode.Vector2 or VfxOpcode.Vector3 or VfxOpcode.Vector4 or VfxOpcode.Color:
                    Slot(0, FloatType(width), ParameterFlags(types.OutputType), node.InputA, node.InputASourceComponent, node.DefaultA);
                    Table(Named("Move" + F(width)));
                    Out(types.OutputType);
                    break;
                case VfxOpcode.Int32:
                    Slot(0, VmType.Int32, 0, node.InputA, node.InputASourceComponent, node.DefaultA);
                    Table(VmOp.MoveI32);
                    Out(GraphValueType.Int32);
                    break;
                case VfxOpcode.EnumValue:
                    row.Kind = 6;
                    Slot(0, VmType.Int32, 4, node.InputA, node.InputASourceComponent, node.DefaultA);
                    Table(VmOp.MoveI32);
                    Out(GraphValueType.Enum);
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
                    Slot(0, type, 0, node.InputA, node.InputASourceComponent, node.DefaultA);
                    Slot(1, type, 0, node.InputB, node.InputBSourceComponent, node.DefaultB);
                    Table(Named(name + (integer ? "I32" : F(width))));
                    Out(types.OutputType);
                    break;
                }
                case VfxOpcode.ScalarToVector2 or VfxOpcode.ScalarToVector3 or VfxOpcode.ScalarToVector4:
                    Source(node.InputA, node.InputASourceComponent);
                    Table(Named("Broadcast" + F(width)));
                    Out(types.OutputType);
                    break;
                case VfxOpcode.BreakVector2 or VfxOpcode.BreakVector3 or VfxOpcode.BreakVector4:
                    row.Kind = 1;
                    Source(node.InputA, node.InputASourceComponent);
                    for (var lane = 0; lane < width; lane++) Words(inputs[0], VmType.Float, lane);
                    NeededByHost();
                    break;
                case VfxOpcode.Vector2ToVector3 or VfxOpcode.Vector2ToVector4 or VfxOpcode.Vector3ToVector4:
                    Source(node.InputA, node.InputASourceComponent);
                    Const(0, VmType.Float, 0, node.DefaultA);
                    Table(Named($"ExtendF{node.InputAWidth}F{width}"));
                    Out(types.OutputType);
                    break;
                case VfxOpcode.Vector3ToVector2 or VfxOpcode.Vector4ToVector2 or VfxOpcode.Vector4ToVector3:
                    Source(node.InputA, node.InputASourceComponent);
                    Table(Named($"TruncateF{node.InputAWidth}F{width}"));
                    Out(types.OutputType);
                    break;
                case VfxOpcode.MaskVector2 or VfxOpcode.MaskVector3 or VfxOpcode.MaskVector4:
                    Source(node.InputA, node.InputASourceComponent);
                    Const(0, FloatType(width), 8, node.DefaultA);
                    Table(Named("Mask" + F(width)));
                    Out(types.OutputType);
                    break;
                case VfxOpcode.ColorToVector4 or VfxOpcode.Vector4ToColor:
                    Source(node.InputA, node.InputASourceComponent);
                    Table(VmOp.MoveF4);
                    Out(types.OutputType);
                    break;
                case VfxOpcode.FloatToInt32 or VfxOpcode.Int32ToFloat:
                    Source(node.InputA, node.InputASourceComponent);
                    Table(node.Opcode == VfxOpcode.FloatToInt32 ? VmOp.FloatToInt32 : VmOp.Int32ToFloat);
                    Out(types.OutputType);
                    break;
                case VfxOpcode.Time: System(VmOp.Time, 11, 1, IrType.Float); Out(GraphValueType.Float); break;
                case VfxOpcode.PhaseTime: System(VmOp.PhaseTime, 10, 1, IrType.Float); Out(GraphValueType.Float); break;
                case VfxOpcode.BranchTime: System(VmOp.BranchTime, 8, 1, IrType.Float); Out(GraphValueType.Float); break;
                case VfxOpcode.CurrentPhase: System(VmOp.CurrentPhase, 9, 1, IrType.Int); Out(GraphValueType.Enum); break;
                case VfxOpcode.FCurve:
                    if (node.InputA >= 0) Source(node.InputA, node.InputASourceComponent);
                    System(VmOp.Curve, 5, 1, IrType.Float);
                    Out(GraphValueType.Float);
                    break;
                case VfxOpcode.EnumSelect: // its values are in the metadata tail (LFEB)
                    System(VmOp.EnumSelect, 7, GraphValueTypeSchema.Width(types.OutputType), TypeOf(VmTypeOf(types.OutputType)));
                    Out(types.OutputType);
                    break;
                default:
                    throw new InvalidDataException($"Opcode {node.Opcode} has no VM encoding.");
            }
        }
        return ir;

        static IEnumerable<IrUse> Uses(VfxTypedInstruction node, NodeRow row, Guid? type, VfxEncodeOptions options)
        {
            if (options.HostNodes?.TryGetValue(node.NodeId, out var host) == true) yield return host;
            if (node.Opcode == VfxOpcode.Time) yield return new(IrUseKind.Uniform, "time");
            if (type is not { } id || !IrParticleUses.TryGetValue(id, out var uses)) yield break;
            foreach (var use in uses)
                // A channel by its number, when no wire chooses it.
                yield return use.Name == "Custom" && row.Numbers is [{ Slot: 0 } slot, ..] ? use with { Name = $"Custom {(int)slot.Values[0]}" } : use;
        }

        static Constant Number(int slot, VmType type, byte flags, double[] values, bool pmap = true) =>
            new() { Slot = slot, Type = type, Flags = flags, Values = values.Take(VmOperations.TypeWords[(int)type]).ToArray(), Pmap = pmap };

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
    }
}
