using System.Buffers.Binary;
using LiberaFx.Models.Graph;

namespace LiberaFx.Services.Compilation;

/// <summary>
/// #144 encoder options. <see cref="ShareValues"/> turns on liveness allocation (header flag bit 0): the words of a
/// table-operation temporary are reused once its last reader ran. Values of custom, logical, enum, curve and phase
/// nodes, values read by those nodes, and every node in <see cref="PinnedNodes"/> or referenced by LFEB/LFIO/LFLE keep
/// their own words.
/// </summary>
public sealed record VfxEncodeOptions(bool ShareValues = false, IReadOnlySet<Guid>? PinnedNodes = null)
{
    public static VfxEncodeOptions Default { get; } = new();
}

public sealed partial class VfxProgram
{
    private const int HeaderSize = 32;
    private const uint ConstantBit = 0x80000000u;
    private const uint NoOffset = 0xffffffffu;

    private sealed class Operand
    {
        public int Node = -1;
        public int Port;
        public int Lane;
        public int Constant = -1;
    }

    private sealed class Constant
    {
        public int Slot;
        public VmType Type;
        public byte Flags;
        public double[] Values = [];
        public bool Pmap;
        public uint Offset;
    }

    private sealed class Output
    {
        public VmType Type;
        public byte Flags;
        public int Field;
        // An alias: an operand of this node plus Field words, or a constant of this node.
        public int AliasOperand = -1;
        public int AliasConstant = -1;
    }

    private sealed class Plan
    {
        public byte Kind;
        public VmOp Op;
        public int ResultWords;
        public byte Branches;
        public int TypeRecord = -1;
        public readonly List<Output> Outputs = [];
        public readonly List<Operand> Sources = [];
        public readonly List<Constant> Constants = [];
        public bool HasCode => Kind != 1 && !(Kind == 0 && Op == VmOp.None);
    }

    private static byte ValueFlags(GraphValueType type) =>
        (byte)(type == GraphValueType.Color ? 1 : type == GraphValueType.Enum ? 2 : 0);

    private static byte ParameterFlags(GraphValueType type) =>
        (byte)(type == GraphValueType.Color ? 1 : type == GraphValueType.Enum ? 4 : 0);

    private static VmType FloatType(int width) => width switch
    {
        1 => VmType.Float, 2 => VmType.Float2, 3 => VmType.Float3, 4 => VmType.Float4,
        _ => throw new InvalidDataException($"Unsupported value width {width}.")
    };

    private static int Alignment(VmType type) =>
        VmOperations.TypeWords[(int)type] >= 3 ? 4 : VmOperations.TypeWords[(int)type] == 2 ? 2 : 1;

    private byte[] Encode(VfxEncodeOptions options)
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
                Table(table.Op, table.Inputs.Select(input => Slot(input.Slot, input.Type, 0, input.SourceIndex, input.SourcePort,
                    input.Defaults)).ToArray());
                plan.Outputs.Clear();
                foreach (var output in table.Outputs)
                    plan.Outputs.Add(output.Constant is { } constant
                        ? new() { Type = output.Type, AliasConstant = Const(0, output.Type, 0, constant, pmap: false).Constant }
                        : new() { Type = output.Type, Field = output.Field });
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

        // Constants: every entry gets aligned words in the pool.
        var constantWords = 0;
        foreach (var plan in plans)
            foreach (var constant in plan.Constants)
            {
                var align = Alignment(constant.Type);
                constantWords = (constantWords + align - 1) / align * align;
                constant.Offset = (uint)constantWords;
                constantWords += VmOperations.TypeWords[(int)constant.Type];
            }

