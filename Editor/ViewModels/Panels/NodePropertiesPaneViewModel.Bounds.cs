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
            if (_node?.Definition.RendererCards is not { Count: > 0 } cards || !RendererBounds.IsGpuOnly(cards)) return null;
            var path = _graph.GraphPath.ToList();
            var owner = path.IndexOf(_node.Id);
            if (owner >= 0) path.RemoveRange(owner, path.Count - owner);
            return path.Count == 0 ? null : new(_graph.Document, path, _node.Id);
        }
    }
}
