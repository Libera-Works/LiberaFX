using LiberaFx.Converter.Gpu;

/// <summary>#290 Finish State on the GPU (docs/design/game-api.md §6): three Float uniforms with slots 64 to 66.</summary>
internal static partial class Program
{
    private static void VerifyFinishUniforms()
    {
        uint[] slots = [(uint)GpuUniformSlot.IsFinishing, (uint)GpuUniformSlot.TimeSinceFinish, (uint)GpuUniformSlot.FinishProgress];
        Check(slots is [64, 65, 66] && GpuFinishUniforms.Ports.All(item => ParticleAbi.Uniforms[item.Uniform] == GpuType.Float), "The slots and types are fixed.");
        static IEnumerable<uint> Read(IEnumerable<LiberaFx.Converter.Ir.IrInstruction> code) =>
            code.Where(item => item.Opcode == GpuInstructionOpcode.ReadUniform).Select(item => item.Aux).Where(aux => aux >= 64).Order();
        var program = GpuSamples.CreateEmitter() with
        {
            Kernels = [GpuDsl.Compile("@Rotation = isFinishing;", "spawn", KernelStage.Spawn),
                GpuDsl.Compile("@Color = float4(isFinishing, timeSinceFinish, finishProgress, 1);", "update", KernelStage.Update)]
        };
        var compiled = GpuCompiler.Compile(program);
        Check(Read(compiled.RegisterKernels.Single(kernel => kernel.Stage == KernelStage.Spawn).Instructions).SequenceEqual([64u]), "Spawn reads Is Finishing.");
        Check(Read(compiled.RegisterKernels.Single(kernel => kernel.Stage == KernelStage.Update).Instructions).SequenceEqual(slots), "Update reads all three.");

        var render = new KernelGraph
        {
            Id = "render", Stage = KernelStage.Render, Writes = [new("w", "output:0", "p")],
            Nodes = [new GpuNode { Id = "p", Op = GpuOp.ReadUniform, Type = GpuType.Float, Uniform = GpuFinishUniforms.Progress }]
        };
        Check(Read(GpuRenderKernel.Compile(render, GpuParticleRecord.Fixed).Instructions).SequenceEqual([66u]), "A Render Graph reads Progress.");
        try
        {
            GpuRenderKernel.Compile(render, GpuParticleRecord.Fixed, topology: true);
            throw new InvalidOperationException("A Custom Topology rule took Finish State.");
        }
        catch (GpuValidationException) { }
    }
}