        // Owners and liveness: an alias shares its source's owner; a table temporary is freed after its last reader.
        var owners = new int[count][];
        var lastUse = Enumerable.Repeat(-1, count).ToArray();
        var pinned = new bool[count];
        foreach (var id in options.PinnedNodes ?? new HashSet<Guid>())
            if (indexById.TryGetValue(id, out var pinnedIndex)) pinned[pinnedIndex] = true;
        foreach (var index in MetadataNodes()) pinned[index] = true;
        int OwnerOf(Operand operand) => operand.Node < 0 ? -1 : owners[operand.Node][operand.Port];
        for (var index = 0; index < count; index++)
        {
            var plan = plans[index];
            foreach (var source in plan.Sources.Where(source => source.Node >= 0))
            {
                if (source.Node >= index || source.Port >= owners[source.Node].Length)
                    throw new InvalidDataException($"Node {index} reads an invalid value.");
                var owner = OwnerOf(source);
                if (owner < 0) continue;
                if (plan.Kind is not (0 or 1)) pinned[owner] = true;
                if (plan.HasCode) lastUse[owner] = Math.Max(lastUse[owner], index);
            }
            owners[index] = plan.Outputs.Select(output =>
                output.AliasConstant >= 0 ? -1 : output.AliasOperand >= 0 ? OwnerOf(plan.Sources[output.AliasOperand]) : index).ToArray();
            if (plan.Kind != 0) pinned[index] = true;
        }

        // Value words: aligned result blocks, reused only for unpinned table temporaries when sharing is on.
        var valueWords = 0;
        var free = new List<(int Start, int Length)>();
        var block = new int[count];
        var released = new List<int>[count];
        for (var index = 0; index < count; index++) released[index] = [];
        for (var index = 0; index < count; index++)
            if (lastUse[index] >= 0 && options.ShareValues && !pinned[index]) released[lastUse[index]].Add(index);
        int Allocate(int words, int align)
        {
            for (var item = 0; item < free.Count; item++)
            {
                var (start, length) = free[item];
                var aligned = (start + align - 1) / align * align;
                if (aligned + words > start + length) continue;
                free.RemoveAt(item);
                if (aligned > start) free.Add((start, aligned - start));
                if (aligned + words < start + length) free.Add((aligned + words, start + length - aligned - words));
                return aligned;
            }
            valueWords = (valueWords + align - 1) / align * align;
            var result = valueWords;
            valueWords += words;
            return result;
        }

