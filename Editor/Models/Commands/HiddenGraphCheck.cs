using LiberaFx.Models.Graph;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;

namespace LiberaFx.Models.Commands;

/// <summary>#604: no canvas shows a scope's Field, Topology and Attribute graphs or the cards of a particle's Connect, so nobody would see that an edit
/// loses one or changes it. Such an edit is refused with the name of the graph. Undo and Redo are not checked.</summary>
internal static class HiddenGraphCheck
{
    /// <summary>What the check did, for the test that counts it: nodes read to find lost graphs, and graphs and the nodes in them whose content was compared.</summary>
    internal sealed class Work
    {
        public int Checks, Read, Graphs, Compared;
        public long Bytes;
    }

    [ThreadStatic] internal static Work? Counted;

    /// <param name="graph">Shows the message.</param>
    /// <param name="before">The document before the edit.</param>
    /// <param name="after">The document after it.</param>
    /// <param name="canvas">The canvas of the edit (owner ids from the document root); null when it may change the whole document.</param>
    /// <param name="allowRemoving">The hidden graphs that the edit removes on purpose.</param>
    public static void Require(GraphWorkspaceViewModel graph, GraphSnapshot before, GraphSnapshot after, IReadOnlyList<Guid>? canvas,
        IReadOnlySet<Guid>? allowRemoving = null)
    {
        var bytes = Counted is null ? 0 : GC.GetAllocatedBytesForCurrentThread();
        if (MayLose(before, after) && FindLost(before, after, allowRemoving) is { Count: > 0 } lost) Refuse(graph, "Messages.HiddenGraphRemoved", lost);
        if (canvas is not null && FindChangedHiddenContainers(before, after, canvas) is { Count: > 0 } changed) Refuse(graph, "Messages.HiddenGraphChanged", changed);
        if (Counted is { } work) (work.Checks, work.Bytes) = (work.Checks + 1, work.Bytes + GC.GetAllocatedBytesForCurrentThread() - bytes);
    }

    private static void Refuse(GraphWorkspaceViewModel graph, string message, List<string> graphs)
    {
        var names = string.Join(", ", graphs.Distinct(StringComparer.Ordinal));
        graph.SetConnectionStatus(message, names);
        if (!ReferenceEquals(graph.Document, graph)) graph.Document.SetConnectionStatus(message, names);
        throw new InvalidOperationException(LocalizationService.Shared.Get(message, names));
    }

    // Whether a hidden graph is no longer where it was. What an edit leaves alone is the same object and is passed over, so only the levels that it
    // changed are read. A graph that only moved is found by FindLost, which reads the whole document.
    private static bool MayLose(GraphSnapshot before, GraphSnapshot after)
    {
        if (ReferenceEquals(before, after) || ReferenceEquals(before.Nodes, after.Nodes)) return false;
        Dictionary<Guid, GraphNodeSnapshot>? byId = null;
        for (var index = 0; index < before.Nodes.Count; index++)
        {
            var node = before.Nodes[index];
            if (Counted is { } work) work.Read++;
            var now = index < after.Nodes.Count && after.Nodes[index].Id == node.Id ? after.Nodes[index]
                : (byId ??= after.Nodes.ToDictionary(item => item.Id)).GetValueOrDefault(node.Id);
            if (ReferenceEquals(node, now)) continue;
            if (GraphLayers.IsHidden(node.Kind) && (now is null || !GraphLayers.IsHidden(now.Kind))) return true;
            if (node.ChildGraph is not { } child) continue;
            if (now?.ChildGraph is { } childNow ? MayLose(child, childNow) : HoldsHidden(child)) return true;
        }
        return false;
    }

    private static bool HoldsHidden(GraphSnapshot graph)
    {
        if (Counted is { } work) work.Read += graph.Nodes.Count;
        return graph.Nodes.Any(node => GraphLayers.IsHidden(node.Kind) || node.ChildGraph is { } child && HoldsHidden(child));
    }

    private static List<string> FindLost(
        GraphSnapshot before,
        GraphSnapshot after,
        IReadOnlySet<Guid>? allowRemoving)
    {
        var afterAllIds = new HashSet<Guid>();
        var afterHiddenIds = new HashSet<Guid>();
        CollectAfter(after, afterAllIds, afterHiddenIds);
        if (Counted is { } work) work.Read += afterAllIds.Count;

        var lost = new List<string>();
        CheckBefore(before, ownerId: null, ownerName: null, afterAllIds, afterHiddenIds, allowRemoving, lost);
        return lost;
    }

    private static void CollectAfter(GraphSnapshot snapshot, HashSet<Guid> allIds, HashSet<Guid> hiddenIds)
    {
        foreach (var node in snapshot.Nodes)
        {
            allIds.Add(node.Id);
            if (GraphLayers.IsHidden(node.Kind)) hiddenIds.Add(node.Id);
            if (node.ChildGraph is { } child) CollectAfter(child, allIds, hiddenIds);
        }
    }

