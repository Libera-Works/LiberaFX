using System.Buffers.Binary;
using LiberaFx.Models.Graph;

namespace LiberaFx.Converter.Cpu;

/// <summary>
/// #144 encoder options. <see cref="ShareValues"/> turns on liveness allocation (header flag bit 0): the words of a
/// table-operation temporary are reused once its last reader ran. Values of custom, logical, enum, curve and phase
/// nodes, values read by those nodes, and every node in <see cref="PinnedNodes"/> or referenced by LFEB/LFIO/LFLE keep
/// their own words.
/// #270: <see cref="Optimize"/> runs the converter IR passes (docs/design/vm-speed.md, "Converter IR"): only for
/// distribution builds, never for live preview or debugging, which read every node's own value.
/// </summary>
public sealed record VfxEncodeOptions(bool ShareValues = false, IReadOnlySet<Guid>? PinnedNodes = null, bool Optimize = false)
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
        var ir = BuildIr();
        if (options.Optimize) RunIrPasses(ir, options);
        var bytes = WriteIr(ir, options);
        if (t_irReports is not null) ReportIr(options, ir, bytes);
        return bytes;
    }

    private byte[] WriteIr(ProgramIr ir, VfxEncodeOptions options)
    {
        var count = _typedInstructions.Length;
        var plans = ir.Plans;
        var typeRecords = ir.TypeRecords;
        var indexById = ir.IndexById;
        var curveById = _curveInstructions.ToDictionary(item => item.NodeId);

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
        foreach (var index in MetadataNodes(indexById)) pinned[index] = true;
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

        var forSelect = ForSelect(plans, options, indexById);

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
                code.Add((uint)plan.Op | (forSelect[index] ? 1u << 16 : 0) | (uint)operands.Count << 24);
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
    }

    /// <summary>
    /// #359: the instructions whose result nothing but a Select reads as one of its two values, directly or through others of
    /// the kind. Such a result may be no finite number: it does not stop the evaluation unless a Select chooses it, as if
    /// only the chosen input were computed (docs/design/value-logic.md).
    /// </summary>
    private bool[] ForSelect(Plan[] plans, VfxEncodeOptions options, Dictionary<Guid, int> indexById)
    {
        var result = new bool[plans.Length];
        if (!plans.Any(plan => IsSelect(plan.Op))) return result;
        var read = new bool[plans.Length];
        var needed = new bool[plans.Length];
        foreach (var id in _readByHost.Concat(options.PinnedNodes ?? new HashSet<Guid>()))
            if (indexById.TryGetValue(id, out var index)) needed[index] = true;
        foreach (var index in MetadataNodes(indexById)) needed[index] = true;
        for (var index = plans.Length - 1; index >= 0; index--)
        {
            var plan = plans[index];
            var waits = read[index] && !needed[index];
            result[index] = waits && plan.HasCode && plan.Kind is 0 or 2 or 5 && plan.Outputs.All(output => output.Type != VmType.Int32) &&
                (plan.Kind != 0 || VmOperations.Table[(int)plan.Op].Outputs.All(type => type != VmType.Int32));
            var passes = result[index] || waits && plan.Kind == 1;
            for (var source = 0; source < plan.Sources.Count; source++)
            {
                if (plan.Sources[source].Constant >= 0 || plan.Sources[source].Node < 0) continue;
                read[plan.Sources[source].Node] = true;
                if (!passes && !(plan.Kind == 0 && IsSelect(plan.Op) && source >= 2)) needed[plan.Sources[source].Node] = true;
            }
        }
        return result;
    }

    private static bool IsSelect(VmOp op) => op is >= VmOp.SelectF1 and <= VmOp.SelectM44;

    // Nodes the metadata tails (LFEB, LFIO, LFLE) name: their values keep their own words.
    private IEnumerable<int> MetadataNodes(Dictionary<Guid, int> indexById)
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