        var valueOffsets = new uint[count][];
        var code = new List<uint>();
        var smap = new byte[count * 16];
        var vals = new List<byte[]>();
        var pmap = new List<(int Node, int Slot, byte[] Record)>();
        var curves = new List<FCurveKey>();
        var curveLuts = new CurveLutPool();
        uint Resolve(Operand operand)
        {
            if (operand.Constant >= 0) throw new InvalidOperationException();
            return valueOffsets[operand.Node][operand.Port] + (uint)operand.Lane;
        }
        for (var index = 0; index < count; index++)
        {
            var plan = plans[index];
            uint Operand(Operand operand) => operand.Constant >= 0
                ? ConstantBit | plan.Constants[operand.Constant].Offset : Resolve(operand);
            var dst = 0;
            if (plan.HasCode && plan.ResultWords > 0)
            {
                var align = plan.ResultWords >= 3 ? 4 : plan.ResultWords == 2 ? 2 : 1;
                dst = Allocate(plan.ResultWords, align);
                block[index] = dst;
            }
            valueOffsets[index] = plan.Outputs.Select(output =>
                output.AliasConstant >= 0 ? ConstantBit | plan.Constants[output.AliasConstant].Offset :
                output.AliasOperand >= 0 ? Operand(plan.Sources[output.AliasOperand]) + (uint)output.Field :
                (uint)(dst + output.Field)).ToArray();
            var codeOffset = NoOffset;
            if (plan.HasCode)
            {
                codeOffset = (uint)(code.Count * 4);
                var operands = new List<uint>();
                switch (plan.Op)
                {
                    case VmOp.Time or VmOp.PhaseTime or VmOp.CurrentPhase:
                        operands.Add((uint)dst);
                        break;
                    case VmOp.BranchTime:
                        operands.Add((uint)dst);
                        operands.Add(checked((uint)_typedInstructions[index].BranchGuardId));
                        break;
                    case VmOp.Curve:
                    {
                        var curve = curveById[_typedInstructions[index].NodeId];
                        operands.AddRange([(uint)dst, plan.Sources.Count == 0 ? NoOffset : Operand(plan.Sources[0]),
                            (uint)index, (uint)curves.Count, (uint)curve.Keys.Length,
                            curve.Lut is null ? NoOffset : curveLuts.Add(curve.Lut)]);
                        curves.AddRange(curve.Keys);
                        break;
                    }
                    case VmOp.EnumSelect:
                        operands.AddRange([(uint)dst, (uint)index]);
                        break;
                    case VmOp.CallParameter or VmOp.Logical:
                        operands.AddRange([(uint)index, (uint)plan.TypeRecord, (uint)dst]);
                        operands.AddRange(plan.Sources.Select(Operand));
                        break;
                    case VmOp.CallSignal:
                        operands.AddRange([(uint)index, (uint)plan.TypeRecord]);
                        operands.AddRange(plan.Sources.Select(Operand));
                        break;
                    default:
                        if (plan.Sources.Count != VmOperations.Table[(int)plan.Op].Inputs.Length)
                            throw new InvalidDataException($"Operation {plan.Op} has the wrong operand count.");
                        operands.Add((uint)dst);
                        operands.AddRange(plan.Sources.Select(Operand));
                        break;
                }
                code.Add((uint)plan.Op | (uint)operands.Count << 24);
                code.AddRange(operands);
            }
            // Free after the destination: an instruction never writes over its own sources.
            foreach (var dead in released[index])
                free.Add((block[dead], plans[dead].ResultWords));

            var record = smap.AsSpan(index * 16, 16);
            BinaryPrimitives.WriteUInt32LittleEndian(record, codeOffset);
            BinaryPrimitives.WriteUInt32LittleEndian(record[4..], plan.Outputs.Count == 0 ? NoOffset : (uint)vals.Count);
            record[8] = (byte)plan.Outputs.Count;
            record[9] = plan.Kind;
            record[10] = (byte)(plan.Outputs.Count != 0 && (plan.Outputs[0].Flags & 1) != 0 ? 1 : 0);
            record[11] = plan.Branches;
            var guard = _typedInstructions[index].BranchGuardId;
            BinaryPrimitives.WriteUInt16LittleEndian(record[12..], guard < 0 ? (ushort)0xffff : checked((ushort)guard));
            for (var port = 0; port < plan.Outputs.Count; port++)
            {
                var value = new byte[12];
                BinaryPrimitives.WriteUInt32LittleEndian(value, (uint)index);
                value[4] = (byte)port;
                value[5] = (byte)plan.Outputs[port].Type;
                value[6] = plan.Outputs[port].Flags;
                BinaryPrimitives.WriteUInt32LittleEndian(value.AsSpan(8), valueOffsets[index][port]);
                vals.Add(value);
            }
            foreach (var constant in plan.Constants.Where(constant => constant.Pmap))
            {
                var parameter = new byte[12];
                BinaryPrimitives.WriteUInt32LittleEndian(parameter, (uint)index);
                parameter[4] = checked((byte)constant.Slot);
                parameter[5] = (byte)constant.Type;
                parameter[6] = constant.Flags;
                BinaryPrimitives.WriteUInt32LittleEndian(parameter.AsSpan(8), constant.Offset);
                pmap.Add((index, constant.Slot, parameter));
            }
        }

