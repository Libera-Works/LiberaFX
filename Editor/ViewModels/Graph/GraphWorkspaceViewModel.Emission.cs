using System.Text.Json;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.Settings;

namespace LiberaFx.ViewModels.Graph;

public sealed partial class GraphWorkspaceViewModel
{
    internal void SetGpuStateAndEmission(GraphNodeViewModel node, JsonElement state, GraphSnapshot child)
    {
        if (!Nodes.Contains(node) || IsReadOnly || node.IsLocked || node.IsParameterLocked(GpuParticleEditorService.ParameterId))
            throw new InvalidOperationException("Select an unlocked GPU Particle.");
        IReadOnlyList<NodeParameterSnapshot> parameters = [.. node.Parameters?.Where(p => p.Id != GpuParticleEditorService.ParameterId) ?? [],
            new(GpuParticleEditorService.ParameterId, "gpuState", state.Clone())];
        child = AppendSynchronizedRenderers(node, node.ChildGraph!,
            GpuRenderGraph.Synchronize(child, GpuParticleEditorService.ReadState(parameters, node.Id), node.Id,
                GpuParticleEditorService.ReadState(node.Parameters, node.Id)));
        ExecuteEdit(new SetEmissionStateCommand(node, node.ChildGraph!, child, node.Parameters, parameters));
    }

    /// <summary>Whether this is the Render Graph of a GPU renderer (or a group in it).</summary>
    public bool IsGpuRenderGraph => _graphPath.Count > 0 && NodeAvailability.PlaceOf(_document._rootSnapshot, _graphPath) == NodePlace.GpuRender;

    /// <summary>#225: the program of the GPU Particle whose Render Graph this is, or null.</summary>
    internal LiberaFx.Converter.Gpu.GpuProgram? RenderedGpuProgram => RenderParticleCustomSchema.Program(_document._rootSnapshot, _graphPath);

    /// <summary>
    /// GPU renderers follow the sprite flow steps of the GPU state. When a state edit adds or
    /// removes a sprite step, its renderer node changes in the same undoable edit.
    /// </summary>
    private bool TrySetGpuParametersWithRenderers(GraphNodeViewModel node, IReadOnlyList<NodeParameterSnapshot> parameters)
    {
        if (!GpuParticleEditorService.IsGpu(node.Definition.Kind) || node.ChildGraph is not { } child) return false;
        var synchronized = GpuRenderGraph.Synchronize(child, GpuParticleEditorService.ReadState(parameters, node.Id), node.Id,
            GpuParticleEditorService.ReadState(node.Parameters, node.Id));
        if (ReferenceEquals(synchronized, child)) return false;
        synchronized = AppendSynchronizedRenderers(node, child, synchronized);
        ExecuteEdit(new SetEmissionStateCommand(node, child, synchronized, node.Parameters, parameters));
        return true;
    }

    private sealed class SetEmissionStateCommand(GraphNodeViewModel node, GraphSnapshot before, GraphSnapshot after,
        IReadOnlyList<NodeParameterSnapshot>? oldParameters, IReadOnlyList<NodeParameterSnapshot> newParameters) : IUndoableCommand
    {
        public string Description => HostTexts.Get("History.GpuParticle", "Edit GPU Particle");
        public void Execute() { node.SetChildGraphValue(after); node.SetParametersValue(newParameters); }
        public void Undo() { node.SetChildGraphValue(before); node.SetParametersValue(oldParameters); }
    }
}
