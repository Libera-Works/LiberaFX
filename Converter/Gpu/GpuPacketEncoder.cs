namespace LiberaFx.Converter.Gpu;

/// <summary>
/// #225 (docs/design/vm-typed-values.md, "#225: the concrete GPU format"): turns a kernel's SSA instructions into the
/// LGPK instruction stream. Constants leave the stream and become constant-pool operands; the other values get register
/// words by linear scan (a value's words free after its last reader, and a result may reuse the words of an operand it
/// reads last, because the interpreters load every operand before they store). One instruction is eight words:
/// op | type &lt;&lt; 16, destination word, a, b, c, d, aux, integer.
/// </summary>
public sealed class GpuEncodedKernel
{
    public const int InstructionWords = 8;
    public const uint NoOperand = uint.MaxValue;
    public const uint ConstantBit = 0x8000_0000u;
    private const uint OffsetBits = 0xff_ffffu;
    /// <summary>The register file of one kernel: 512 words (2 KiB) per particle, limit gpu-registers.</summary>
    public const uint MaxRegisterWords = 512;

    public IReadOnlyList<uint[]> Instructions { get; }
    public IReadOnlyList<uint> Constants { get; }
    public uint RegisterWords { get; }
    /// <summary>For each encoded instruction, the index of its SSA instruction (for mappings and diagnostics).</summary>
    public IReadOnlyList<int> Sources { get; }

    public static uint Lanes(GpuType type) => type is GpuType.Float2 or GpuType.Float3 or GpuType.Float4 ? (uint)type - 2u : 1u;

    public static uint Operand(uint offset, GpuType type, bool constant) =>
        offset >= 1u << 24 ? throw new InvalidOperationException("GPU operand offset out of range.")
            : offset | (uint)type << 24 | (constant ? ConstantBit : 0u);

    /// <summary>Ops whose operand d is a Float4 immediate constant (bounds, default value, thickness, stream).</summary>
    public static bool HasImmediateOperand(GpuInstruction instruction) => instruction.Opcode switch
    {
        GpuInstructionOpcode.SampleFlowMap => instruction.Type == GpuType.Float3,
        GpuInstructionOpcode.SampleField or GpuInstructionOpcode.FieldInside or GpuInstructionOpcode.SceneDepth
            or GpuInstructionOpcode.SceneCollide or GpuInstructionOpcode.PointSetSample or GpuInstructionOpcode.CurveLut => true,
        _ => false
    };

    /// <summary>
    /// The packet of a kernel. A Component needs no instruction: the operand that reads it names the lane's word in the vector (#395). The
    /// vector then lives until its last lane is read; a kernel that does not fit in the registers that way copies its lanes as before.
    /// </summary>
    internal static GpuEncodedKernel Create(IReadOnlyList<GpuInstruction> ssa, IReadOnlyList<GpuCurveTable>? curveTables = null)
    {
        var direct = new GpuEncodedKernel(ssa, curveTables, true);
        if (direct.RegisterWords <= MaxRegisterWords) return direct;
        var copied = new GpuEncodedKernel(ssa, curveTables, false);
        return copied.RegisterWords < direct.RegisterWords ? copied : direct;
    }

