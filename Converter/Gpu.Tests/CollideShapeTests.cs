using LiberaFx.Converter.Gpu;

// Collide Shape (#167, docs/design/collide-shapes.md): the GPU authoring op lowers to existing math, compiles to
// existing opcodes, round-trips through the DSL, and gives the same results as the CPU Collide Plane / Sphere /
// Box nodes (the cases of Core/tests/Collision/CollideNodeTests.cpp), run with a small managed evaluator.
internal static partial class Program
{
    private static void VerifyCollideShapes()
    {
        // Ground at y = 0: a falling, sliding particle lands on it, bounces at half speed and keeps 80 % of its slide.
        Collide("plane:position", (3, -0.02f, 1), (1, -2, 0), (0.05f, 0.5f, 0.2f), (0, 0, 0), (0, 2, 0), [3, 0.05f, 1]);
        Collide("plane:velocity", (3, -0.02f, 1), (1, -2, 0), (0.05f, 0.5f, 0.2f), (0, 0, 0), (0, 2, 0), [0.8f, 1, 0]);
        Collide("plane:hit", (3, -0.02f, 1), (1, -2, 0), (0.05f, 0.5f, 0.2f), (0, 0, 0), (0, 2, 0), [1]);
        Collide("plane:hit", (3, 1, 1), (1, -2, 0), (0.05f, 0.5f, 0.2f), (0, 0, 0), (0, 2, 0), [0]);
        Collide("plane:velocity", (3, 0.01f, 1), (0, 3, 0), (0.05f, 0.5f, 0.2f), (0, 0, 0), (0, 2, 0), [0, 3, 0]);
        Collide("plane:velocity", (3, -0.02f, 1), (1, -2, 0), (0.05f, 0, 1), (0, 0, 0), (0, 2, 0), [0, 0, 0]);
        Collide("plane:position", (0, -1, 0), (0, -1, 0), (-1, 0, 0), (0, 0, 0), (0, 0, 0), [0, 0, 0]);
        // Ball and container.
        Collide("sphere:position", (0.9f, 0, 0), (-1, 0, 0), (0.1f, 1, 0), (0, 0, 0), (1, 0, 0), [1.1f, 0, 0]);
        Collide("sphere:velocity", (0.9f, 0, 0), (-1, 0, 0), (0.1f, 1, 0), (0, 0, 0), (1, 0, 0), [1, 0, 0]);
        Collide("sphere inside:position", (0, 1.98f, 0), (0, 3, 0), (0.1f, 1, 0), (0, 0, 0), (2, 0, 0), [0, 1.9f, 0]);
        Collide("sphere inside:velocity", (0, 1.98f, 0), (0, 3, 0), (0.1f, 1, 0), (0, 0, 0), (2, 0, 0), [0, -3, 0]);
        Collide("sphere inside:hit", (0.5f, 0, 0), (0, 3, 0), (0.1f, 1, 0), (0, 0, 0), (2, 0, 0), [0]);
        // Box: landing on the top, leaving through the nearest face, a corner, a room and an escaped particle.
        Collide("box:position", (0.2f, 0.52f, 0), (0, -1, 0), (0.05f, 0, 0), (0, 0, 0), (1, 0.5f, 2), [0.2f, 0.55f, 0]);
        Collide("box:position", (0.9f, 0, 0), (-1, 0, 0), (0.05f, 1, 0), (0, 0, 0), (1, 0.5f, 2), [1.05f, 0, 0]);
        Collide("box:velocity", (0.9f, 0, 0), (-1, 0, 0), (0.05f, 1, 0), (0, 0, 0), (1, 0.5f, 2), [1, 0, 0]);
        var corner = 1 + 0.05f / MathF.Sqrt(2);
        Collide("box:position", (1.02f, 0.52f, 0), (0, 0, 0), (0.05f, 0, 0), (0, 0, 0), (1, 0.5f, 2), [corner, corner - 0.5f, 0]);
        Collide("box inside:position", (0, 0.49f, 0), (0.5f, 2, 0), (0.05f, 1, 0), (0, 0, 0), (1, 0.5f, 2), [0, 0.45f, 0]);
        Collide("box inside:velocity", (0, 0.49f, 0), (0.5f, 2, 0), (0.05f, 1, 0), (0, 0, 0), (1, 0.5f, 2), [0.5f, -2, 0]);
        Collide("box inside:position", (0, 0.8f, 0), (0, 2, 0), (0.05f, 1, 0), (0, 0, 0), (1, 0.5f, 2), [0, 0.45f, 0]);

        // A whole Update kernel: compiles to existing opcodes; the DSL round-trips; bad shapes are diagnosed.
        var update = GpuDsl.Compile("""
            let next = @Position + @Velocity * dt;
            let settings = float3(0.05, 0.5, 0.2);
            @Velocity = collideShape("plane:velocity", next, @Velocity, settings, float3(0, 0, 0), float3(0, 1, 0));
            @Position = collideShape("plane:position", next, @Velocity, settings, float3(0, 0, 0), float3(0, 1, 0));
            @Color.a = 1 - collideShape("box inside:hit", next, @Velocity, settings, float3(0, 0, 0), float3(5, 5, 5));
            """, "update", KernelStage.Update);
        var program = GpuSamples.CreateEmitter() with { Id = "collideShape", Kernels = [GpuSamples.CreateCurlCloud(64).Kernels[0], update] };
        var compiled = GpuCompiler.Compile(program);
        foreach (var kernel in compiled.RegisterKernels)
            Check(kernel.Instructions.All(instruction => (uint)instruction.Opcode < 60u), "Collide Shape leaves only existing opcodes.");
        // Each Collide Shape lowers to the same constants and sub-expressions; identical instructions share one
        // register, so a few shapes stay well inside the runtime's 128 registers (kLbGpuMaxRegisters).
        var updateKernel = compiled.RegisterKernels.Single(kernel => kernel.Stage == KernelStage.Update);
        var values = updateKernel.Instructions.Where(instruction => instruction.Destination != CompiledRegisterKernel.MissingRegister).ToList();
        Check(values.Select((instruction, index) => instruction.Destination == index).All(ok => ok) && values.Count == updateKernel.RegisterCount,
            "Register kernels number their registers densely.");
        Check(values.Select(instruction => (instruction.Opcode, instruction.A, instruction.B, instruction.C, instruction.D, instruction.Type,
            instruction.Aux, instruction.FloatImmediate, instruction.Integer0)).Distinct().Count() == values.Count,
            "Identical instructions share one register.");
        Check(updateKernel.RegisterCount <= 128, $"Three Collide Shapes fit in 128 registers ({updateKernel.RegisterCount}).");
        var text = GpuDsl.Emit(update).Text;
        Check(text.Contains("collideShape(\"plane:velocity\"", StringComparison.Ordinal) && text.Contains("collideShape(\"box inside:hit\"", StringComparison.Ordinal),
            "Collide Shape is written back as DSL.");
        var bad = update with { Nodes = update.Nodes.Select(node => node.Op == GpuOp.CollideShape ? node with { Value = [0, 1] } : node).ToList() };
        Check(GpuCompiler.Validate(program with { Kernels = [program.Kernels[0], bad] }).Any(d => d.Code == "CollideShape"), "Inside a plane is rejected.");
        Check(GpuCollideLowering.TryParse("box inside:velocity", out var shape, out var inside, out var selector) && shape == 2 && inside && selector == 1,
            "Shape text parses.");
        Check(!GpuCollideLowering.TryParse("plane inside:hit", out _, out _, out _) && !GpuCollideLowering.TryParse("cone:hit", out _, out _, out _),
            "Unknown shapes are rejected.");
        VerifyRadiusFromSize();
    }

