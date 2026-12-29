using System.Buffers.Binary;
using LiberaFx.Converter.Gpu;

// Scalability (#109, docs/design/scalability.md): the GPU op lowers to the qualityTier uniform (slot 22) and
// Selects, so no new opcode reaches the packets; a managed evaluator checks the value per tier, including the
// "not provided" encoding the engines pass (QualityTier constant = tier + 1, 0 reads High).
internal static partial class Program
{
    private static void VerifyScalability()
    {
        var values = new[] { 0.25, 0.5, 1.0, 2.0, 4.0 };
        var update = GpuDsl.Compile("""
            let s = scalability(0.25, 0.5, 1, 2, 4);
            @Rotation = s;
            @Lifetime = qualityTier;
            """, "update", KernelStage.Update);
        var node = update.Nodes.Single(n => n.Op == GpuOp.Scalability);
        Check(node.Type == GpuType.Float && node.Value.SequenceEqual(values), "scalability() parses five literals.");
        Check(update.Nodes.Any(n => n.Op == GpuOp.ReadUniform && n.Uniform == GpuScalabilityLowering.TierUniform), "qualityTier is a uniform.");

        // DSL round trip: the printed form parses back to the same values.
        var printed = GpuDsl.Emit(update).Text;
        Check(printed.Contains("scalability(0.25, 0.5, 1, 2, 4)", StringComparison.Ordinal), $"Scalability prints as scalability(...): {printed}");
        var reparsed = GpuDsl.Compile(printed, "update", KernelStage.Update);
        Check(reparsed.Nodes.Single(n => n.Op == GpuOp.Scalability).Value.SequenceEqual(values), "Printed Scalability parses back.");
        // Negative literals are allowed; anything that is not five number literals is rejected.
        Check(GpuDsl.Compile("@Rotation = scalability(-1, 0, 1, 2, 3);", "k", KernelStage.Update).Nodes
            .Single(n => n.Op == GpuOp.Scalability).Value[0] == -1, "Negative tier values parse.");
        DslReject("@Rotation = scalability(1, 2, 3, 4);");
        DslReject("@Rotation = scalability(1, 2, 3, 4, @Age);");

        // Packets: lowered to existing opcodes, the tier read is uniform slot 22.
        var program = GpuSamples.CreateEmitter() with { Id = "scalability", Kernels = [GpuSamples.CreateEmitter().Kernels[0], update] };
        var compiled = GpuCompiler.Compile(program);
        var kernel = compiled.RegisterKernels.Single(k => k.Stage == KernelStage.Update);
        Check(kernel.Instructions.All(i => (uint)i.Opcode < 60u), "Scalability leaves only existing opcodes.");
        Check(kernel.Instructions.Count(i => i.Opcode == GpuInstructionOpcode.ReadUniform && i.Aux == (uint)GpuUniformSlot.QualityTier) == 1,
            "Scalability and qualityTier share one read of uniform 22.");
        var bytes = kernel.SerializeLittleEndian();
        Check(BinaryPrimitives.ReadUInt32LittleEndian(bytes.AsSpan(28, 4)) == kernel.Encoded.Constants.Count &&
            BinaryPrimitives.ReadUInt32LittleEndian(bytes.AsSpan(8, 4)) == 32, "#225 header: 32-byte instructions and the constant pool size.");

        // Values per tier through the lowered graph; the engines' 0 = not provided reads High.
        var lowered = GpuScalabilityLowering.Lower(program).Kernels.Single(k => k.Id == "update");
        Check(!lowered.Nodes.Any(n => n.Op == GpuOp.Scalability), "Scalability is lowered.");
        for (var constant = 0u; constant <= 6u; constant++)
        {
            // The interpreter's read of slot 22 (GpuParticle.lsl): 0 -> 2, otherwise min(constant - 1, 4).
            var tier = constant == 0 ? GpuScalabilityLowering.DefaultTier : (int)Math.Min(constant - 1, 4);
            var outputs = EvaluateTier(lowered, tier);
            Check(outputs["Rotation"] == (float)values[tier], $"QualityTier constant {constant} selects tier {tier} ({outputs["Rotation"]}).");
            Check(outputs["Lifetime"] == tier, $"qualityTier reads {tier}.");
            Check(GpuScalabilityLowering.Select(values, tier) == values[tier], "Select matches the lowered graph.");
        }

        // Equal values fold to one constant; no tier read is emitted.
        var flat = GpuDsl.Compile("@Rotation = scalability(3, 3, 3, 3, 3);", "update", KernelStage.Update);
        var flatKernel = GpuCompiler.Compile(program with { Kernels = [program.Kernels[0], flat] }).RegisterKernels.Single(k => k.Stage == KernelStage.Update);
        Check(!flatKernel.Instructions.Any(i => i.Opcode == GpuInstructionOpcode.ReadUniform), "Equal tier values need no tier read.");

        // Validation: five finite values, Spawn and Update only.
        Reject(One(new GpuNode { Id = "s", Op = GpuOp.Scalability, Type = GpuType.Float, Value = [1, 2, 3] }), "ScalabilityValues");
        Reject(One(new GpuNode { Id = "s", Op = GpuOp.Scalability, Type = GpuType.Float3, Value = [1, 2, 3, 4, 5] }), "TypeMismatch");
        var render = One(new GpuNode { Id = "s", Op = GpuOp.Scalability, Type = GpuType.Float, Value = [1, 2, 3, 4, 5] });
        render = render with { Kernels = [render.Kernels[0] with { Stage = KernelStage.Render }] };
        Check(GpuCompiler.Validate(render).Any(d => d.Code == "ScalabilityStage"), "Scalability is rejected in simulation render kernels.");
        // GPU Render Graphs: the render kernel lowers Scalability to the render-graph qualityTier (slot 22, same encoding).
        var renderKernel = render.Kernels[0] with { Writes = [new("w", "output:0", "s")] };
        var renderCompiled = GpuRenderKernel.Compile(renderKernel, GpuParticleRecord.Fixed);
        Check(renderCompiled.Instructions.Count(i => i.Opcode == GpuInstructionOpcode.ReadUniform && i.Aux == (uint)GpuUniformSlot.QualityTier) == 1 &&
            renderCompiled.Instructions.All(i => (uint)i.Opcode < 60u), "A GPU Render Graph reads the tier from render uniform 22.");
        var renderLowered = GpuScalabilityLowering.LowerKernel(renderKernel);
        for (var tier = 0; tier < 5; tier++)
            Check(EvaluateTier(renderLowered, tier)["output:0"] == tier + 1, $"The render kernel selects tier {tier}.");
        try
        {
            GpuRenderKernel.Compile(renderKernel, GpuParticleRecord.Fixed, topology: true);
            throw new InvalidOperationException("A Custom Topology rule took Scalability.");
        }
        catch (GpuValidationException) { }
        try
        {
            GpuRenderKernel.Compile(renderKernel with { Nodes = [new GpuNode { Id = "s", Op = GpuOp.Scalability, Type = GpuType.Float, Value = [1, 2] }] },
                GpuParticleRecord.Fixed);
            throw new InvalidOperationException("A render kernel took a Scalability with two values.");
        }
        catch (GpuValidationException) { }
        Check(GpuOperationRegistry.Operations[GpuOp.Scalability] is { MinInputs: 0, MaxInputs: 0, DisplayName: "Scalability" }, "Scalability is a palette op with no inputs.");
    }

    private static Dictionary<string, float> EvaluateTier(KernelGraph kernel, int tier)
    {
        var values = new Dictionary<string, float>(StringComparer.Ordinal);
        var nodes = kernel.Nodes.ToDictionary(node => node.Id, StringComparer.Ordinal);
        float Value(string id)
        {
            if (values.TryGetValue(id, out var cached)) return cached;
            var node = nodes[id];
            var inputs = node.Inputs.Select(Value).ToArray();
            var result = node.Op switch
            {
                GpuOp.Constant => (float)node.Value[0],
                GpuOp.ReadUniform when node.Uniform == GpuScalabilityLowering.TierUniform => tier,
                GpuOp.LessThan => inputs[0] < inputs[1] ? 1f : 0f,
                GpuOp.Select => inputs[0] != 0 ? inputs[1] : inputs[2],
                _ => throw new InvalidOperationException($"The tier evaluator does not run {node.Op}.")
            };
            values[id] = result;
            return result;
        }
        return kernel.Writes.ToDictionary(write => write.Attribute, write => Value(write.Value), StringComparer.Ordinal);
    }
}
