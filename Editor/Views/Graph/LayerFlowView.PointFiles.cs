using Avalonia;
using Avalonia.Controls;
using Avalonia.Input;
using Avalonia.Interactivity;
using Avalonia.Threading;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;
using LiberaFx.Views.PointSets;

namespace LiberaFx.Views.Graph;

// #115: point files come into the Attribute Graph by its menu and by dropping them on it, both through the same dialog. While the graph is
// open, the cards that ask for it read their file again when a tool has saved it.
public sealed partial class LayerFlowView
{
    private readonly DispatcherTimer _savedFiles = new() { Interval = TimeSpan.FromSeconds(1) };
    private bool _lookingAtFiles;

    private void TakePointFiles()
    {
        _savedFiles.Tick += async (_, _) =>
        {
            if (_lookingAtFiles || _graph is not { IsAttributeLayer: true, IsReadOnly: false } graph) return;
            _lookingAtFiles = true;
            try { await graph.ReadSavedPointFilesAsync(); }
            catch (Exception exception) { graph.ReportStatus(HandlerFailure.Report(this, exception, "Point File")); }
            finally { _lookingAtFiles = false; }
        };
        DragDrop.SetAllowDrop(this, true);
        AddHandler(DragDrop.DragOverEvent, (_, e) =>
        {
            if (_graph is not { IsAttributeLayer: true }) return;
            e.DragEffects = !_graph.IsReadOnly && PointFileImportLauncher.Dropped(e).Count > 0 ? DragDropEffects.Copy : DragDropEffects.None;
            e.Handled = true;
        });
        AddHandler(DragDrop.DropEvent, (_, e) =>
        {
            if (_graph is not { IsAttributeLayer: true, IsReadOnly: false } graph || PointFileImportLauncher.Dropped(e) is not { Count: > 0 } files) return;
            e.Handled = true;
            var at = e.GetPosition(_canvas);
            // The dialog opens after the drop has ended: until then the window that the files come from waits.
            Dispatcher.UIThread.Post(() => ImportPointFiles(graph, at, () => Task.FromResult(files)));
        });
    }

    private MenuItem PointFileMenu(GraphWorkspaceViewModel graph, Point at)
    {
        var item = new MenuItem { Header = LocalizationService.Shared.Get("PointSet.File.ImportMenu") };
        item.Click += (_, _) => ImportPointFiles(graph, at, () => PointFileImportLauncher.ChooseAsync(this, several: true));
        return item;
    }

    private async void ImportPointFiles(GraphWorkspaceViewModel graph, Point at, Func<Task<IReadOnlyList<string>>> choose)
    {
        try { await PointFileImportLauncher.AddAsync(this, graph, await choose(), graph.Nodes.Count == 0 ? 0 : graph.Nodes.Max(node => node.X) + 240, at.Y); }
        catch (Exception exception) when (exception is IOException or UnauthorizedAccessException or InvalidDataException or InvalidOperationException) { graph.ReportStatus(exception.Message); }
        catch (Exception exception) { graph.ReportStatus(HandlerFailure.Report(this, exception, "Point File")); }
    }
}
