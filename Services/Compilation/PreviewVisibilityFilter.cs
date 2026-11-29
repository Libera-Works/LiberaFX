using LiberaFx.Models.Graph;
using LiberaFx.Services.Gpu;

namespace LiberaFx.Services.Compilation;

public static class PreviewVisibilityFilter
{
    public static bool IsToggleable(GraphNodeKind kind) =>
        RenderProgramBindings.IsRenderNode(kind) || GpuParticleEditorService.IsGpu(kind) ||
        CpuParticleSchema.IsContainer(kind) || CpuParticleSchema.Name(kind) == "CpuParticleSpriteDraw" ||
        PreviewDebugDraw.IsDebugNode(kind);

    public static IReadOnlySet<Guid> ComputeHiddenIds(GraphSnapshot root, IReadOnlySet<Guid> mutedIds, IReadOnlySet<Guid> soloIds)
    {
        if (mutedIds.Count == 0 && soloIds.Count == 0) return new HashSet<Guid>();

        var toggleables = new HashSet<Guid>();
        var cpuChildren = new Dictionary<Guid, List<Guid>>();
        var drawToCpu = new Dictionary<Guid, Guid>();

        void Collect(GraphSnapshot graph, Guid? currentCpu)
        {
            foreach (var node in graph.Nodes)
            {
                if (IsToggleable(node.Kind))
                {
                    toggleables.Add(node.Id);
                    if (currentCpu is { } cpuId && CpuParticleSchema.Name(node.Kind) == "CpuParticleSpriteDraw")
                    {
                        if (!cpuChildren.TryGetValue(cpuId, out var list))
                        {
                            list = [];
                            cpuChildren[cpuId] = list;
                        }
                        list.Add(node.Id);
                        drawToCpu[node.Id] = cpuId;
                    }
                }
                if (node.ChildGraph is { } child)
                {
                    var nextCpu = CpuParticleSchema.IsContainer(node.Kind) ? node.Id : currentCpu;
                    Collect(child, nextCpu);
                }
            }
        }

        Collect(root, null);

        var activeSolos = soloIds.Where(toggleables.Contains).ToHashSet();
        if (activeSolos.Count > 0)
        {
            var visible = new HashSet<Guid>(activeSolos);
            foreach (var soloId in activeSolos)
            {
                if (cpuChildren.TryGetValue(soloId, out var children))
                    foreach (var childId in children) visible.Add(childId);
                if (drawToCpu.TryGetValue(soloId, out var parentCpu))
                    visible.Add(parentCpu);
            }
            var hidden = new HashSet<Guid>(toggleables);
            hidden.ExceptWith(visible);
            return hidden;
        }

        return mutedIds.Where(toggleables.Contains).ToHashSet();
    }
}
