using LiberaFx.Models.Graph;

namespace LiberaFx.ViewModels.Graph;

public sealed partial class GraphWorkspaceViewModel
{
    public bool IsCpuParticleOverview
    {
        get
        {
            var graph = _document._rootSnapshot;
            GraphNodeSnapshot? owner = null;
            foreach (var id in _graphPath)
            {
                owner = graph.Nodes.FirstOrDefault(node => node.Id == id);
                if (owner?.ChildGraph is not { } child)
                {
                    return false;
                }
                graph = child;
            }
            return owner is not null && (CpuParticleSchema.IsContainer(owner.Kind) || DirectDrawSchema.IsNode(owner.Kind));
        }
    }

    /// <summary>The card view of a Direct Draw: the CPU particle flow without Emission, Spawn, Update or Topology.</summary>
    public bool IsDirectDrawOverview => IsCpuParticleOverview && _graphPath.Count > 0 &&
        CurrentOwnerKind() is { } kind && DirectDrawSchema.IsNode(kind);

    private GraphNodeKind? CurrentOwnerKind()
    {
        var graph = _document._rootSnapshot;
        GraphNodeSnapshot? owner = null;
        foreach (var id in _graphPath)
        {
            owner = graph.Nodes.FirstOrDefault(node => node.Id == id);
            if (owner?.ChildGraph is not { } child) return null;
            graph = child;
        }
        return owner?.Kind;
    }
}
