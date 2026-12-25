using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Gpu;

namespace LiberaFx.Converter.Cpu;

/// <summary>
/// #465 (docs/design/particle-stay.md): GPU particles that stay until the effect ends. Their Update writes the Age itself: it
/// goes on as always, but not past the part of the Lifetime where it stops, until the effect is finishing. In a Spawnable Group
/// they go away with their instance, so nothing lets their Age go on. What Update reads as Age is the new one, as without the
/// setting. The engines need nothing new; CPU particles do the same in Core.
/// </summary>
public static class ParticleStayLowering
{
    public static GraphSnapshot Lower(GraphSnapshot graph, bool instance = false)
    {
        GraphNodeSnapshot[]? changed = null;
        for (var index = 0; index < graph.Nodes.Count; index++)
        {
            var node = graph.Nodes[index];
            var next = node.ChildGraph is { } child && Lower(child, instance || node.Kind == GraphNodeKind.SpawnableGroup) is var inner && !ReferenceEquals(inner, child) ? node with { ChildGraph = inner } : node;
            if (node.Kind == GpuParticleEditorService.Kind && ParticleStaySetting.StopsAt(node) is { } stopsAt)
            {
                var state = GpuParticleEditorService.ReadState(next);
                next = GpuParticleEditorService.WithState(next, state with { Program = GpuStayLowering.Lower(state.Program, stopsAt, instance) });
            }
            if (!ReferenceEquals(next, node)) (changed ??= [.. graph.Nodes])[index] = next;
        }
        return changed is null ? graph : graph with { Nodes = changed };
    }
}
