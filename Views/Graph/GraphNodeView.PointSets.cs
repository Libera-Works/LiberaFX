using Avalonia.Controls;
using LiberaFx.Services.Compilation;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;
using LiberaFx.Views.PointSets;

namespace LiberaFx.Views.Graph;

public partial class GraphNodeView
{
    // Double-clicking a Point Set Output opens its spreadsheet and 3D view.
    private void OpenPointSetViewer(GraphNodeViewModel node)
    {
        var graph = node.Workspace.CreateCurrentSnapshot();
        var output = graph.Nodes.FirstOrDefault(item => item.Id == node.Id);
        if (output is null || TopLevel.GetTopLevel(this) is not Window owner) return;
        var name = output.Parameters?.FirstOrDefault(parameter => parameter.Id == "name")?.Value is
            { ValueKind: System.Text.Json.JsonValueKind.String } value ? value.GetString() ?? "" : "Mesh";
        if (PointSetViewerWindow.SourceModel(graph, node.Id) is not { } model)
        {
            node.Workspace.ReportStatus(LocalizationService.Shared.Get("PointSet.Viewer.NoModel"));
            return;
        }
        PointSetWeighting? weighting = null;
        try { weighting = PointSetTable.Source(graph, node.Id)?.Weighting; }
        catch (InvalidDataException) { }
        new PointSetViewerWindow(name, model, (owner.DataContext as ViewModels.Main.MainViewModel)?.PreviewAssets, weighting).Show(owner);
    }
}
