using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Settings;

namespace LiberaFx.ViewModels.Graph;

// #360: where a Graph Group can be used (GroupPlaces).
public sealed partial class GraphWorkspaceViewModel
{
    /// <summary>Whether a group with this content can be placed in this graph; the reason names the node inside that cannot be used here.</summary>
    internal bool CanCreateGroup(GraphSnapshot content, string name, out string? reason) =>
        CanCreateNode(GraphNodeKind.GraphGroup, out reason) && (reason = GroupPlaceMessage(content, name, CurrentPlace) ?? RibbonOnlyMessage(content, name)) is null;

    private string? RibbonOnlyMessage(GraphSnapshot content, string name) => RenderGraphSchema.RibbonOnly(content) is { } inside && RenderGraphSchema.IsOfOtherRenderer(_rootSnapshot, _graphPath)
        ? LocalizationService.Shared.Get("NodeAvailability.RibbonOnlyInside", name, inside.Name) : null;

    /// <summary>Why a group cannot be used in <paramref name="place"/> (localized), or null.</summary>
    public static string? GroupPlaceMessage(GraphSnapshot content, string name, NodePlace place) =>
        GroupPlaces.Problem(content, place) is { } problem ? LocalizationService.Shared.Get("NodeAvailability.GroupContent", name, PlaceLabel(place), problem.Node.Name)
        : GroupPlaces.Allows(content, place) ? null : LocalizationService.Shared.Get("NodeAvailability.GroupLimit", name, PlaceLabel(place));

    /// <summary>A copy with ids of its own, and the pins of the original by the pins of the copy.</summary>
    internal static (GraphNodeSnapshot Copy, Func<string, string> Pin) CopyGroup(GraphNodeSnapshot group)
    {
        var copy = group with { Id = Guid.NewGuid(), ChildGraph = CloneGraph(group.ChildGraph!) };
        return (copy, pin => GroupBoundarySchema.RemapPort(group, copy.ChildGraph, pin) ?? pin);
    }

    /// <summary>The author's choice of places for a group: only places where it works count.</summary>
    public void SetGroupPlaces(GraphNodeViewModel group, IEnumerable<NodePlace> places)
    {
        // #612: also the Code node whose text is open.
        var open = IsCodeGraph && ReferenceEquals(group, ContainingSpawnable);
        if (!open && !Nodes.Contains(group) || !group.IsGraphGroup || group.ChildGraph is null) throw new InvalidOperationException("Select a group in this graph.");
        var before = CreateSnapshot();
        var current = before;
        var around = open ? _graphPath.Take(_graphPath.Count - 1).ToArray() : [.. _graphPath];
        foreach (var id in around)
        {
            var owner = current.Nodes.Single(candidate => candidate.Id == id);
            EnsureAssetUnlocked(owner.GroupAsset);
            current = owner.ChildGraph!;
        }
        var original = current.Nodes.Single(candidate => candidate.Id == group.Id);
        EnsureAssetUnlocked(original.GroupAsset);
        var changed = original with { ChildGraph = original.ChildGraph! with { GroupPlaces = GroupPlaces.Store(original.ChildGraph!, places) } };
        var after = ReplaceGraph(before, around, 0, current with { Nodes = current.Nodes.Select(node => node.Id == group.Id ? changed : node).ToArray() });
        if (GraphSnapshot.ContentEquals(before, after)) return;
        ExecuteEdit(new ReplaceGraphSnapshotCommand(this, before, after, LocalizationService.Shared.Get("NodeAvailability.History.GroupPlaces")) { Canvas = around }, containingInstanceValue: open);
    }
}
