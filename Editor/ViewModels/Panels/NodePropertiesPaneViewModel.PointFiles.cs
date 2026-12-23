using LiberaFx.Services.PointSets.Files;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;

namespace LiberaFx.ViewModels.Panels;

// #115 Point File: choose the file, read it again, and what the card has from it.
public sealed partial class NodePropertiesPaneViewModel
{
    public bool IsPointFileCard => !IsPinned && _graph.CanReadPointFile(_node);
    public string PointFileStatus => IsPointFileCard && _node is { } node ? _graph.PointFileStatus(node) : string.Empty;

    /// <summary>Reads <paramref name="path"/>, or the file that the card names again.</summary>
    public async Task ReadPointFileAsync(string? path = null)
    {
        if (_node is not { } node) return;
        var graph = _graph;
        try
        {
            await graph.ReadPointFileAsync(node, new PointFileChoice(path));
            // Neither format says its axes: the author is the one who knows.
            graph.ReportStatus(LocalizationService.Shared.Get(path is null ? "PointSet.File.ReadAgainDone" : "PointSet.File.CheckAxes"));
        }
        catch (Exception exception) when (exception is IOException or UnauthorizedAccessException or InvalidDataException or InvalidOperationException)
        {
            graph.ReportStatus(exception.Message);
        }
        RaisePointFileChanged();
    }

    private void RaisePointFileChanged()
    {
        OnPropertyChanged(nameof(IsPointFileCard));
        OnPropertyChanged(nameof(PointFileStatus));
    }
}
