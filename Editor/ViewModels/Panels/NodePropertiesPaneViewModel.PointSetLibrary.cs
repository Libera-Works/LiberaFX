using System.Collections.ObjectModel;
using LiberaFx.Services.PointSets;
using LiberaFx.Services.Settings;

namespace LiberaFx.ViewModels.Panels;

// #215 (docs/design/shared-libraries.md §6): Point Set library actions. A Point Set Output: Save as Point Set library.
// An External Points card: pick an asset's Point Set (<Asset>/<Output>) and Use it (Hard or Soft), or Make local.
public sealed partial class NodePropertiesPaneViewModel
{
    public sealed record PointSetLibraryChoice(PointSetLibraryAsset Asset, string Output)
    {
        public string Label => $"{Asset.Name}/{Output}";
        public override string ToString() => Label;
    }

    private string _pointSetLibraryName = "";
    private PointSetLibraryChoice? _selectedPointSetLibraryChoice;
    private bool _pointSetLibrarySoft;

    public ObservableCollection<PointSetLibraryChoice> PointSetLibraryChoices { get; } = [];
    public PointSetLibraryChoice? SelectedPointSetLibraryChoice
    {
        get => _selectedPointSetLibraryChoice;
        set => SetProperty(ref _selectedPointSetLibraryChoice, value);
    }
    public string PointSetLibraryName { get => _pointSetLibraryName; set => SetProperty(ref _pointSetLibraryName, value); }
    public bool PointSetLibrarySoft { get => _pointSetLibrarySoft; set => SetProperty(ref _pointSetLibrarySoft, value); }
    public bool CanSavePointSetLibrary => !IsPinned && _graph.CanSavePointSetLibrary(_node);
    public bool IsPointSetLibraryCard => !IsPinned && _graph.IsPointSetLibraryCard(_node);
    public bool IsLinkedPointSetLibrary => IsPointSetLibraryCard && _node is { } node && _graph.PointSetLibraryLinkOf(node) is not null;
    public string PointSetLibraryStatus => IsPointSetLibraryCard && _node is { } node && _graph.PointSetLibraryLinkOf(node) is { } link
        ? LocalizationService.Shared.Get("PointSet.Library.Linked", link.SharedName, link.Revision,
            LocalizationService.Shared.Get(link.Soft ? "PointSet.LibraryLoad.Soft" : "PointSet.LibraryLoad.Hard"))
        : string.Empty;

    public void SavePointSetLibrary() => RunPointSetLibraryAction(() =>
    {
        if (_node is not { } node) return;
        var name = string.IsNullOrWhiteSpace(PointSetLibraryName) ? node.Name : PointSetLibraryName.Trim();
        var asset = _graph.SavePointSetLibrary(node, name);
        _graph.ReportStatus(LocalizationService.Shared.Get("PointSet.Library.Saved", asset.Name));
    });

    public void UsePointSetLibrary() => RunPointSetLibraryAction(() =>
    {
        if (_node is not { } node) return;
        var choice = SelectedPointSetLibraryChoice ?? throw new InvalidOperationException(LocalizationService.Shared.Get("PointSet.Library.Choose"));
        _graph.UsePointSetLibrary(node, choice.Asset, choice.Output, PointSetLibrarySoft);
        _graph.ReportStatus(LocalizationService.Shared.Get("PointSet.Library.Used", choice.Label));
    });

    public void MakePointSetLibraryLocal() => RunPointSetLibraryAction(() =>
    {
        if (_node is { } node) _graph.MakePointSetLibraryLocal(node);
    });

    private void RunPointSetLibraryAction(Action action)
    {
        RunGroupAction(action);
        RaisePointSetLibraryChanged();
    }

    private void RaisePointSetLibraryChanged()
    {
        PointSetLibraryChoices.Clear();
        if (IsPointSetLibraryCard && _graph.PointSetLibraryStore() is { } store)
            foreach (var asset in store.LoadAll(out _).OrderBy(asset => asset.Name, StringComparer.CurrentCultureIgnoreCase))
                foreach (var output in asset.Outputs)
                    PointSetLibraryChoices.Add(new(asset, output));
        var link = IsPointSetLibraryCard && _node is { } node ? _graph.PointSetLibraryLinkOf(node) : null;
        SelectedPointSetLibraryChoice = PointSetLibraryChoices.FirstOrDefault(choice => link is not null &&
            choice.Asset.Id == link.Id && choice.Output == link.Output) ?? PointSetLibraryChoices.FirstOrDefault();
        PointSetLibrarySoft = link?.Soft ?? false;
        OnPropertyChanged(nameof(CanSavePointSetLibrary));
        OnPropertyChanged(nameof(IsPointSetLibraryCard));
        OnPropertyChanged(nameof(IsLinkedPointSetLibrary));
        OnPropertyChanged(nameof(PointSetLibraryStatus));
    }
}