        var pool = new byte[constantWords * 4];
        foreach (var plan in plans)
            foreach (var constant in plan.Constants)
                for (var lane = 0; lane < constant.Values.Length; lane++)
                {
                    var span = pool.AsSpan((int)(constant.Offset + lane) * 4);
                    if (constant.Type == VmType.Int32) BinaryPrimitives.WriteInt32LittleEndian(span, checked((int)constant.Values[lane]));
                    else BinaryPrimitives.WriteSingleLittleEndian(span, (float)constant.Values[lane]);
                }
        var curveBytes = new byte[curves.Count * CurveKeySize];
        for (var key = 0; key < curves.Count; key++)
        {
            var span = curveBytes.AsSpan(key * CurveKeySize);
            BinaryPrimitives.WriteDoubleLittleEndian(span, curves[key].TimeSeconds);
            BinaryPrimitives.WriteDoubleLittleEndian(span[8..], curves[key].Value);
            BinaryPrimitives.WriteDoubleLittleEndian(span[16..], curves[key].InSlope);
            BinaryPrimitives.WriteDoubleLittleEndian(span[24..], curves[key].OutSlope);
            span[32] = (byte)curves[key].Interpolation;
        }
        var nodeBytes = new byte[count * 16];
        for (var index = 0; index < count; index++)
            _typedInstructions[index].NodeId.TryWriteBytes(nodeBytes.AsSpan(index * 16), bigEndian: true, out _);
        var codeBytes = new byte[code.Count * 4];
        for (var word = 0; word < code.Count; word++) BinaryPrimitives.WriteUInt32LittleEndian(codeBytes.AsSpan(word * 4), code[word]);

        using var stream = new MemoryStream();
        var header = new byte[HeaderSize];
        "LFXB"u8.CopyTo(header);
        BinaryPrimitives.WriteUInt16LittleEndian(header.AsSpan(4), LiberaFx.Models.FormatVersions.VfxProgram);
        BinaryPrimitives.WriteUInt16LittleEndian(header.AsSpan(6), HeaderSize);
        BinaryPrimitives.WriteUInt32LittleEndian(header.AsSpan(8), (uint)count);
        BinaryPrimitives.WriteUInt32LittleEndian(header.AsSpan(12), (uint)valueWords);
        BinaryPrimitives.WriteUInt32LittleEndian(header.AsSpan(16), (uint)constantWords);
        BinaryPrimitives.WriteUInt32LittleEndian(header.AsSpan(20), options.ShareValues ? 1u : 0u);
        stream.Write(header);
        void Block(string tag, byte[] payload)
        {
            stream.Write(System.Text.Encoding.ASCII.GetBytes(tag));
            Span<byte> size = stackalloc byte[4];
            BinaryPrimitives.WriteUInt32LittleEndian(size, checked((uint)payload.Length));
            stream.Write(size);
            stream.Write(payload);
        }
        Block("NODE", nodeBytes);
        Block("SMAP", smap);
        Block("CODE", codeBytes);
        Block("CNST", pool);
        Block("VALS", vals.SelectMany(item => item).ToArray());
        Block("PMAP", pmap.OrderBy(item => item.Node).ThenBy(item => item.Slot).SelectMany(item => item.Record).ToArray());
        Block("TYPE", typeRecords.SelectMany(item => item).ToArray());
        Block("CURV", curveBytes);
        Block("CLUT", curveLuts.ToBytes());
        stream.Write(CreateEnumBranchMetadata());
        stream.Write(CreateGameIoMetadata(_gameIoPorts));
        stream.Write(CreateLogicalEventMetadata());
        return stream.ToArray();

        IEnumerable<int> MetadataNodes()
        {
            foreach (var item in _enumValueInstructions) yield return indexById[item.NodeId];
            foreach (var item in _enumSelectInstructions)
            {
                yield return indexById[item.NodeId];
                yield return item.SelectorIndex;
                if (item.DefaultSourceIndex >= 0) yield return item.DefaultSourceIndex;
                foreach (var branch in item.Cases.Where(branch => branch.SourceIndex >= 0)) yield return branch.SourceIndex;
            }
            foreach (var guard in _branchGuards) yield return guard.SelectorIndex;
            foreach (var port in _gameIoPorts)
                foreach (var id in port.RuntimeNodeIds ?? [port.NodeId])
                    if (indexById.TryGetValue(id, out var index)) yield return index;
            foreach (var item in _logicalInstructions) yield return indexById[item.NodeId];
            foreach (var route in _logicalSignalRoutes)
            {
                yield return route.SourceIndex;
                yield return route.TargetIndex;
            }
        }
    }
}
