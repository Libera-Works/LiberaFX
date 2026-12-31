using LiberaFx.Converter.Ir;

namespace LiberaFx.Converter.Gpu;

/// <summary>
/// #225 (docs/design/vm-typed-values.md, "#225: the concrete GPU format"): writes a kernel's instructions (#395, <see cref="GpuIr"/>) as the
/// LGPK instruction stream. Constants leave the stream and become constant-pool operands; the other values get register
/// words (<see cref="IrRegisters"/>). One instruction is eight words:
/// op | type &lt;&lt; 16, destination word, a, b, c, d, aux, integer.
/// </summary>
public sealed class GpuEncodedKernel
{
    public const int InstructionWords = 8;
    public const uint NoOperand = uint.MaxValue;
    public const uint ConstantBit = 0x8000_0000u;
    /// <summary>The register file of one kernel: 512 words (2 KiB) per particle, limit gpu-registers.</summary>
    public const uint MaxRegisterWords = 512;

    public IReadOnlyList<uint[]> Instructions { get; }
    public IReadOnlyList<uint> Constants { get; }
    public uint RegisterWords { get; }
    /// <summary>The program that was written, after the last pass.</summary>
    internal IrProgram Program { get; }
    /// <summary>For each encoded instruction, the one that it was written from. That one names the node.</summary>
    public IReadOnlyList<IrInstruction> Sources { get; }

    public static uint Lanes(GpuType type) => type is GpuType.Float2 or GpuType.Float3 or GpuType.Float4 ? (uint)type - 2u : 1u;

    public static uint Operand(uint offset, GpuType type, bool constant) =>
        offset >= 1u << 24 ? throw new InvalidOperationException("GPU operand offset out of range.")
            : offset | (uint)type << 24 | (constant ? ConstantBit : 0u);

    /// <summary>Ops whose operand d is a Float4 immediate constant (thickness, stream, table).</summary>
    public static bool HasImmediateOperand(GpuInstructionOpcode opcode) => opcode switch
    {
        GpuInstructionOpcode.SceneDepth or GpuInstructionOpcode.SceneCollide or GpuInstructionOpcode.PointSetSample or GpuInstructionOpcode.CurveLut => true,
        _ => false
    };

    /// <summary>
    /// The packet of a kernel. A Component needs no instruction: the operand that reads it names the lane's word in the vector (#395). The
    /// vector then lives until its last lane is read; a kernel that does not fit in the registers that way copies its lanes as before.
    /// </summary>
    /// <param name="number">The number of an operation in the packet, from its number in the program.</param>
    /// <param name="kept">The first register words, which hold other particles (GpuRememberedAttributes).</param>
    internal static GpuEncodedKernel Create(IrProgram program, IReadOnlyList<GpuCurveTable>? curveTables = null, Func<uint, uint>? number = null, int kept = 0)
    {
        var lanes = program.Copy();
        IrPasses.ReadLanes(lanes);
        var direct = new GpuEncodedKernel(lanes, curveTables, number, kept);
        if (direct.RegisterWords <= MaxRegisterWords) return direct;
        var copied = new GpuEncodedKernel(program, curveTables, number, kept);
        return copied.RegisterWords < direct.RegisterWords ? copied : direct;
    }

    private GpuEncodedKernel(IrProgram program, IReadOnlyList<GpuCurveTable>? curveTables, Func<uint, uint>? number, int kept)
    {
        var constants = new List<uint>();
        var pool = new Dictionary<string, uint>(StringComparer.Ordinal);
        uint Pool(ReadOnlySpan<uint> words)
        {
            var key = string.Join(',', words.ToArray());
            if (pool.TryGetValue(key, out var existing)) return existing;
            var offset = (uint)constants.Count;
            constants.AddRange(words);
            pool[key] = offset;
            return offset;
        }

        // Float2 starts on an even word, Float3 and Float4 on a multiple of 4 (a value never straddles a 16-byte row).
        // The registers grow past MaxRegisterWords on purpose: GpuProgramBudget reports the excess with the kernel id.
        var registers = IrRegisters.Assign(program, type => (int)Lanes(GpuIr.TypeOf(type)), words => words <= 2 ? words : 4, kept);
        var pooled = new Dictionary<IrInstruction, uint>();
        var encoded = new List<uint[]>(program.Instructions.Count);
        var sources = new List<IrInstruction>(program.Instructions.Count);
        foreach (var item in program.Instructions)
        {
            if (item.Is(IrFlags.Constant))
            {
                pooled.Add(item, Pool(GpuOperationRegistry.Float(item.ValueType) ? item.ImmediateBits[..(int)Lanes(item.ValueType)] : [item.Integer]));
                continue;
            }
            var immediate = HasImmediateOperand(item.Opcode);
            if (item.Inputs.Count > (immediate ? 3 : 4)) throw new InvalidOperationException($"{item.Opcode} reads {item.Inputs.Count} values; an instruction has no place for them.");
            uint Read(int index)
            {
                if (index >= item.Inputs.Count) return NoOperand;
                var (value, lane) = item.Inputs[index];
                var isConstant = value.Is(IrFlags.Constant);
                var at = isConstant ? pooled[value] : (uint)registers[value];
                return lane == IrOperand.Whole ? Operand(at, value.ValueType, isConstant) : Operand(at + (uint)lane, GpuType.Float, isConstant);
            }
            var d = immediate ? Operand(Pool(item.ImmediateBits), GpuType.Float4, true) : Read(3);
            // #270: a CurveLut's Aux names the kernel's table; the packet carries the first word of its samples in the pool.
            var aux = item.Opcode == GpuInstructionOpcode.CurveLut ? Pool(curveTables![(int)item.Aux].Words) : item.Aux;
            encoded.Add([(number?.Invoke(item.Operation.Number) ?? item.Operation.Number) | (uint)item.ValueType << 16,
                item.Is(IrFlags.NoValue) ? NoOperand : (uint)registers[item], Read(0), Read(1), Read(2), d, aux, item.Integer]);
            sources.Add(item);
        }
        Program = program;
        Instructions = encoded.AsReadOnly();
        Constants = constants.AsReadOnly();
        // At least one word: the engines treat a register buffer of zero words as "no packet".
        RegisterWords = Math.Max(1u, (uint)registers.Words);
        Sources = sources.AsReadOnly();
    }
}

/// <summary>#225: reads the instructions of a serialized LGPK packet (for tests and tools that inspect packets).</summary>
public static class GpuPacketReader
{
    public readonly record struct Instruction(GpuInstructionOpcode Opcode, GpuType Type, uint Destination, uint A, uint B, uint C, uint D,
        uint Aux, uint Integer);

    public static IReadOnlyList<Instruction> Instructions(byte[] packet)
    {
        uint Word(int offset) => System.Buffers.Binary.BinaryPrimitives.ReadUInt32LittleEndian(packet.AsSpan(offset, 4));
        var count = (int)Word(12);
        var result = new Instruction[count];
        for (var i = 0; i < count; i++)
        {
            var at = CompiledRegisterKernel.HeaderBytes + i * CompiledRegisterKernel.InstructionStride;
            var head = Word(at);
            result[i] = new((GpuInstructionOpcode)(head & 0xffff), (GpuType)(head >> 16 & 0xff), Word(at + 4), Word(at + 8),
                Word(at + 12), Word(at + 16), Word(at + 20), Word(at + 24), Word(at + 28));
        }
        return result;
    }
}
