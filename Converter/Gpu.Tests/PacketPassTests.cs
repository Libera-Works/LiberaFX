using LiberaFx.Converter.Gpu;

/// <summary>
/// #395: a packet holds no value that nobody reads and no copy of a vector's lane, and it still stores the same bits as the
/// kernel's own list of values. Pure operations run on the GPU's code compiled into Core; what comes from outside (attributes,
/// uniforms) is made up from its number.
/// </summary>
internal static class PacketPassTests
{
    private const uint None = uint.MaxValue;

    public static void Run()
    {
        var programs = new[] { GpuSamples.CreateEmitter(), GpuSamples.CreateMathProbe(), GpuSamples.CreateNoiseProbe() };
        foreach (var kernel in programs.SelectMany(program => GpuCompiler.Compile(program).RegisterKernels)) SameStores(kernel);
        ReadsLanes();
        KeepsEffects();
        CopiesWhatDoesNotFit();
    }

    private static GpuNode Attribute(string id, string name, GpuType type) => new() { Id = id, Op = GpuOp.ReadAttribute, Type = type, Attribute = name };
    private static GpuNode Node(string id, GpuOp op, GpuType type, params string[] inputs) => new() { Id = id, Op = op, Type = type, Inputs = [.. inputs] };
    private static GpuNode Lane(string id, string input, int lane) => Node(id, GpuOp.Component, GpuType.Float, input) with { ComponentIndex = lane };

    private static CompiledGpuProgram Update(List<GpuNode> nodes, params AttributeWrite[] writes)
    {
        var emitter = GpuSamples.CreateEmitter();
        return GpuCompiler.Compile(emitter with
        {
            Kernels = [.. emitter.Kernels.Select(kernel => kernel.Stage == KernelStage.Update ? kernel with { Nodes = nodes, Writes = [.. writes] } : kernel)]
        });
    }

    private static CompiledRegisterKernel Kernel(CompiledGpuProgram program) => program.RegisterKernels.Single(kernel => kernel.Stage == KernelStage.Update);
    private static bool Has(CompiledRegisterKernel kernel, GpuInstructionOpcode op) => kernel.Encoded.Instructions.Any(words => (words[0] & 0xffff) == (uint)op);

    private static void ReadsLanes()
    {
        var kernel = Kernel(Update(
        [
            Attribute("velocity", "Velocity", GpuType.Float3), Attribute("unread", "Color", GpuType.Float4), Node("alsoUnread", GpuOp.Normalize, GpuType.Float4, "unread"),
            Lane("x", "velocity", 0), Lane("z", "velocity", 2), Node("sum", GpuOp.Add, GpuType.Float, "x", "z"),
            new() { Id = "one", Op = GpuOp.Constant, Type = GpuType.Float3, Value = [1, 2, 3] }, Lane("three", "one", 2),
            Node("turned", GpuOp.Compose, GpuType.Float3, "z", "sum", "three")
        ], new AttributeWrite("write", "Velocity", "turned")));
        Check(!Has(kernel, GpuInstructionOpcode.Component) && !Has(kernel, GpuInstructionOpcode.Normalize) && kernel.Encoded.Instructions.Count == 4,
            "Read, Add, Compose and the store are the whole packet");
        SameStores(kernel);
    }

    private static void KeepsEffects()
    {
        var program = Update([Attribute("age", "Age", GpuType.Float), Node("event", GpuOp.EmitEvent, GpuType.Float, "age"),
            Attribute("life", "Lifetime", GpuType.Float), Attribute("velocity", "Velocity", GpuType.Float3)], new AttributeWrite("write", "Velocity", "velocity"));
        Check(Has(Kernel(program), GpuInstructionOpcode.EmitEvent) && Kernel(program).Encoded.Instructions.Count == 4, "An event stays with what it reads; the unread Lifetime goes");
        // #347: an event's name is its place in the sorted names of the program.
        var named = Kernel(Update([Attribute("age", "Age", GpuType.Float), Node("none", GpuOp.EmitEvent, GpuType.Float, "age"),
            Node("tail", GpuOp.EmitEvent, GpuType.Float, "age") with { Resource = "Tail" }, Node("glitter", GpuOp.EmitEvent, GpuType.Float, "age") with { Resource = "Glitter" },
            Attribute("velocity", "Velocity", GpuType.Float3)], new AttributeWrite("write", "Velocity", "velocity")));
        Check(named.Instructions.Where(instruction => instruction.Opcode == GpuInstructionOpcode.EmitEvent).Select(instruction => instruction.Integer0).Order().SequenceEqual([0u, 1u, 2u]),
            "No name, Glitter and Tail are events 0, 1 and 2");
        var text = GpuDsl.Emit(GpuDsl.Compile("let fired = emitEvent(\"Glitter\", 1.0);", "update", KernelStage.Update)).Text;
        Check(text.Contains("emitEvent(\"Glitter\", ", StringComparison.Ordinal) && GpuDsl.Compile(text, "update", KernelStage.Update).Nodes.Single(node => node.Op == GpuOp.EmitEvent).Resource == "Glitter",
            "The text of an Emit Event holds its name");
    }

