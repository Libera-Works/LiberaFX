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
        // A Procedural Spline's knots are edited in the viewer: each edit is one undoable parameter change.
        var spline = model.Kind.Value == PointSetTable.ProceduralSplineKind ? node.Workspace.Nodes.FirstOrDefault(item => item.Id == model.Id) : null;
        Action<string>? setKnots = spline is null || node.Workspace.IsReadOnly ? null : knots =>
        {
            try { node.Workspace.SetParameter(spline, "knots", System.Text.Json.JsonSerializer.SerializeToElement(knots)); }
            catch (Exception exception) when (exception is InvalidOperationException or ArgumentException)
            {
                node.Workspace.ReportStatus(exception.Message);
            }
        };
        var window = new PointSetViewerWindow(name, model, (owner.DataContext as ViewModels.Main.MainViewModel)?.PreviewAssets, weighting, setKnots);
        if (spline is not null)
        {
            void Changed(object? sender, System.ComponentModel.PropertyChangedEventArgs e)
            {
                if (e.PropertyName == nameof(GraphNodeViewModel.Parameters))
                    window.SourceChanged(node.Workspace.CreateCurrentSnapshot().Nodes.FirstOrDefault(item => item.Id == model.Id) ?? model);
            }
            spline.PropertyChanged += Changed;
            window.Closed += (_, _) => spline.PropertyChanged -= Changed;
        }
        window.Show(owner);
    }
}
