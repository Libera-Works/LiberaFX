using System.Buffers.Binary;
using System.Text;
using LiberaFx.Converter.Ir;
using LiberaFx.Models.Graph;

namespace LiberaFx.Converter.Cpu;

public sealed partial class VfxProgram
{
    internal byte[] ToPackageBinary(VfxEncodeOptions? options = null) => Encode(options ?? VfxEncodeOptions.Default).Bytes;

    /// <summary>With what the program uses, and what of it its writes and pinned nodes depend on.</summary>
    internal (byte[] Bytes, IrHead Head, IrHead Results) ToPackage(VfxEncodeOptions options)
    {
        var (bytes, program) = Encode(options);
        return (bytes, program.Head, program.HeadOfResults());
    }

    /// <summary>
    /// The program bytecode: LFXB version <see cref="LiberaFx.Models.FormatVersions.VfxProgram"/>, the typed layout of
    /// docs/design/bytecode.md (#144). One slot per value; CPU particle stages may share words (<see cref="VfxEncodeOptions"/>).
    /// </summary>
    public byte[] ToBinary() => Encode(VfxEncodeOptions.Default).Bytes;

    private byte[] CreateLogicalEventMetadata()
    {
        const int instructionRecordSize = 32;
        const int routeRecordSize = 12;
        var size = checked(LogicalEventHeaderSize + _logicalInstructions.Length * instructionRecordSize +
            _logicalSignalRoutes.Length * routeRecordSize);
        var bytes = new byte[size];
        "LFLE"u8.CopyTo(bytes);
        BinaryPrimitives.WriteUInt16LittleEndian(bytes.AsSpan(4), 1);
        BinaryPrimitives.WriteUInt16LittleEndian(bytes.AsSpan(6),
            checked((ushort)_logicalInstructions.Length));
        BinaryPrimitives.WriteUInt32LittleEndian(bytes.AsSpan(8),
            checked((uint)_logicalSignalRoutes.Length));
        BinaryPrimitives.WriteUInt32LittleEndian(bytes.AsSpan(12), checked((uint)size));
        var indexById = _typedInstructions.Select((item, index) => (item.NodeId, Index: index))
            .ToDictionary(item => item.NodeId, item => item.Index);
        var offset = LogicalEventHeaderSize;
        foreach (var item in _logicalInstructions)
        {
            BinaryPrimitives.WriteUInt32LittleEndian(bytes.AsSpan(offset), checked((uint)indexById[item.NodeId]));
            item.TypeId.TryWriteBytes(bytes.AsSpan(offset + 4, 16), bigEndian: true, out _);
            BinaryPrimitives.WriteUInt32LittleEndian(bytes.AsSpan(offset + 20), checked((uint)item.AbiVersion));
            BinaryPrimitives.WriteUInt32LittleEndian(bytes.AsSpan(offset + 24), item.Configuration);
            bytes[offset + 28] = checked((byte)item.NumericInputCount);
            bytes[offset + 29] = checked((byte)item.SignalInputCount);
            bytes[offset + 30] = checked((byte)item.OutputWidth);
            bytes[offset + 31] = checked((byte)item.SignalBranchCount);
            offset += instructionRecordSize;
        }
        // LFLE carries every Signal route (custom Signal and logical nodes), sorted by source node and branch;
        // a branch keeps its targets in authored order (depth-first dispatch order).
        foreach (var route in _logicalSignalRoutes.OrderBy(route => route.SourceIndex).ThenBy(route => route.SourceBranch))
        {
            BinaryPrimitives.WriteUInt32LittleEndian(bytes.AsSpan(offset), checked((uint)route.SourceIndex));
            bytes[offset + 4] = checked((byte)route.SourceBranch);
            bytes[offset + 5] = checked((byte)route.TargetInputSlot);
            BinaryPrimitives.WriteUInt32LittleEndian(bytes.AsSpan(offset + 8),
                checked((uint)route.TargetIndex));
            offset += routeRecordSize;
        }
        return bytes;
    }