    // Many vectors of which one lane is read at the end: whole vectors do not fit, copied lanes do.
    private static void CopiesWhatDoesNotFit()
    {
        var instructions = new List<GpuInstruction>();
        uint Add(GpuInstructionOpcode op, GpuType type, uint a = None, uint b = None, uint aux = 0)
        {
            instructions.Add(new(op, (uint)instructions.Count, a, b, None, None, type, aux, default));
            return (uint)instructions.Count - 1;
        }
        List<GpuInstruction> Many(int count)
        {
            instructions.Clear();
            var lanes = new List<uint>();
            for (var index = 0; index < count; index++) lanes.Add(Add(GpuInstructionOpcode.Component, GpuType.Float, Add(GpuInstructionOpcode.ReadUniform, GpuType.Float4, aux: (uint)index), aux: 1));
            var sum = lanes.Aggregate((left, right) => Add(GpuInstructionOpcode.Add, GpuType.Float, left, right));
            instructions.Add(new(GpuInstructionOpcode.WriteAttribute, None, sum, None, None, None, GpuType.Float, 0, default));
            return [.. instructions];
        }
        var fits = GpuEncodedKernel.Create(Many(120));
        Check(fits.RegisterWords <= GpuEncodedKernel.MaxRegisterWords && fits.Instructions.All(words => (words[0] & 0xffff) != (uint)GpuInstructionOpcode.Component), "120 vectors fit");
        var copied = GpuEncodedKernel.Create(Many(200));
        Check(copied.RegisterWords <= GpuEncodedKernel.MaxRegisterWords && copied.Instructions.Any(words => (words[0] & 0xffff) == (uint)GpuInstructionOpcode.Component),
            $"200 vectors fit with copied lanes ({copied.RegisterWords} words)");
    }

    /// <summary>The packet and the list of values store the same bits, for several made-up particles.</summary>
    private static void SameStores(CompiledRegisterKernel kernel)
    {
        for (var particle = 0u; particle < 8; particle++)
        {
            var values = new Dictionary<uint, uint[]>();
            var expected = new List<(uint, string)>();
            foreach (var item in kernel.Instructions)
            {
                (uint, uint[]) Read(uint register) => ((uint)kernel.Instructions[(int)register].Type, values[register]);
                var inputs = new[] { item.A, item.B, item.C, item.D }.TakeWhile(register => register != None).Select(Read).ToArray();
                if (item.Opcode == GpuInstructionOpcode.WriteAttribute) expected.Add((item.Aux, Text(item.Type, inputs[0].Item2)));
                else values[item.Destination] = item.Opcode == GpuInstructionOpcode.Constant ? Constant(item) : Value((uint)item.Opcode, (uint)item.Type, item.Aux, particle, inputs);
            }
            var registers = new uint[kernel.RegisterWords];
            var stored = new List<(uint, string)>();
            foreach (var words in kernel.Encoded.Instructions)
            {
                uint op = words[0] & 0xffff, type = words[0] >> 16;
                (uint, uint[]) Read(uint operand)
                {
                    var lanes = (int)GpuEncodedKernel.Lanes((GpuType)(operand >> 24 & 15));
                    var at = (int)(operand & 0xffffff);
                    return (operand >> 24 & 15, [.. Enumerable.Range(at, lanes).Select(word => (operand & GpuEncodedKernel.ConstantBit) != 0 ? kernel.Encoded.Constants[word] : registers[word])]);
                }
                var inputs = words[2..6].TakeWhile(operand => operand != None).Select(Read).ToArray();
                if (op == (uint)GpuInstructionOpcode.WriteAttribute) { stored.Add((words[6], Text((GpuType)type, inputs[0].Item2))); continue; }
                var value = Value(op, type, words[6], particle, inputs);
                for (var lane = 0; lane < GpuEncodedKernel.Lanes((GpuType)type); lane++) registers[words[1] + lane] = value[lane];
            }
            Check(expected.Count > 0 && expected.SequenceEqual(stored), $"{kernel.KernelId}: the packet stores what the values say");
        }
    }

    private static uint[] Constant(GpuInstruction item) => GpuOperationRegistry.Float(item.Type)
        ? [.. new[] { item.FloatImmediate.X, item.FloatImmediate.Y, item.FloatImmediate.Z, item.FloatImmediate.W }.Select(BitConverter.SingleToUInt32Bits)] : [item.Integer0, 0, 0, 0];

    private static uint[] Value(uint op, uint type, uint aux, uint particle, (uint, uint[])[] inputs) => op is > 2 and not 18 ? CoreGpu.Pure(op, type, aux, inputs)
        : [.. Enumerable.Range(0, 4).Select(lane => type is >= 4 or 0 ? BitConverter.SingleToUInt32Bits(MathF.Sin(aux * 7 + lane * 3 + particle * 11 + op) * 3) : aux + particle)];

    private static string Text(GpuType type, uint[] words) => string.Join(",", words.Take((int)GpuEncodedKernel.Lanes(type)));

    private static void Check(bool condition, string what)
    {
        if (!condition) throw new InvalidOperationException("GPU packet passes: " + what);
    }
}
