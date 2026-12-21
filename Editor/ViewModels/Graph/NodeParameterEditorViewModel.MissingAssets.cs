using System.Text.Json;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Project;
using LiberaFx.Services.Settings;

namespace LiberaFx.ViewModels.Graph;

// #117 (docs/design/missing-assets.md): a resource parameter whose asset cannot be found shows "Missing" with the
// original path, and two ways out: Reassign (the slot's own picker, this place only) and Reassign All (pick once,
// every use of the path in the document follows). Both are one undoable edit.
public sealed partial class NodeParameterEditorViewModel
{
    private string? AssetPathValue => IsResourceParameter && Value.ValueKind == JsonValueKind.String &&
        Value.GetString() is { Length: > 0 } path ? path : null;

    public bool IsMissingAsset => AssetPathValue is { } path && MissingAssets.Presence(path) == AssetPresence.Missing;

    public string MissingAssetText => AssetPathValue is { } path
        ? LocalizationService.Shared.Get("Editor.MissingAsset.Label", path) : "";

    public string ReassignHint => LocalizationService.Shared.Get("Editor.MissingAsset.ReassignHint");
    public string ReassignAllHint => LocalizationService.Shared.Get("Editor.MissingAsset.ReassignAllHint");

    /// <summary>Reassign this place: the slot's picker, as Browse does.</summary>
    public void ReassignMissingAsset() => OpenResourceBrowser();

    /// <summary>
    /// Reassign every use of this path: opens the Content window; the picked engine asset replaces the path across
    /// the document (child graphs and Spawnable Groups included) in one undoable edit.
    /// </summary>
    public void ReassignAllMissingAsset()
    {
        if (!CanEditValue || AssetPathValue is not { } oldPath || !IsCurrentInspectorTarget() || _assetBrowser is null) return;
        if (_assetBrowser.MainDocumentFor(_graph) is not { } document)
        {
            Status = "Messages.AssetSelectionStale";
            return;
        }
        var assetClass = ResourceAssignment.AssetClassForParameter(_node, Id);
        var graph = _graph;
        var browser = _assetBrowser;
        if (!browser.OpenForOtherWindow(document, graph, _node, IsCurrentInspectorTarget, reference =>
            {
                if (reference.Root != AssetBrowserRootKind.VirtualEngine)
                    throw new ArgumentException(LocalizationService.Shared.Get("Resources.RequiresEngineAsset"));
                _ = browser.ReassignAllAsync(graph, oldPath, reference);
                return true;
            }, assetClass))
            Status = "Messages.AssetSelectionStale";
    }

    private void NotifyMissingAsset()
    {
        OnPropertyChanged(nameof(IsMissingAsset));
        OnPropertyChanged(nameof(MissingAssetText));
        OnPropertyChanged(nameof(ReassignHint));
        OnPropertyChanged(nameof(ReassignAllHint));
    }

    private void OnAssetPresenceChanged(object? sender, EventArgs e) =>
        Avalonia.Threading.Dispatcher.UIThread.Post(() => { if (!_disposed) NotifyMissingAsset(); });
}
