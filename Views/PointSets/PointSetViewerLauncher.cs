using Avalonia.Controls;
using LiberaFx.Services.Compilation;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;

namespace LiberaFx.Views.PointSets;

// Opens the Point Set viewer (spreadsheet and 3D view) for a Point Set Output: from a double click on its node in a
// node canvas, or on its card in the Attribute Graph's card flow (#106).
public static class PointSetViewerLauncher
{
    public static void Open(Control anchor, GraphNodeViewModel node)
    {
        var graph = node.Workspace.CreateCurrentSnapshot();
        var output = graph.Nodes.FirstOrDefault(item => item.Id == node.Id);
        if (output is null || TopLevel.GetTopLevel(anchor) is not Window owner) return;
        var name = output.Parameters?.FirstOrDefault(parameter => parameter.Id == "name")?.Value is
            { ValueKind: System.Text.Json.JsonValueKind.String } value ? value.GetString() ?? "" : "Mesh";
        if (PointSetViewerWindow.SourceModel(graph, node.Id) is not { } model)
        {
            node.Workspace.ReportStatus(LocalizationService.Shared.Get("PointSet.Viewer.NoModel"));
            return;
        }
        PointSetWeighting? weighting = null;
        byte[]? rule = null;
        try
        {
            weighting = PointSetTable.Source(graph, node.Id)?.Weighting;
            rule = PointSetTable.Attributes(graph, node.Id) is { } attributes ? PointAttributeCompilation.Compile(attributes) : null;
        }
        catch (InvalidDataException exception) { node.Workspace.ReportStatus(exception.Message); }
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
        var window = new PointSetViewerWindow(name, model, (owner.DataContext as ViewModels.Main.MainViewModel)?.PreviewAssets, weighting, setKnots, rule);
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
