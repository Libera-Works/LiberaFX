using System.Text.Json;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Gpu;

namespace LiberaFx.ViewModels.Graph;

public sealed partial class GraphWorkspaceViewModel
{
    internal void SetGpuStateAndEmission(GraphNodeViewModel node, JsonElement state, GraphSnapshot child)
    {
        if (!Nodes.Contains(node) || IsReadOnly || node.IsLocked || node.IsParameterLocked(GpuParticleEditorService.ParameterId))
            throw new InvalidOperationException("Select an unlocked GPU Particle.");
        IReadOnlyList<NodeParameterSnapshot> parameters = [.. node.Parameters?.Where(p => p.Id != GpuParticleEditorService.ParameterId) ?? [],
            new(GpuParticleEditorService.ParameterId, "gpuState", state.Clone())];
        ExecuteEdit(new SetEmissionStateCommand(node, node.ChildGraph!, child, node.Parameters, parameters));
    }

    private sealed class SetEmissionStateCommand(GraphNodeViewModel node, GraphSnapshot before, GraphSnapshot after,
        IReadOnlyList<NodeParameterSnapshot>? oldParameters, IReadOnlyList<NodeParameterSnapshot> newParameters) : IUndoableCommand
    {
        public string Description => "Edit emission";
        public void Execute() { node.SetChildGraphValue(after); node.SetParametersValue(newParameters); }
        public void Undo() { node.SetChildGraphValue(before); node.SetParametersValue(oldParameters); }
    }
}
