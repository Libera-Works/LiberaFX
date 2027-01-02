using System.Buffers.Binary;
using LiberaFx.Converter.Ir;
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
/// <param name="HostNodes">The nodes whose value the host writes before each evaluation, and what it writes there.</param>
/// <param name="Cards">#648: the nodes that are lines of a content, each with its card (<see cref="ContentCards"/>). With <see cref="Optimize"/> the fixed part of a content is a number.</param>
public sealed record VfxEncodeOptions(bool ShareValues = false, IReadOnlySet<Guid>? PinnedNodes = null, bool Optimize = false,
    IReadOnlyDictionary<Guid, IrUse>? HostNodes = null, IReadOnlyDictionary<Guid, string>? Cards = null)
{
    public static VfxEncodeOptions Default { get; } = new();
}

public sealed partial class VfxProgram
{
    private const int HeaderSize = 32;
    private const uint ConstantBit = 0x80000000u;
    private const uint NoOffset = 0xffffffffu;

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

    private (byte[] Bytes, IrProgram Program) Encode(VfxEncodeOptions options)
    {
        var ir = Lower(options, fixedNumbers: options.Optimize);
        var before = Watch is null ? null : ir.Program.Copy();
        RunIrPasses(ir, options, options.Optimize);
        var bytes = WriteIr(ir, options);
        if (before is not null) Watch?.Encoded(this, new([.. ir.Rows.Select(row => row.Node)], before, ir.Program), bytes);
        IrListing.Listener?.Invoke(new("CPU", "", ir.Program, new CpuIrNames(ir)));
        if (t_irReports is not null) ReportIr(options, ir, bytes);
        return (bytes, ir.Program);
    }

    /// <summary>
    /// Where a value stands after the passes: in the result of an instruction (its row and the word), or in the constant pool. A node without an instruction points at
    /// what stands for it, or at a zero that nobody reads.
    /// </summary>
    private readonly record struct Place(NodeRow? Row, Constant? Number, int Word);

    private sealed class Places
    {
        private readonly ProgramIr _ir;
        // For a node whose value nobody reads: a zero for each output. For one whose value is known: that value.
        private readonly Dictionary<IrInstruction, Constant[]> _numbers = [];
        // An output that is a number, of a node that another one stands for.
        private readonly Dictionary<Constant, Constant> _same = [];

        public Places(ProgramIr ir)
        {
            _ir = ir;
            foreach (var row in ir.Rows)
            {
                if (row.Call is not { } call || ir.HasCode(row)) continue;
                row.Constants.Clear(); // the numbers of a node go with its instruction
                if (call.Is(IrFlags.Constant))
                {
                    _numbers.Add(call, [.. row.Outputs.Select(output => Folded(call, output))]);
                    row.Constants.AddRange(_numbers[call]);
                    continue;
                }
                // The one that stands for an equal node can be unread as well: then nobody reads either of them.
                var stands = call;
                while (ir.Program.Fates.TryGetValue(stands.Id, out var fate) && fate.By is { } by) stands = by;
                if (ir.Program.Fates.ContainsKey(stands.Id))
                {
                    var zeros = row.Outputs.Select(output => output.Place.Value is { Source: Constant read } value && !ir.Program.Fates.ContainsKey(value.Id) ? read
                        : new Constant { Type = output.Type, Values = new double[VmOperations.TypeWords[(int)output.Type]] }).ToArray();
                    row.Constants.AddRange(zeros);
                    _numbers.Add(call, zeros);
                    continue;
                }
                for (var port = 0; port < row.Outputs.Count; port++)
                    if (row.Outputs[port].Place.Value.Source is Constant own) _same.Add(own, (Constant)((NodeRow)stands.Source!).Outputs[port].Place.Value.Source!);
            }
        }

        public Place Of(NodeRow row, int port) => row.Call is { } call && _numbers.TryGetValue(call, out var numbers) ? new(null, numbers[port], 0) : Of(row.Outputs[port].Place);

        /// <summary>What an instruction reads. Its own numbers stay its own, though an equal one may stand for them in the IR.</summary>
        public Place Input(NodeRow row, int input) => row.Numbers[input] is { } own ? new(null, own, 0) : Of(row.Call!.Inputs[input]);

        // The words of a calculated number, without its flags. A float is exact as a double.
        private static Constant Folded(IrInstruction call, Output output) => new()
        {
            Type = output.Type,
            Values = [.. call.Words.AsSpan(1 + output.Place.Lane, VmOperations.TypeWords[(int)output.Type]).ToArray().Select(word => output.Type == VmType.Int32 ? unchecked((int)word) : (double)BitConverter.UInt32BitsToSingle(word))]
        };