    // #208: with a size factor the radius is min(Size.x, Size.y) × factor / 2 of the size the kernel writes.
    private static void VerifyRadiusFromSize()
    {
        static KernelGraph Kernel(string text) => GpuDsl.Compile(text, "update", KernelStage.Update);
        static GpuProgram Program(KernelGraph kernel) => GpuSamples.CreateEmitter() with { Kernels = [GpuSamples.CreateEmitter().Kernels[0], kernel] };
        static float[] Position(KernelGraph kernel) => EvaluateCollide(kernel, kernel.Writes.Single(write => write.Attribute == "Position").Value);
        static KernelGraph Lower(KernelGraph kernel) => GpuCollideLowering.Lower(GpuCollideRadius.Lower(Program(kernel))).Kernels[1];
        const string Fall = "float3(1, -1, 0), float3(0, -1, 0), float3(9, 0, 0), float3(0, 0, 0), float3(0, 1, 0)";
        void Rests(string option, string size, float height)
        {
            var kernel = Kernel($"@Position = collideShape(\"plane:position{option}\", {Fall}); @Size = {size};");
            Check(MathF.Abs(Position(Lower(kernel))[1] - height) < 1e-6f, $"Size {size}{option} rests at {height}, not at {Position(Lower(kernel))[1]}.");
            Check(GpuDsl.Emit(kernel).Text.Contains("plane:position" + option + "\"", StringComparison.Ordinal), "The size factor is written back as DSL.");
            GpuCompiler.Compile(Program(kernel));
        }
        Rests("", "float2(0.4, 0.2)", 9);
        Rests(":size", "float2(0.4, 0.2)", 0.1f);
        Rests(":size", "float2(0.1, 0.2)", 0.05f);
        Rests(":size 1.5", "float2(0.4, 0.2)", 0.15f);
        Rests(":size", "float2(0, 0.2)", 0);
        // The size a kernel does not write, or that depends on the collision, is the size before the step.
        foreach (var text in new[] { "", "@Size = @Size * (1 - collideShape(\"plane:hit:size\", " + Fall + "));" })
        {
            var lowered = GpuCollideRadius.Lower(Program(Kernel($"@Position = collideShape(\"plane:position:size\", {Fall}); " + text))).Kernels[1];
            Check(lowered.Nodes.Any(node => node is { Op: GpuOp.ReadAttribute, Attribute: "Size" }) && lowered.Nodes.All(node => node.RadiusFromSize is null),
                "Without a size of its own the radius reads the particle's Size.");
            GpuCompiler.Compile(Program(Kernel($"@Position = collideShape(\"plane:position:size\", {Fall}); " + text)));
        }
        // Collide on a Field takes the same option; its settings keep bounce and friction.
        var scene = Kernel("@Position = collide(\"Ground:position:size 2\", @Position, @Velocity, float3(9, 0.5, 0.1)); @Size = float2(0.3, 0.2);");
        var collide = GpuCollideRadius.Lower(scene);
        var settings = EvaluateCollide(collide, collide.Nodes.Single(node => node.Op == GpuOp.SceneCollide).Inputs[2]);
        Check(settings.Zip([0.2f, 0.5f, 0.1f]).All(pair => MathF.Abs(pair.First - pair.Second) < 1e-6f), "Collide on a Field: (radius from the size, bounce, friction).");
        Check(GpuDsl.Emit(scene).Text.Contains("Ground:position:size 2\"", StringComparison.Ordinal), "Collide writes its size factor back.");
        // A card as it is placed: no input has a wire yet, and the bounce and the friction are the numbers on the card.
        foreach (var wired in new[] { Kernel($"@Position = collideShape(\"plane:position:size\", {Fall});"), scene }.Select(kernel => kernel.Nodes.Single(node => node.RadiusFromSize is not null)))
        {
            var op = wired.Op;
            var card = wired with { Id = "card", Inputs = [.. wired.Inputs.Select(_ => "")], InputDefaults = [.. wired.Inputs.Select((_, input) => input == 2 ? new List<double> { 9, 0.5, 0.25 } : [])] };
            var placed = Program(new KernelGraph { Id = "update", Stage = KernelStage.Update, Nodes = [card], Writes = [new("position", "Position", "card")] });
            var unwired = GpuCollideRadius.Lower(placed).Kernels[1];
            var parts = unwired.Nodes.Single(node => node.Id == "card").Inputs[2];
            Check(unwired.Nodes.All(node => node.Inputs.All(input => input != "")) && Enumerable.Range(1, 2).All(lane =>
                EvaluateCollide(unwired, unwired.Nodes.Single(node => node.Id == parts).Inputs[lane])[0] == (lane == 1 ? 0.5f : 0.25f)), $"An unwired {op} keeps the numbers on the card.");
            if (op == GpuOp.CollideShape) GpuCompiler.Compile(placed); // Collide needs a Field graph
        }
        // Off is absent: the program and its JSON are what they were. Other operators may not have it.
        var plain = Program(Kernel($"@Position = collideShape(\"plane:position\", {Fall});"));
        Check(ReferenceEquals(GpuCollideRadius.Lower(plain), plain) && !GpuCompiler.Serialize(plain).Contains("adiusFromSize", StringComparison.Ordinal),
            "Without the option nothing changes.");
        var sized = Program(Kernel($"@Position = collideShape(\"plane:position:size 1.5\", {Fall});"));
        Check(GpuCompiler.Serialize(GpuCompiler.Parse(GpuCompiler.Serialize(sized))) == GpuCompiler.Serialize(sized), "The option survives JSON.");
        var wrong = plain with { Kernels = [plain.Kernels[0], plain.Kernels[1] with { Nodes = plain.Kernels[1].Nodes.Select(node =>
            node.Op == GpuOp.Constant ? node with { RadiusFromSize = 1 } : node).ToList() }] };
        Check(GpuCompiler.Validate(wrong).Any(d => d.Code == "Payload"), "Only the Collide operators take a radius from the size.");
        Check(GpuCollideRadius.TakeSuffix("Ground:size", out var none) == "Ground:size" && none is null, "An output is not taken for the option.");
    }