    private static void CheckBefore(
        GraphSnapshot snapshot,
        Guid? ownerId,
        string? ownerName,
        HashSet<Guid> afterAllIds,
        HashSet<Guid> afterHiddenIds,
        IReadOnlySet<Guid>? allowRemoving,
        List<string> lost)
    {
        foreach (var node in snapshot.Nodes)
        {
            if (Counted is { } work) work.Read++;
            var hidden = GraphLayers.IsHidden(node.Kind);
            if (hidden &&
                !afterHiddenIds.Contains(node.Id) &&
                allowRemoving?.Contains(node.Id) != true &&
                (ownerId is null || afterAllIds.Contains(ownerId.Value)))
            {
                lost.Add(DescribeHiddenContainer(node, ownerName));
            }
            if (node.ChildGraph is { } child)
            {
                CheckBefore(child, node.Id, hidden ? ownerName : node.Name, afterAllIds, afterHiddenIds, allowRemoving, lost);
            }
        }
    }

    private static int CountNodes(GraphSnapshot graph) => graph.Nodes.Sum(node => 1 + (node.ChildGraph is { } child ? CountNodes(child) : 0));

    /// <summary>
    /// The hidden graphs away from <paramref name="canvas"/> (owner ids from the document root) whose inside differs. The graphs that the canvas lies
    /// in, and those of the nodes that it shows, belong to it. What an edit leaves alone is the same object, so this reads next to nothing.
    /// </summary>
    internal static List<string> FindChangedHiddenContainers(GraphSnapshot before, GraphSnapshot after, IReadOnlyList<Guid> canvas)
    {
        var changed = new List<string>();
        string? ownerName = null;
        for (var depth = 0; ; depth++)
        {
            var shown = depth == canvas.Count;
            foreach (var node in before.Nodes)
            {
                if (!shown && node.Id == canvas[depth] || shown && !GraphLayers.IsHidden(node.Kind)) continue;
                if (after.Nodes.FirstOrDefault(other => other.Id == node.Id) is { } now) Compare(node, now, ownerName, changed);
            }
            if (shown || before.Nodes.FirstOrDefault(node => node.Id == canvas[depth]) is not { ChildGraph: { } inside } owner ||
                after.Nodes.FirstOrDefault(node => node.Id == canvas[depth])?.ChildGraph is not { } insideNow) return changed;
            if (!GraphLayers.IsHidden(owner.Kind)) ownerName = owner.Name;
            (before, after) = (inside, insideNow);
        }
    }

    private static void Compare(GraphNodeSnapshot node, GraphNodeSnapshot now, string? ownerName, List<string> changed)
    {
        if (ReferenceEquals(node, now) || node.ChildGraph is not { } graph || now.ChildGraph is not { } graphNow || ReferenceEquals(graph, graphNow)) return;
        if (GraphLayers.IsHidden(node.Kind))
        {
            if (Counted is { } work) (work.Graphs, work.Compared) = (work.Graphs + 1, work.Compared + CountNodes(graph));
            if (!GraphSnapshot.ContentEquals(graph, graphNow)) changed.Add(DescribeHiddenContainer(node, ownerName));
            return;
        }
        foreach (var item in graph.Nodes)
            if (item.ChildGraph is not null && graphNow.Nodes.FirstOrDefault(other => other.Id == item.Id) is { } other) Compare(item, other, node.Name, changed);
    }

    private static string DescribeHiddenContainer(GraphNodeSnapshot node, string? ownerName)
    {
        var label = LocalizationService.Shared is { } localization
            ? HiddenContainerLabel(localization, node.Kind)
            : node.Name;
        return string.IsNullOrWhiteSpace(ownerName) ? label : $"{ownerName}: {label}";
    }

    private static string HiddenContainerLabel(LocalizationService localization, GraphNodeKind kind)
    {
        var key = kind == GraphLayers.FieldKind ? "Layers.Field"
            : kind == GraphLayers.TopologyKind ? "Layers.Topology"
            : kind == GraphLayers.AttributeKind ? "Layers.Attribute"
            : kind == GraphLayers.LocalFieldKind ? "Layers.LocalField"
            : kind == GraphLayers.LocalTopologyKind ? "Layers.LocalTopology"
            : kind == GraphLayers.ParticleConnectKind ? "Layers.ParticleConnect"
            : kind == GraphLayers.ParticleTopologyKind ? "Layers.ParticleTopology"
            : kind == GraphLayers.ParticleConstraintKind ? "Layers.ParticleConstraint"
            : PreviewMotionGraph.Is(kind) ? "Layers.PreviewMotion"
            : null;
        return key is not null ? localization.Get(key) : kind.Value;
    }
}
