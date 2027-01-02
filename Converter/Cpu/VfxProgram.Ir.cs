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

        /// <summary>A value that is known has no code either: it stands in the constant pool.</summary>
        public bool HasCode(NodeRow row) => row.Call is { } call && !call.Is(IrFlags.Constant) && !Program.Fates.ContainsKey(call.Id);
    }

    /// <summary>A node that reads an attribute of its own particle: within one evaluation every read of an attribute sees the same particle, because Signal commands
    /// (the writes) run after every value (LbCpuParticleBatchPlan.h).</summary>
    private static bool ReadsAttribute(Guid typeId) => VmNodes.Call(typeId)?.Op == IrOp.ReadAttribute;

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
        var enumValues = _enumValueInstructions.Select(item => item.NodeId).ToHashSet();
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
                Guid? called = customById.TryGetValue(node.NodeId, out var made) ? made.TypeId : null;
                row.Call = program.Add(operation with { Flags = operation.Flags | (pinned[index] ? IrFlags.HasEffect : called is { } id && VmNodes.Ahead.ContainsKey(id) ? IrFlags.Ahead : IrFlags.None) }, type, inputs, row.Node, row,
                    [unchecked((uint)node.BranchGuardId), .. words], uses: [.. Uses(node, row, called, options)]);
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

            if (tableById.TryGetValue(node.NodeId, out var table))
            {
                if (table.Op == VmOp.None)
                {
                    // The outputs (lanes, rows of a matrix) are words of the source or of a number; they have no parameter slots.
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
                if (enumValues.Contains(node.NodeId)) row.Kind = 6;
                foreach (var input in table.Inputs)
                    if (input.Slot < 0) Source(input.SourceIndex, input.SourcePort);
                    else Slot(input.Slot, input.Type, input.Flags, input.SourceIndex, input.SourcePort, input.Defaults);
                Table(table.Op);
                foreach (var output in table.Outputs)
                    row.Outputs.Add(output.Constant is { } constant
                        ? new(output.Type, 0, Own(Number(0, output.Type, 0, constant, pmap: false)))
                        : new(output.Type, output.Flags, new(row.Call!, output.Field)));
                continue;
            }
            if (customById.TryGetValue(node.NodeId, out var custom))
            {
                row.Kind = custom.Op switch { VmOp.Logical => 4, VmOp.CallSignal => 3, _ => 2 };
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
                Emit(ReadsAttribute(custom.TypeId) ? VmOperations.ReadAttribute : VmOperations.Ir[(int)custom.Op], fields is [var first, ..] ? TypeOf(VmTypeOf(first.Type)) : IrType.None, (uint)row.TypeRecord);
                foreach (var (type, at) in fields) Out(type, at);
                continue;
            }
            switch (node.Op)
            {
                case VmOp.Time: System(node.Op, 11, 1, IrType.Float); Out(GraphValueType.Float); break;
                case VmOp.PhaseTime: System(node.Op, 10, 1, IrType.Float); Out(GraphValueType.Float); break;
                case VmOp.BranchTime: System(node.Op, 8, 1, IrType.Float); Out(GraphValueType.Float); break;
                case VmOp.CurrentPhase: System(node.Op, 9, 1, IrType.Int); Out(GraphValueType.Enum); break;
                case VmOp.Curve:
                    if (node.Input >= 0) Source(node.Input, node.InputPort);
                    System(node.Op, 5, 1, IrType.Float);
                    Out(GraphValueType.Float);
                    break;
                case VmOp.EnumSelect: // its values are in the metadata tail (LFEB)
                    System(node.Op, 7, GraphValueTypeSchema.Width(types.OutputType), TypeOf(VmTypeOf(types.OutputType)));
                    Out(types.OutputType);
                    break;
                default:
                    throw new InvalidDataException($"Instruction {node.Op} has no VM encoding.");
            }
        }
        return ir;

        static IEnumerable<IrUse> Uses(VfxTypedInstruction node, NodeRow row, Guid? type, VfxEncodeOptions options)
        {
            if (options.HostNodes?.TryGetValue(node.NodeId, out var host) == true) yield return host;
            if (node.Op == VmOp.Time) yield return new(IrUseKind.Uniform, "time");
            if (type is not { } id || VmNodes.Call(id) is not { } call) yield break;
            foreach (var use in call.Uses)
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