    private static void Collide(string shape, (float, float, float) position, (float, float, float) velocity, (float, float, float) settings,
        (float, float, float) center, (float, float, float) size, float[] expected)
    {
        static string Vector((float X, float Y, float Z) v) =>
            FormattableString.Invariant($"float3({v.X:R}, {v.Y:R}, {v.Z:R})");
        var kernel = GpuDsl.Compile($"let r = collideShape(\"{shape}\", {Vector(position)}, {Vector(velocity)}, " +
            $"{Vector(settings)}, {Vector(center)}, {Vector(size)}); @{(expected.Length == 1 ? "Age" : "Position")} = r;", "k", KernelStage.Update);
        var lowered = GpuCollideLowering.Lower(GpuSamples.CreateEmitter() with { Kernels = [kernel] }).Kernels[0];
        Check(lowered.Nodes.All(node => node.Op != GpuOp.CollideShape), "Collide Shape is lowered.");
        var write = lowered.Writes.Single(item => item.Attribute == (expected.Length == 1 ? "Age" : "Position"));
        var actual = EvaluateCollide(lowered, write.Value);
        Check(actual.Length == expected.Length && actual.Zip(expected).All(pair => MathF.Abs(pair.First - pair.Second) < 1e-5f),
            $"{shape}: expected ({string.Join(", ", expected)}), got ({string.Join(", ", actual)}).");
    }