    private byte[] CreateEnumBranchMetadata()
    {
        var indexById = _typedInstructions.Select((item, index) => (item.NodeId, Index: index))
            .ToDictionary(item => item.NodeId, item => item.Index);
        const int enumValueRecordSize = 24;
        const int selectRecordSize = 68;
        const int guardRecordSize = 40;
        const int enumCaseRecordSize = 40;
        var selectRecordsOffset = EnumBranchHeaderSize + _enumValueInstructions.Length * enumValueRecordSize;
        var guardRecordsOffset = selectRecordsOffset + _enumSelectInstructions.Length * selectRecordSize;
        var caseDataOffset = guardRecordsOffset + _branchGuards.Length * guardRecordSize;
        var guardDataOffset = caseDataOffset + _enumSelectInstructions.Sum(item => item.Cases.Length * enumCaseRecordSize);
        var size = guardDataOffset + _branchGuards.Sum(item =>
            (item.CaseValues.Length + item.DefaultExcludedValues.Length) * 4);
        var bytes = new byte[size];
        "LFEB"u8.CopyTo(bytes);
        BinaryPrimitives.WriteUInt16LittleEndian(bytes.AsSpan(4), 1);
        BinaryPrimitives.WriteUInt16LittleEndian(bytes.AsSpan(6), checked((ushort)_branchGuards.Length));
        BinaryPrimitives.WriteUInt16LittleEndian(bytes.AsSpan(8), checked((ushort)_enumValueInstructions.Length));
        BinaryPrimitives.WriteUInt16LittleEndian(bytes.AsSpan(10), checked((ushort)_enumSelectInstructions.Length));
        BinaryPrimitives.WriteUInt32LittleEndian(bytes.AsSpan(12), checked((uint)size));
        var offset = EnumBranchHeaderSize;
        foreach (var item in _enumValueInstructions)
        {
            BinaryPrimitives.WriteInt32LittleEndian(bytes.AsSpan(offset), indexById[item.NodeId]);
            item.TypeId.TryWriteBytes(bytes.AsSpan(offset + 4, 16), bigEndian: true, out _);
            offset += 24;
        }
        var caseOffset = caseDataOffset;
        for (var index = 0; index < _enumSelectInstructions.Length; index++)
        {
            var item = _enumSelectInstructions[index];
            BinaryPrimitives.WriteInt32LittleEndian(bytes.AsSpan(offset), indexById[item.NodeId]);
            BinaryPrimitives.WriteInt32LittleEndian(bytes.AsSpan(offset + 4), item.SelectorIndex);
            BinaryPrimitives.WriteInt32LittleEndian(bytes.AsSpan(offset + 8), item.DefaultSourceIndex);
            item.TypeId.TryWriteBytes(bytes.AsSpan(offset + 12, 16), bigEndian: true, out _);
            bytes[offset + 28] = checked((byte)item.OutputWidth);
            bytes[offset + 29] = checked((byte)item.Cases.Length);
            BinaryPrimitives.WriteInt32LittleEndian(bytes.AsSpan(offset + 32), caseOffset);
            for (var lane = 0; lane < 4; lane++)
                BinaryPrimitives.WriteDoubleLittleEndian(bytes.AsSpan(offset + 36 + lane * 8), item.Fallback[lane]);
            offset += selectRecordSize;
            foreach (var branch in item.Cases)
            {
                BinaryPrimitives.WriteInt32LittleEndian(bytes.AsSpan(caseOffset), branch.Value);
                BinaryPrimitives.WriteInt32LittleEndian(bytes.AsSpan(caseOffset + 4), branch.SourceIndex);
                for (var lane = 0; lane < 4; lane++)
                    BinaryPrimitives.WriteDoubleLittleEndian(bytes.AsSpan(caseOffset + 8 + lane * 8),
                        branch.DefaultValue[lane]);
                caseOffset += enumCaseRecordSize;
            }
        }
        offset = guardRecordsOffset;
        foreach (var item in _branchGuards)
        {
            BinaryPrimitives.WriteInt32LittleEndian(bytes.AsSpan(offset), item.SelectorIndex);
            item.EnumTypeId.TryWriteBytes(bytes.AsSpan(offset + 4, 16), bigEndian: true, out _);
            BinaryPrimitives.WriteInt32LittleEndian(bytes.AsSpan(offset + 20), item.ParentGuardId);
            BinaryPrimitives.WriteUInt32LittleEndian(bytes.AsSpan(offset + 24), item.IncludesDefault ? 1u : 0u);
            BinaryPrimitives.WriteUInt16LittleEndian(bytes.AsSpan(offset + 28), checked((ushort)item.CaseValues.Length));
            BinaryPrimitives.WriteUInt16LittleEndian(bytes.AsSpan(offset + 30), checked((ushort)item.DefaultExcludedValues.Length));
            var guardIndex = (offset - guardRecordsOffset) / guardRecordSize;
            var guardValuesOffset = guardDataOffset + _branchGuards.Take(guardIndex)
                .Sum(guard => (guard.CaseValues.Length + guard.DefaultExcludedValues.Length) * 4);
            BinaryPrimitives.WriteInt32LittleEndian(bytes.AsSpan(offset + 32), guardValuesOffset);
            BinaryPrimitives.WriteInt32LittleEndian(bytes.AsSpan(offset + 36),
                guardValuesOffset + item.CaseValues.Length * 4);
            offset += guardRecordSize;
            foreach (var value in item.CaseValues)
            {
                BinaryPrimitives.WriteInt32LittleEndian(bytes.AsSpan(guardValuesOffset), value);
                guardValuesOffset += 4;
            }
            foreach (var value in item.DefaultExcludedValues)
            {
                BinaryPrimitives.WriteInt32LittleEndian(bytes.AsSpan(guardValuesOffset), value);
                guardValuesOffset += 4;
            }
        }
        return bytes;
    }