        private Place Of(IrOperand operand)
        {
            while (true)
            {
                if (operand.Value.Source is Constant number) return new(null, _same.GetValueOrDefault(number, number), operand.Lane);
                if (!_ir.Program.Fates.TryGetValue(operand.Value.Id, out var fate) && !operand.Value.Is(IrFlags.Constant)) return new((NodeRow)operand.Value.Source!, null, operand.Lane);
                if (fate.Why == IrNodeState.Place) { operand = IrPasses.LaneOf(operand.Value, operand.Lane); continue; }
                if (fate.Why == IrNodeState.Shared) { operand = operand with { Value = fate.By! }; continue; }
                var gone = (NodeRow)operand.Value.Source!;
                var port = gone.Outputs.FindLastIndex(output => output.Place.Value == operand.Value && output.Place.Lane <= operand.Lane);
                return new(null, _numbers[operand.Value][port], operand.Lane - gone.Outputs[port].Place.Lane);
            }
        }
    }

    private byte[] WriteIr(ProgramIr ir, VfxEncodeOptions options)
    {
        var count = _typedInstructions.Length;
        var rows = ir.Rows;
        var typeRecords = ir.TypeRecords;
        var indexById = ir.IndexById;
        var curveById = _curveInstructions.ToDictionary(item => item.NodeId);
        var places = new Places(ir);

        // Constants: every entry gets aligned words in the pool.
        var constantWords = 0;
        foreach (var row in rows)
            foreach (var constant in row.Constants)
            {
                var align = Alignment(constant.Type);
                constantWords = (constantWords + align - 1) / align * align;
                constant.Offset = (uint)constantWords;
                constantWords += VmOperations.TypeWords[(int)constant.Type];
            }

        // Liveness: the words of a table temporary are free again after its last reader. What the host or a node with a slot of its own reads keeps its words.
        var lastUse = Enumerable.Repeat(-1, count).ToArray();
        var pinned = PinnedNodes(options, indexById);
        foreach (var item in ir.Program.Instructions)
        {
            if (item.Source is not NodeRow && !item.Is(IrFlags.NoValue)) continue;
            var reader = item.Source as NodeRow;
            foreach (var input in item.Inputs)
            {
                if (input.Value.Source is not NodeRow owner || input.Value.Is(IrFlags.Constant)) continue;
                if (reader is not { Kind: 0 }) pinned[owner.Index] = true;
                if (reader is not null) lastUse[owner.Index] = reader.Index;
            }
            if (reader is { Kind: not 0 }) pinned[reader.Index] = true;
        }

        var forSelect = ForSelect(ir, options);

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

        var code = new List<uint>();
        var smap = new byte[count * 16];
        var vals = new List<byte[]>();
        var pmap = new List<(int Node, int Slot, byte[] Record)>();
        var curves = new List<FCurveKey>();
        var curveLuts = new CurveLutPool();
        uint Offset(Place place) => place.Number is { } number ? ConstantBit | (number.Offset + (uint)place.Word) : (uint)(block[place.Row!.Index] + place.Word);
        foreach (var row in rows)
        {
            var index = row.Index;
            var hasCode = ir.HasCode(row);
            var codeOffset = NoOffset;
            if (hasCode)
            {
                if (row.ResultWords > 0) block[index] = Allocate(row.ResultWords, row.ResultWords >= 3 ? 4 : row.ResultWords == 2 ? 2 : 1);
                var dst = (uint)block[index];
                var op = (VmOp)row.Call!.Operation.Number;
                codeOffset = (uint)(code.Count * 4);
                var inputs = Enumerable.Range(0, row.Call.Inputs.Count).Select(input => Offset(places.Input(row, input)));
                var operands = new List<uint>();
                switch (op)
                {
                    case VmOp.Time or VmOp.PhaseTime or VmOp.CurrentPhase:
                        operands.Add(dst);
                        break;
                    case VmOp.BranchTime:
                        operands.AddRange([dst, checked((uint)_typedInstructions[index].BranchGuardId)]);
                        break;
                    case VmOp.Curve:
                    {
                        var curve = curveById[_typedInstructions[index].NodeId];
                        operands.AddRange([dst, row.Call.Inputs.Count == 0 ? NoOffset : inputs.Single(),
                            (uint)index, (uint)curves.Count, (uint)curve.Keys.Length,
                            curve.Lut is null ? NoOffset : curveLuts.Add(curve.Lut)]);
                        curves.AddRange(curve.Keys);
                        break;
                    }
                    case VmOp.EnumSelect:
                        operands.AddRange([dst, (uint)index]);
                        break;
                    case VmOp.CallParameter or VmOp.Logical:
                        operands.AddRange([(uint)index, (uint)row.TypeRecord, dst, .. inputs]);
                        break;
                    case VmOp.CallSignal:
                        operands.AddRange([(uint)index, (uint)row.TypeRecord, .. inputs]);
                        break;
                    default:
                        operands.AddRange([dst, .. inputs]);
                        break;
                }
                code.Add((uint)op | (forSelect[index] ? 1u << 16 : 0) | (uint)operands.Count << 24);
                code.AddRange(operands);
            }
            // Free after the destination: an instruction never writes over its own sources.
            foreach (var dead in released[index])
                free.Add((block[dead], rows[dead].ResultWords));

            var record = smap.AsSpan(index * 16, 16);
            BinaryPrimitives.WriteUInt32LittleEndian(record, codeOffset);
            BinaryPrimitives.WriteUInt32LittleEndian(record[4..], row.Outputs.Count == 0 ? NoOffset : (uint)vals.Count);
            record[8] = (byte)row.Outputs.Count;
            record[9] = hasCode ? row.Kind : (byte)1;
            record[10] = (byte)(row.Outputs.Count != 0 && (row.Outputs[0].Flags & 1) != 0 ? 1 : 0);
            record[11] = row.Branches;
            var guard = _typedInstructions[index].BranchGuardId;
            BinaryPrimitives.WriteUInt16LittleEndian(record[12..], guard < 0 ? (ushort)0xffff : checked((ushort)guard));
            for (var port = 0; port < row.Outputs.Count; port++)
            {
                var value = new byte[12];
                BinaryPrimitives.WriteUInt32LittleEndian(value, (uint)index);
                value[4] = (byte)port;
                value[5] = (byte)row.Outputs[port].Type;
                value[6] = row.Outputs[port].Flags;
                BinaryPrimitives.WriteUInt32LittleEndian(value.AsSpan(8), Offset(places.Of(row, port)));
                vals.Add(value);
            }
            foreach (var constant in row.Constants.Where(constant => constant.Pmap))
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
        foreach (var row in rows)
            foreach (var constant in row.Constants)
            {
                var bits = constant.Bits();
                for (var lane = 0; lane < bits.Length; lane++)
                    BinaryPrimitives.WriteUInt32LittleEndian(pool.AsSpan((int)(constant.Offset + lane) * 4), bits[lane]);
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
    private bool[] ForSelect(ProgramIr ir, VfxEncodeOptions options)
    {
        var rows = ir.Rows;
        var result = new bool[rows.Length];
        bool Selects(NodeRow row) => ir.HasCode(row) && IsSelect((VmOp)row.Call!.Operation.Number);
        if (!rows.Any(Selects)) return result;
        var read = new bool[rows.Length];
        var needed = PinnedNodes(options, ir.IndexById);
        foreach (var id in _readByHost)
            if (ir.IndexById.TryGetValue(id, out var index)) needed[index] = true;
        for (var index = rows.Length - 1; index >= 0; index--)
        {
            var row = rows[index];
            var hasCode = ir.HasCode(row);
            var waits = read[index] && !needed[index];
            result[index] = waits && hasCode && row.Kind is 0 or 2 or 5 && row.Outputs.All(output => output.Type != VmType.Int32) &&
                (row.Kind != 0 || VmOperations.Table[(int)row.Call!.Operation.Number].Outputs.All(type => type != VmType.Int32));
            var passes = result[index] || waits && !hasCode;
            // A node that another one stands for reads that one.
            var gone = !hasCode && row.Call is { } call ? ir.Program.Fates.GetValueOrDefault(call.Id) : default(IrFate?);
            var sources = gone is { } fate ? fate.By is { } by ? [((NodeRow)by.Source!).Index] : [] : row.Reads;
            for (var source = 0; source < sources.Count; source++)
            {
                if (sources[source] < 0) continue;
                read[sources[source]] = true;
                if (!passes && !(Selects(row) && row.Kind == 0 && source >= 2)) needed[sources[source]] = true;
            }
        }
        return result;
    }

    private static bool IsSelect(VmOp op) => op is >= VmOp.SelectF1 and <= VmOp.SelectM44;

    // Nodes whose own value must stay where it is: named by the caller (bound inputs, Game I/O) or by the metadata tails.
    private bool[] PinnedNodes(VfxEncodeOptions options, Dictionary<Guid, int> indexById)
    {
        var pinned = new bool[_typedInstructions.Length];
        foreach (var id in options.PinnedNodes ?? new HashSet<Guid>())
            if (indexById.TryGetValue(id, out var index)) pinned[index] = true;
        foreach (var index in MetadataNodes(indexById)) pinned[index] = true;
        return pinned;
    }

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
