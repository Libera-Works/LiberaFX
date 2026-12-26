using LiberaFx.Models.Graph;
using LiberaFx.ViewModels.Graph;

namespace LiberaFx.ViewModels.Panels;

// #413: a GPU renderer's card, as a node of the open graph or as the owner of the open Render Graph.
public sealed partial class NodePropertiesPaneViewModel
{
    public RendererBoxPlace? RendererBoxPlace
    {
        get
        {
            if (_node is null) return null;
            var gpuCard = _node.Definition.RendererCards is { Count: > 0 } cards && RendererBounds.IsGpuOnly(cards);
            if (!gpuCard && LiberaFx.Converter.Cpu.RunsOnLowering.RendererKind(CpuParticleSchema.Name(_node.Definition.Kind)) is null) return null;
            var path = _graph.GraphPath.ToList();
            var owner = path.IndexOf(_node.Id);
            if (owner >= 0) path.RemoveRange(owner, path.Count - owner);
            if (path.Count == 0) return null;
            // #562: a renderer of a Particle card, while the card runs on the GPU.
            if (!gpuCard && (_graph.Document.WorkspaceAtPath([.. path.Take(path.Count - 1)]).GetNode(path[^1]) is not { } card || !CpuParticleSchema.IsContainer(card.BaseDefinition.Kind) ||
                !RunsOnSetting.OnGpu(card.Parameters, card.Name))) return null;
            return new(_graph.Document, path, _node.Id);
        }
    }
}
