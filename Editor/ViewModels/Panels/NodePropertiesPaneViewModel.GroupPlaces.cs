using LiberaFx.Models.Graph;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;

namespace LiberaFx.ViewModels.Panels;

/// <summary>One place in the settings of a group (#360): it can be chosen only where the group works.</summary>
public sealed class GroupPlaceItem(NodePlace place, bool works, bool chosen, bool canEdit, string? reason, Action<NodePlace, bool> choose)
{
    public NodePlace Place => place;
    public string Label => GraphWorkspaceViewModel.PlaceLabel(place);
    public bool CanChoose => works && canEdit;
    public string? Reason => reason;
    public bool IsChosen { get => works && chosen; set { if (CanChoose && value != chosen) choose(place, value); } }
}

public sealed partial class NodePropertiesPaneViewModel
{
    public bool HasGroupPlaces => _node is { IsGraphGroup: true, ChildGraph: not null } && !IsInspectingContainingSpawnable && !IsInspectingOpenCode && !IsPinned;

    public IReadOnlyList<GroupPlaceItem> GroupPlaceItems
    {
        get
        {
            if (!HasGroupPlaces || _node!.ChildGraph is not { } content) return [];
            var canEdit = !_graph.IsReadOnly && !(CurrentAsset?.Locked ?? _node.GroupAsset?.Locked ?? false);
            return GroupPlaces.Shown(content).Select(place =>
            {
                var works = GroupPlaces.Problem(content, place) is null;
                return new GroupPlaceItem(place, works, GroupPlaces.Allows(content, place), canEdit,
                    works ? null : GraphWorkspaceViewModel.GroupPlaceMessage(content, _node.DisplayName, place), ChooseGroupPlace);
            }).ToArray();
        }
    }

    private void ChooseGroupPlace(NodePlace place, bool chosen)
    {
        if (_node?.ChildGraph is not { } content) return;
        var places = GroupPlaces.Shown(content).Where(item => item == place ? chosen : GroupPlaces.IsUsable(content, item)).ToArray();
        try { _graph.SetGroupPlaces(_node, places); }
        catch (ArgumentException) { _graph.ReportStatus(LocalizationService.Shared.Get("NodeAvailability.GroupNeedsPlace")); }
        catch (InvalidOperationException error) { _graph.ReportStatus(error.Message); }
        RaiseGroupPlacesChanged();
    }

    private void RaiseGroupPlacesChanged()
    {
        OnPropertyChanged(nameof(HasGroupPlaces));
        OnPropertyChanged(nameof(GroupPlaceItems));
    }
}
