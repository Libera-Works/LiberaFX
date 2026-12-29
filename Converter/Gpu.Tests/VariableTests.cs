using LiberaFx.Converter.Gpu;

// #359 variables of an Update kernel (docs/design/variables.md). Tests/VariableTests.cs has the same cases for the CPU.
internal static partial class Program
{
    private static GpuProgram VariableProgram(string update, string spawn = "@Lifetime = 100;") => GpuSamples.CreateEmitter() with
    {
        Id = "variables", Kernels = [GpuDsl.Compile(spawn, "spawn", KernelStage.Spawn), GpuDsl.Compile(update, "update", KernelStage.Update)]
    };

    /// <summary>The color of a particle after its birth and each step; the kernel sees Age rise by one.</summary>
    private static List<float[]> VariableSteps(GpuProgram program, int count)
    {
        var lowered = GpuCompiler.Lower(program);
        KernelGraph Kernel(string id) => lowered.Kernels.Single(kernel => kernel.Id == id);
        var state = lowered.Attributes.ToDictionary(item => item.Id, item => new float[ParticleAbi.FloatComponentCount(item.Type)], StringComparer.Ordinal);
        var uniforms = new Dictionary<string, float[]>(StringComparer.Ordinal);
        Evaluate(Kernel("spawn"), state, uniforms);
        var colors = new List<float[]>();
        for (var step = 0; step < count; step++)
        {
            state["Age"] = [step];
            Evaluate(Kernel("update"), state, uniforms);
            colors.Add([.. state["Color"]]);
        }
        return colors;
    }

    private static void VerifyVariables()
    {
        // The initial value, a Set in step 2, and the step that first reads it.
        foreach (var (initial, set, color, first, then) in new[]
        {
            ("1.5", "-2.0", "float4(read(\"kept\"), 0.0, 0.0, 0.0)", new float[] { 1.5f, 0, 0, 0 }, new float[] { -2, 0, 0, 0 }),
            ("float2(1.0, 0.0)", "float2(3.0, 4.0)", "float4(read(\"kept\").x, read(\"kept\").y, 0.0, 0.0)", [1, 0, 0, 0], [3, 4, 0, 0]),
            ("float3(0.0, 0.0, 0.0)", "float3(3.0, 4.0, 5.0)", "float4(read(\"kept\").x, read(\"kept\").y, read(\"kept\").z, 0.0)", [0, 0, 0, 0], [3, 4, 5, 0]),
            ("float4(0.0, 2.0, 0.0, 1.0)", "float4(3.0, 4.0, 5.0, 6.0)", "read(\"kept\")", [0, 2, 0, 1], [3, 4, 5, 6]),
            ("false", "true", "float4(select(read(\"kept\"), 1.0, 0.0), 0.0, 0.0, 0.0)", [0, 0, 0, 0], [1, 0, 0, 0]),
            ("true", "false", "float4(select(read(\"kept\"), 1.0, 0.0), 0.0, 0.0, 0.0)", [1, 0, 0, 0], [0, 0, 0, 0])
        })
        {
            var colors = VariableSteps(VariableProgram($"variable \"kept\" = {initial}; set \"kept\" = {set} when lessthan(1.5, @Age); @Color = {color};"), 5);
            for (var step = 0; step < colors.Count; step++)
                Check(colors[step].SequenceEqual(step < 3 ? first : then), $"{initial}: step {step} has {string.Join(", ", colors[step])}.");
            var constant = VariableProgram($"variable \"kept\" = {initial}; @Color = {color};");
            Check(VariableSteps(constant, 2).All(value => value.SequenceEqual(first)) && GpuCompiler.Compile(constant).Record.NamedNumbers == 0,
                $"{initial}: a variable that nothing sets is a constant without memory.");
        }

        // A Read gives the value from the start of the step: a = b and b = a swap, and without a condition a Set runs in every step.
        const string swap = "variable \"a\" = 1.0; variable \"b\" = 2.0; variable \"count\" = 0.0; set \"a\" = read(\"b\"); set \"b\" = read(\"a\");" +
            " set \"count\" = read(\"count\") + 1.0; @Color = float4(read(\"a\"), read(\"b\"), read(\"count\"), 0.0);";
        var program = VariableProgram(swap);
        var steps = VariableSteps(program, 6);
        for (var step = 0; step < steps.Count; step++)
            Check(steps[step].SequenceEqual(step % 2 == 0 ? [1, 2, step, 0] : [2, 1, (float)step, 0]), $"Swap: step {step} has {string.Join(", ", steps[step])}.");
        Check(GpuCompiler.Compile(program).Record.NamedNumbers == 3, "Three Float variables are three numbers.");
        Check(GpuCompiler.Compile(VariableProgram("variable \"a\" = 1.0; set \"a\" = @Age;")).Record.NamedNumbers == 0, "A variable that nothing reads takes none.");

        // The text of a kernel keeps them.
        var text = GpuDsl.Emit(program.Kernels[1]).Text;
        var again = GpuDsl.Compile(text, "update", KernelStage.Update);
        Check(GpuDsl.Emit(again).Text == text && again.Nodes.Count(node => GpuVariables.Is(node.Op)) == program.Kernels[1].Nodes.Count(node => GpuVariables.Is(node.Op)),
            "Variables read back from the text: " + text);
        Check(VariableSteps(program with { Kernels = [program.Kernels[0], again] }, 6).Zip(steps).All(pair => pair.First.SequenceEqual(pair.Second)), "And do the same.");

        GpuNode Card(string id, GpuOp op, string? name, GpuType type = GpuType.Float, params string[] inputs) => new()
            { Id = id, Op = op, Attribute = name, Type = type, Inputs = [.. inputs], Value = op == GpuOp.Variable ? [.. new double[GpuOperationRegistry.Width(type)]] : [] };
        var kept = Card("kept", GpuOp.Variable, "kept");
        Reject(One(kept, Card("again", GpuOp.Variable, "kept")), "VariableName");
        Reject(One(Card("empty", GpuOp.Variable, " ")), "VariableName");
        Reject(One(kept, Card("none", GpuOp.ReadVariable, null)), "VariableName");
        Reject(One(kept, Card("gone", GpuOp.ReadVariable, "gone")), "UndefinedVariable");
        Reject(One(kept, Card("color", GpuOp.ReadVariable, "kept", GpuType.Float4)), "VariableType");
        Reject(One(kept, Card("one", GpuOp.SetVariable, "kept", GpuType.Float, "", ""), Card("two", GpuOp.SetVariable, "kept", GpuType.Float, "", "")), "VariableSetTwice");
        Reject(One(kept, new GpuNode { Id = "abs", Op = GpuOp.Abs, Type = GpuType.Float, Inputs = ["kept"] }), "VariableOutput");
        Reject(WithWrite(One(kept), "Rotation", "kept"), "VariableOutput");
        Reject(One(kept with { Value = [1, 2] }), "VariableInitial");
        Reject(One(Card("matrix", GpuOp.Variable, "m", GpuType.Matrix)), "TypeMismatch");
        var inSpawn = VariableProgram("@Rotation = 1.0;");
        Reject(inSpawn with { Kernels = [inSpawn.Kernels[0] with { Nodes = [.. inSpawn.Kernels[0].Nodes, kept] }, inSpawn.Kernels[1]] }, "VariableStage");
        DslReject("@Rotation = read(\"gone\");");
        DslReject("variable \"a\" = @Age;");
        DslReject("variable a = 1.0;");
    }
}