    /// <summary>Evaluates one node of a lowered kernel with constant inputs (the ops Collide Shape lowers to).</summary>
    private static float[] EvaluateCollide(KernelGraph kernel, string id)
    {
        var nodes = kernel.Nodes.ToDictionary(node => node.Id, StringComparer.Ordinal);
        var values = new Dictionary<string, float[]>(StringComparer.Ordinal);
        float[] Value(string key)
        {
            if (values.TryGetValue(key, out var cached)) return cached;
            var node = nodes[key];
            var inputs = node.Inputs.Select(Value).ToArray();
            var width = node.Type switch { GpuType.Float2 => 2, GpuType.Float3 => 3, GpuType.Float4 => 4, _ => 1 };
            float Lane(int input, int lane) => inputs[input].Length == 1 ? inputs[input][0] : inputs[input][lane];
            float[] Map(Func<int, float> lane) => Enumerable.Range(0, width).Select(lane).ToArray();
            float Dot() => Enumerable.Range(0, 3).Sum(lane => inputs[0][lane] * inputs[1][lane]);
            var result = node.Op switch
            {
                GpuOp.Constant => node.Value.Select(value => (float)value).ToArray(),
                GpuOp.Add => Map(lane => Lane(0, lane) + Lane(1, lane)),
                GpuOp.Sub => Map(lane => Lane(0, lane) - Lane(1, lane)),
                GpuOp.Mul => Map(lane => Lane(0, lane) * Lane(1, lane)),
                GpuOp.Div => Map(lane => Lane(1, lane) == 0 ? 0 : Lane(0, lane) / Lane(1, lane)),
                GpuOp.Max => Map(lane => MathF.Max(Lane(0, lane), Lane(1, lane))),
                GpuOp.Min => Map(lane => MathF.Min(Lane(0, lane), Lane(1, lane))),
                GpuOp.Abs => Map(lane => MathF.Abs(Lane(0, lane))),
                GpuOp.LessThan => [Lane(0, 0) < Lane(1, 0) ? 1 : 0],
                GpuOp.Select => Map(lane => inputs[0][0] != 0 ? Lane(1, lane) : Lane(2, lane)),
                GpuOp.Saturate => Map(lane => Math.Clamp(Lane(0, lane), 0, 1)),
                GpuOp.Dot => [Dot()],
                GpuOp.Length => [MathF.Sqrt(inputs[0].Take(3).Sum(v => v * v))],
                GpuOp.Compose => inputs.SelectMany(input => input).ToArray(),
                GpuOp.Component => [inputs[0][node.ComponentIndex!.Value]],
                _ => throw new InvalidOperationException($"The collide evaluator does not run {node.Op}.")
            };
            values[key] = result;
            return result;
        }
        return Value(id);
    }
}
