using LiberaFx.Converter.Gpu;

// Particle Goal (#99, docs/design/particle-goal.md): Spring, Arrive and Arrive Progress lower to existing math,
// and a declared Home records the Spawn position. A small managed evaluator runs the lowered kernels with the GPU
// interpreter's values from Core (CoreGpu, #291) to check the motion numerically.
internal static partial class Program
{
    private static void VerifyGoals()
    {
        var attributes = ParticleAbi.Attributes.Concat([
            new AttributeDeclaration(GpuGoalLowering.HomeAttribute, GpuType.Float3),
            new AttributeDeclaration(GpuGoalLowering.TargetAttribute, GpuType.Float3)]).ToList();
        var options = new DslLoweringOptions { AttributeDeclarations = attributes };
        var spawn = GpuDsl.Compile("""
            @Position = emitterPosition + float3(2, 0, 0);
            @Velocity = float3(0, 0, 0);
            @Lifetime = 100;
            @Target = float3(1, 2, -3);
            """, "spawn", KernelStage.Spawn, options: options);
        var update = GpuDsl.Compile("""
            let a = spring(@Position, @Velocity, @Home, 30, 1);
            @Velocity += a * dt;
            @Position += @Velocity * dt;
            """, "update", KernelStage.Update, options: options);
        var program = GpuSamples.CreateEmitter() with { Id = "goal", Attributes = attributes, Kernels = [spawn, update] };
        var compiled = GpuCompiler.Compile(program);
        foreach (var kernel in compiled.RegisterKernels)
            Check(kernel.Instructions.All(instruction => (uint)instruction.Opcode < 60u), "Goal ops leave only existing opcodes.");
        Check(compiled.CustomFloatStride == 6, "Home and Target are six custom floats.");

        var lowered = GpuGoalLowering.Lower(program);
        var spawnKernel = lowered.Kernels.Single(kernel => kernel.Id == "spawn");
        var homeWrite = spawnKernel.Writes.Single(write => write.Attribute == GpuGoalLowering.HomeAttribute);
        Check(homeWrite.Value == spawnKernel.Writes.Single(write => write.Attribute == "Position").Value, "Home records the Spawn position.");
        Check(!lowered.Kernels.SelectMany(kernel => kernel.Nodes).Any(node => GpuGoalLowering.IsGoalOp(node.Op)), "Goal ops are lowered.");

        // An explicit Home write is kept.
        var explicitHome = GpuDsl.Compile("@Home = float3(0, 5, 0);", "spawn", KernelStage.Spawn, options: options);
        var kept = GpuGoalLowering.Lower(program with { Kernels = [explicitHome, update] });
        Check(kept.Kernels.Single(kernel => kernel.Id == "spawn").Writes.Count(write => write.Attribute == GpuGoalLowering.HomeAttribute) == 1,
            "A Spawn that writes Home keeps its own value.");

        // Spawn then 6 s of critically damped spring at 60 Hz: it settles home without overshoot.
        var state = new Dictionary<string, float[]>(StringComparer.Ordinal);
        foreach (var attribute in attributes) state[attribute.Id] = new float[attribute.Type switch { GpuType.Float2 => 2, GpuType.Float3 => 3, GpuType.Float4 => 4, _ => 1 }];
        var uniforms = new Dictionary<string, float[]>(StringComparer.Ordinal)
        {
            ["deltaTime"] = [1f / 60], ["time"] = [0], ["emitterPosition"] = [0, 0, 0]
        };
        Evaluate(spawnKernel, state, uniforms);
        Check(state["Home"].SequenceEqual(new[] { 2f, 0, 0 }) && state["Target"].SequenceEqual(new[] { 1f, 2, -3 }), "Spawn writes Home and Target.");
        var updateKernel = lowered.Kernels.Single(kernel => kernel.Id == "update");
        state["Velocity"] = [0, 4, 0];
        var lowest = float.MaxValue;
        for (var step = 0; step < 360; step++)
        {
            Evaluate(updateKernel, state, uniforms);
            lowest = Math.Min(lowest, state["Position"][1]);
        }
        Check(lowest > -1e-4f, $"A ratio of 1 does not overshoot home (lowest y {lowest}).");
        Check(Math.Abs(state["Position"][0] - 2) < 1e-3f && Math.Abs(state["Position"][1]) < 1e-3f, "The spring settles home.");

        // A stiff spring stays stable at a large step.
        state["Position"] = [12, 0, 0]; state["Velocity"] = [0, 0, 0];
        var stiff = Lower("""
            let a = spring(@Position, @Velocity, @Home, 100000, 0.2);
            @Velocity += a * dt;
            @Position += @Velocity * dt;
            """, options);
        uniforms["deltaTime"] = [0.1f];
        for (var step = 0; step < 200; step++) Evaluate(stiff, state, uniforms);
        Check(state["Position"].All(float.IsFinite) && Math.Abs(state["Position"][0] - 2) < 1e-2f, "A stiff spring stays stable at 10 Hz.");

        // Arrive lands exactly at the arrival time; Progress is eased.
        var arrive = Lower("""
            @Position = arrive(@Home, @Target, @Age, 2, 0);
            @Color = float4(1, 1, 1, arriveProgress(@Age, 2, 9));
            """, options);
        foreach (var (age, expected) in new[] { (0f, 0f), (1f, 0.5f), (2f, 1f), (3f, 1f) })
        {
            state["Age"] = [age];
            Evaluate(arrive, state, uniforms);
            for (var axis = 0; axis < 3; axis++)
            {
                var want = state["Home"][axis] + (state["Target"][axis] - state["Home"][axis]) * expected;
                Check(Math.Abs(state["Position"][axis] - want) < 1e-5f, $"Arrive at age {age}, axis {axis}.");
            }
            Check(Math.Abs(state["Color"][3] - CoreGpu.Scalar(GpuOp.Ease, age / 2, 9)) < 1e-5f, $"Arrive Progress at age {age} is eased.");
        }
        // A zero arrival time arrives at once instead of dividing by zero.
        var instant = Lower("@Position = arrive(@Home, @Target, @Age, 0, 0);", options);
        state["Age"] = [0];
        Evaluate(instant, state, uniforms);
        Check(Math.Abs(state["Position"][2] - -3) < 1e-5f, "A zero arrival time is already there.");
    }

