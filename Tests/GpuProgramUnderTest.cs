using LiberaFx.Converter.Gpu;
using LiberaFx.Services.Gpu;
using LiberaFx.ViewModels.Graph;

namespace LiberaFx.Tests;

/// <summary>The program of a GPU Particle in a document, read and changed through <see cref="GpuParticleEditorService"/>.</summary>
internal sealed class GpuProgramUnderTest(GraphWorkspaceViewModel graph, Guid particle)
{
    public GpuEditorState State => GpuParticleEditorService.ReadState(graph.GetNode(particle));
    public IReadOnlyList<GpuDiagnostic> Diagnostics => GpuParticleEditorService.Diagnostics(State);
    public KernelGraph Kernel(KernelStage stage) => State.Program.Kernels.Single(kernel => kernel.Stage == stage);
    public void Edit(GpuEdit edit, params GpuEdit[] more) => GpuParticleEditorService.Apply(graph, particle, [edit, .. more]);

    public CompiledGpuProgram Compile()
    {
        var emission = graph.GetNode(particle).ChildGraph;
        return GpuParticleEditorService.Compile(GpuParticleEditorService.WithEmissionDefaults(GpuKernelGroups.Expand(State, emission), emission));
    }

    public bool TryCompile(out CompiledGpuProgram? compiled)
    {
        try { compiled = Compile(); return true; }
        catch (GpuValidationException) { compiled = null; return false; }
    }
}
