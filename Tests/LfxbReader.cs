using System.Buffers.Binary;
using System.Text;
using LiberaFx.Services.Compilation;

/// <summary>#144: reads the typed LFXB layout (Runtime/BYTECODE.md) for compiler tests.</summary>
internal static class LfxbReader
{
    public const int HeaderSize = 32;
    private static readonly string[] Framed = ["NODE", "SMAP", "CODE", "CNST", "VALS", "PMAP", "TYPE", "CURV", "CLUT"];

    public static int NodeCount(byte[] bytes) => BinaryPrimitives.ReadInt32LittleEndian(bytes.AsSpan(8));

    /// <summary>The payload of a framed block (NODE .. CURV).</summary>
    public static ReadOnlySpan<byte> Block(byte[] bytes, string tag) => bytes.AsSpan(BlockRange(bytes, tag).Start, BlockRange(bytes, tag).Length);

    public static (int Start, int Length) BlockRange(byte[] bytes, string tag)
    {
        if (!bytes.AsSpan(0, 4).SequenceEqual("LFXB"u8) || BinaryPrimitives.ReadUInt16LittleEndian(bytes.AsSpan(6)) != HeaderSize)
            throw new InvalidDataException("Not a typed LFXB program.");
        var offset = HeaderSize;
        foreach (var name in Framed)
        {
            if (Encoding.ASCII.GetString(bytes, offset, 4) != name) throw new InvalidDataException($"Missing block {name}.");
            var length = BinaryPrimitives.ReadInt32LittleEndian(bytes.AsSpan(offset + 4));
            if (name == tag) return (offset + 8, length);
            offset += 8 + length;
        }
        throw new InvalidDataException($"Unknown block {tag}.");
    }

    /// <summary>The offset of the unframed tail (LFEB, optional LFIO, LFLE).</summary>
    public static int TailOffset(byte[] bytes)
    {
        var (start, length) = BlockRange(bytes, "CLUT");
        return start + length;
    }

    public static int IndexOf(byte[] bytes, Guid node)
    {
        var nodes = Block(bytes, "NODE");
        for (var index = 0; index < nodes.Length / 16; index++)
            if (new Guid(nodes.Slice(index * 16, 16), bigEndian: true) == node) return index;
        return -1;
    }

    /// <summary>SMAP record of a node: code offset, first value, value count, kind, flags, branches, guard.</summary>
    public static (uint Code, uint FirstValue, int ValueCount, int Kind, int Flags, int Branches, int Guard) Node(byte[] bytes, int index)
    {
        var record = Block(bytes, "SMAP").Slice(index * 16, 16);
        return (BinaryPrimitives.ReadUInt32LittleEndian(record), BinaryPrimitives.ReadUInt32LittleEndian(record[4..]),
            record[8], record[9], record[10], record[11], BinaryPrimitives.ReadUInt16LittleEndian(record[12..]));
    }

    /// <summary>The op and operands of a node's instruction, or null for an alias.</summary>
    public static (VmOp Op, uint[] Operands)? Instruction(byte[] bytes, int index)
    {
        var code = Node(bytes, index).Code;
        if (code == 0xffffffffu) return null;
        var stream = Block(bytes, "CODE");
        var word = BinaryPrimitives.ReadUInt32LittleEndian(stream[(int)code..]);
        var operands = new uint[word >> 24];
        for (var operand = 0; operand < operands.Length; operand++)
            operands[operand] = BinaryPrimitives.ReadUInt32LittleEndian(stream[((int)code + 4 + operand * 4)..]);
        return ((VmOp)(word & 0xffff), operands);
    }

    /// <summary>PMAP records: node, slot, type, flags, constant word offset.</summary>
    public static IEnumerable<(int Node, int Slot, VmType Type, int Flags, int Offset)> Parameters(byte[] bytes)
    {
        var pmap = Block(bytes, "PMAP").ToArray();
        for (var offset = 0; offset < pmap.Length; offset += 12)
            yield return (BinaryPrimitives.ReadInt32LittleEndian(pmap.AsSpan(offset)), pmap[offset + 4], (VmType)pmap[offset + 5],
                pmap[offset + 6], BinaryPrimitives.ReadInt32LittleEndian(pmap.AsSpan(offset + 8)));
    }

    /// <summary>The constants of one PMAP slot, as floats (Int32 slots as their integer values).</summary>
    public static double[] Constant(byte[] bytes, int node, int slot)
    {
        var parameter = Parameters(bytes).Single(item => item.Node == node && item.Slot == slot);
        var pool = Block(bytes, "CNST").ToArray();
        return Enumerable.Range(0, VmOperations.TypeWords[(int)parameter.Type]).Select(lane =>
        {
            var word = pool.AsSpan((parameter.Offset + lane) * 4, 4);
            return parameter.Type == VmType.Int32 ? BinaryPrimitives.ReadInt32LittleEndian(word) : (double)BinaryPrimitives.ReadSingleLittleEndian(word);
        }).ToArray();
    }

    /// <summary>VALS records of a node: type, flags, offset.</summary>
    public static (VmType Type, int Flags, uint Offset)[] Values(byte[] bytes, int index)
    {
        var node = Node(bytes, index);
        if (node.ValueCount == 0) return [];
        var vals = Block(bytes, "VALS").ToArray();
        return Enumerable.Range((int)node.FirstValue, node.ValueCount).Select(value =>
        {
            var record = vals.AsSpan(value * 12, 12);
            return ((VmType)record[5], (int)record[6], BinaryPrimitives.ReadUInt32LittleEndian(record[8..]));
        }).ToArray();
    }
}