    private static KernelGraph Lower(string text, DslLoweringOptions options) =>
        GpuGoalLowering.Lower(GpuSamples.CreateEmitter() with
        {
            Attributes = options.AttributeDeclarations!.ToList(),
            Kernels = [GpuDsl.Compile(text, "k", KernelStage.Update, options: options)],
            Flow = [new() { Id = "f", Kind = FlowKind.Update, Kernel = "k" }]
        }).Kernels[0];

    /// <summary>Evaluates a lowered kernel for one particle with the reference math; stores happen last.</summary>
    private static void Evaluate(KernelGraph kernel, Dictionary<string, float[]> state, Dictionary<string, float[]> uniforms)
    {
        var values = new Dictionary<string, float[]>(StringComparer.Ordinal);
        var nodes = kernel.Nodes.ToDictionary(node => node.Id, StringComparer.Ordinal);
        float[] Value(string id)
        {
            if (values.TryGetValue(id, out var cached)) return cached;
            var node = nodes[id];
            var inputs = node.Inputs.Select(Value).ToArray();
            var width = node.Type switch { GpuType.Float2 => 2, GpuType.Float3 => 3, GpuType.Float4 => 4, _ => 1 };
            float Lane(int input, int lane) => inputs[input].Length == 1 ? inputs[input][0] : inputs[input][lane];
            float[] Map(Func<int, float> lane) => Enumerable.Range(0, width).Select(lane).ToArray();
            var result = node.Op switch
            {
                GpuOp.Constant => node.Value.Select(value => (float)value).ToArray(),
                GpuOp.ReadAttribute => state[node.Attribute!].ToArray(),
                GpuOp.ReadUniform => uniforms[node.Uniform!].ToArray(),
                GpuOp.Add => Map(lane => Lane(0, lane) + Lane(1, lane)),
                GpuOp.Sub => Map(lane => Lane(0, lane) - Lane(1, lane)),
                GpuOp.Mul => Map(lane => Lane(0, lane) * Lane(1, lane)),
                GpuOp.Div => Map(lane => Lane(1, lane) == 0 ? 0 : Lane(0, lane) / Lane(1, lane)),
                GpuOp.Max => Map(lane => Math.Max(Lane(0, lane), Lane(1, lane))),
                GpuOp.LessThan => Map(lane => Lane(0, lane) < Lane(1, lane) ? 1 : 0),
                GpuOp.Select => Map(lane => inputs[0][0] != 0 ? Lane(1, lane) : Lane(2, lane)),
                GpuOp.Sqrt => Map(lane => CoreGpu.Scalar(GpuOp.Sqrt, Lane(0, lane))),
                GpuOp.Saturate => Map(lane => CoreGpu.Scalar(GpuOp.Saturate, Lane(0, lane))),
                GpuOp.Ease => Map(lane => CoreGpu.Scalar(GpuOp.Ease, Lane(0, lane), Lane(1, lane))),
                GpuOp.Lerp => Map(lane => CoreGpu.Scalar(GpuOp.Lerp, Lane(0, lane), Lane(1, lane), Lane(2, lane))),
                GpuOp.Compose => inputs.SelectMany(input => input).ToArray(),
                GpuOp.Component => [inputs[0][node.ComponentIndex!.Value]],
                _ => throw new InvalidOperationException($"The goal evaluator does not run {node.Op}.")
            };
            values[id] = result;
            return result;
        }
        var stores = kernel.Writes.Select(write => (write.Attribute, Value: Value(write.Value))).ToArray();
        foreach (var (attribute, value) in stores) state[attribute] = value;
    }
}