    private static byte[] CreateGameIoMetadata(IReadOnlyList<GameIoPort> ports)
    {
        if (ports.Count == 0) return [];
        var encodedNames = ports.Select(port => Encoding.UTF8.GetBytes(port.Name)).ToArray();
        var size = checked(GameIoHeaderSize + encodedNames.Sum(name => GameIoPortRecordSize + name.Length + 1));
        var bytes = new byte[size];
        "LFIO"u8.CopyTo(bytes);
        BinaryPrimitives.WriteUInt16LittleEndian(bytes.AsSpan(4), checked((ushort)ports.Count));
        var offset = GameIoHeaderSize;
        for (var index = 0; index < ports.Count; index++)
        {
            var port = ports[index];
            var name = encodedNames[index];
            var runtimeNodeIds = port.RuntimeNodeIds ?? [port.NodeId];
            if (runtimeNodeIds.Count is not (1 or 4) || name.Length is 0 or > 128 ||
                (port.Width == 16) != (runtimeNodeIds.Count == 4))
                throw new InvalidDataException($"Game I/O port '{port.Name}' has invalid runtime bindings.");
            for (var row = 0; row < runtimeNodeIds.Count; row++)
                runtimeNodeIds[row].TryWriteBytes(bytes.AsSpan(offset + row * 16), bigEndian: true, out _);
            bytes[offset + 64] = (byte)port.Kind;
            bytes[offset + 65] = checked((byte)port.Width);
            // Flags: bit 0 Color, bit 1 World (#144 stage 5), bit 2 the value of the signal before it (#196),
            // bit 3 its position (#290, after the value), bit 4 with bit 3: only for Signals that bring one.
            bytes[offset + 66] = (byte)((port.IsColor ? 1 : 0) | (port.IsWorld ? 2 : 0) | (port.IsSignalValue ? 4 : 0) | (port.IsBool ? 32 : 0) |
                port.SignalPosition switch { SignalPosition.None => 0, SignalPosition.Always => 8, _ => 24 });
            bytes[offset + 67] = checked((byte)runtimeNodeIds.Count);
            BinaryPrimitives.WriteUInt16LittleEndian(bytes.AsSpan(offset + 68), checked((ushort)name.Length));
            name.CopyTo(bytes, offset + GameIoPortRecordSize);
            offset += GameIoPortRecordSize + name.Length + 1;
        }
        return bytes;
    }
}
