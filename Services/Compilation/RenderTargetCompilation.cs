using System.Text.Json;
using System.Text.Json.Nodes;
using LiberaFx.Models.Graph;

namespace LiberaFx.Services.Compilation;

/// <summary>
/// Render targets of one execution scope (docs/design/post-process.md §2.1): every renderer's Target is checked
/// against the project's slot list (an unknown slot is a compile error), and the scope's render configuration lists
/// the slot names its renderers use ("renderTargetSlots"), so an engine can resolve them when it loads the package.
/// The per-renderer "target" is written by each payload (CPU particle entries, Ribbon draws, GPU renderer bindings).
/// </summary>
public static class RenderTargetCompilation
{
    public const string SlotsProperty = "renderTargetSlots";

    /// <summary>Every renderer node of a scope: CPU, GPU and Direct Draw cards, nested groups included, child Spawnable Groups excluded.</summary>
    public static IReadOnlyList<GraphNodeSnapshot> Renderers(GraphSnapshot scope)
    {
        var result = new List<GraphNodeSnapshot>();
        void Visit(GraphSnapshot graph)
        {
            foreach (var node in graph.Nodes)
            {
                if (node.Kind == GraphNodeKind.SpawnableGroup) continue;
                if (GraphNodeDefinition.Find(node.Kind) is { RendererCards.Count: > 0 })
                {
                    result.Add(node);
                    continue;
                }
                if (node.ChildGraph is { } child) Visit(child);
            }
        }
        Visit(scope);
        return result;
    }

    /// <summary>
    /// Adds the scope's slot names and, when any renderer draws into the Framebuffer, its Sort Groups
    /// ("sortGroups": [{name, globalOrder}], sort-order.md §3) that the renderers' target.group indexes.
    /// </summary>
    public static byte[] AddSlots(byte[] render, GraphSnapshot scope, IReadOnlyList<SortGroup>? sortGroups = null)
    {
        var renderers = Renderers(scope);
        foreach (var renderer in renderers) RenderTargets.Resolve(renderer);
        var used = RenderTargets.UsedSlots(renderers);
        var framebuffer = renderers.Any(renderer => RenderTargets.Slot(renderer) is null);
        if (used.Count == 0 && !framebuffer) return render;
        var root = JsonNode.Parse(render)!.AsObject();
        if (used.Count > 0) root[SlotsProperty] = JsonSerializer.SerializeToNode(used);
        if (framebuffer) root[DrawOrderLowering.GroupsProperty] = JsonSerializer.SerializeToNode(DrawOrder.Effective(sortGroups));
        return JsonSerializer.SerializeToUtf8Bytes(root);
    }
}