    internal GpuEncodedKernel(IReadOnlyList<GpuInstruction> ssa, IReadOnlyList<GpuCurveTable>? curveTables, bool readLanes)
    {
        var constants = new List<uint>();
        var pool = new Dictionary<string, uint>(StringComparer.Ordinal);
        uint Pool(uint[] words)
        {
            var key = string.Join(',', words);
            if (pool.TryGetValue(key, out var existing)) return existing;
            var offset = (uint)constants.Count;
            constants.AddRange(words);
            pool[key] = offset;
            return offset;
        }
        static uint[] ConstantWords(GpuInstruction instruction) => GpuOperationRegistry.Float(instruction.Type)
            ? new[] { instruction.FloatImmediate.X, instruction.FloatImmediate.Y, instruction.FloatImmediate.Z, instruction.FloatImmediate.W }
                .Take((int)Lanes(instruction.Type)).Select(BitConverter.SingleToUInt32Bits).ToArray()
            : [instruction.Integer0];

        // The SSA register r is written by instruction r (the stores follow). holder[r] is the register whose words hold its value.
        bool IsLane(GpuInstruction instruction) => readLanes && instruction.Opcode == GpuInstructionOpcode.Component;
        var holder = new int[ssa.Count];
        var lastUse = new int[ssa.Count];
        Array.Fill(lastUse, -1);
        for (var i = 0; i < ssa.Count; i++)
        {
            holder[i] = IsLane(ssa[i]) ? holder[ssa[i].A] : i;
            if (holder[i] != i) continue;
            foreach (var register in Reads(ssa[i])) lastUse[holder[register]] = i;
        }

        var operand = new uint[ssa.Count];
        // Grows past MaxRegisterWords on purpose: GpuProgramBudget reports the excess with the kernel id.
        var free = new List<bool>();
        var words = 0u;
        var encoded = new List<uint[]>(ssa.Count);
        var sources = new List<int>(ssa.Count);
        for (var i = 0; i < ssa.Count; i++)
        {
            var instruction = ssa[i];
            if (instruction.Opcode == GpuInstructionOpcode.Constant)
            {
                operand[i] = Operand(Pool(ConstantWords(instruction)), instruction.Type, true);
                continue;
            }
            if (IsLane(instruction))
            {
                operand[i] = Operand((operand[instruction.A] & OffsetBits) + instruction.Aux, instruction.Type, IsConstant(operand[instruction.A]));
                continue;
            }
            uint Ref(uint register) => register == CompiledRegisterKernel.MissingRegister ? NoOperand : operand[register];
            var a = Ref(instruction.A);
            var b = Ref(instruction.B);
            var c = Ref(instruction.C);
            var integer = instruction.Integer0;
            uint d;
            if (HasImmediateOperand(instruction))
            {
                var immediate = instruction.FloatImmediate;
                d = Operand(Pool([BitConverter.SingleToUInt32Bits(immediate.X), BitConverter.SingleToUInt32Bits(immediate.Y),
                    BitConverter.SingleToUInt32Bits(immediate.Z), BitConverter.SingleToUInt32Bits(immediate.W)]), GpuType.Float4, true);
            }
            else d = Ref(instruction.D);
            // Free the words of operands read for the last time: the result may take them.
            foreach (var register in Reads(instruction).Select(register => holder[register]))
                if (lastUse[register] == i && !IsConstant(operand[register])) Release(free, operand[register]);
            var destination = NoOperand;
            if (instruction.Destination != CompiledRegisterKernel.MissingRegister)
            {
                var lanes = Lanes(instruction.Type);
                var at = Allocate(free, lanes);
                words = Math.Max(words, at + lanes);
                destination = at;
                operand[i] = Operand(at, instruction.Type, false);
                if (lastUse[i] < 0) Release(free, operand[i]);
            }
            // #270: a CurveLut's Aux names the kernel's table; the packet carries the first word of its samples in the pool.
            var aux = instruction.Opcode == GpuInstructionOpcode.CurveLut ? Pool(curveTables![(int)instruction.Aux].Words) : instruction.Aux;
            encoded.Add([(uint)instruction.Opcode | (uint)instruction.Type << 16, destination, a, b, c, d, aux, integer]);
            sources.Add(i);
        }
        Instructions = encoded.AsReadOnly();
        Constants = constants.AsReadOnly();
        // At least one word: the engines treat a register buffer of zero words as "no packet".
        RegisterWords = Math.Max(1u, words);
        Sources = sources.AsReadOnly();
    }

    private static bool IsConstant(uint operand) => (operand & ConstantBit) != 0;

    private static IEnumerable<uint> Reads(GpuInstruction instruction)
    {
        var immediateD = HasImmediateOperand(instruction);
        foreach (var (register, index) in new[] { instruction.A, instruction.B, instruction.C, instruction.D }.Select((r, k) => (r, k)))
        {
            if (register == CompiledRegisterKernel.MissingRegister || (index == 3 && immediateD)) continue;
            yield return register;
        }
    }

    // Float2 starts on an even word, Float3 and Float4 on a multiple of 4 (a value never straddles a 16-byte row).
    private static uint Allocate(List<bool> free, uint lanes)
    {
        var align = lanes == 1 ? 1u : lanes == 2 ? 2u : 4u;
        for (var at = 0u; ; at += align)
        {
            while (free.Count < at + lanes) free.Add(true);
            var fits = true;
            for (var k = 0u; k < lanes && fits; k++) fits = free[(int)(at + k)];
            if (!fits) continue;
            for (var k = 0u; k < lanes; k++) free[(int)(at + k)] = false;
            return at;
        }
    }

    private static void Release(List<bool> free, uint operand)
    {
        var offset = operand & OffsetBits;
        var lanes = Lanes((GpuType)((operand >> 24) & 15u));
        for (var k = 0u; k < lanes; k++) free[(int)(offset + k)] = true;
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
