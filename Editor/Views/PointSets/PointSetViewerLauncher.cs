using Avalonia.Controls;
using LiberaFx.Models.Graph;
using LiberaFx.Converter.Cpu;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;

namespace LiberaFx.Views.PointSets;

// Opens the Point Set viewer (spreadsheet and 3D view) for a Point Set Output: from a double click on its node in a
// node canvas, or on its card in the Attribute Graph's card flow (#106).
public static class PointSetViewerLauncher
{
    public static async void Open(Control anchor, GraphNodeViewModel node)
    {
        var graph = node.Workspace.CreateCurrentSnapshot();
        // #192: a shape card is a source and its output in one; one without a name yet is looked at under the node's own.
        var id = node.Id;
        if (graph.Nodes.FirstOrDefault(item => item.Id == id) is { } shape && ShapeCards.IsModel(shape))
        {
            if (ShapeCards.Name(shape).Length == 0)
                graph = graph with { Nodes = [.. graph.Nodes.Select(item => item.Id != id ? item : item with
                {
                    Parameters = [.. (item.Parameters ?? []).Where(value => value.Id != ShapeCards.NameParameter), ShapeCards.NameValue(item.Name)]
                })] };
            graph = ShapeCards.Expand(graph);
            id = ShapeCards.OutputId(id);
        }
        var output = graph.Nodes.FirstOrDefault(item => item.Id == id);
        if (output is null || TopLevel.GetTopLevel(anchor) is not Window owner) return;
        var name = output.Parameters?.FirstOrDefault(parameter => parameter.Id == "name")?.Value is
            { ValueKind: System.Text.Json.JsonValueKind.String } value ? value.GetString() ?? "" : "Mesh";
        if (PointSetViewerWindow.SourceModel(graph, id) is not { } model)
        {
            node.Workspace.ReportStatus(LocalizationService.Shared.Get("PointSet.Viewer.NoModel"));
            return;
        }
        PointSetWeighting? weighting = null;
        byte[]? rule = null;
        try
        {
            weighting = PointSetTable.Source(graph, id)?.Weighting;
            rule = PointSetTable.Attributes(graph, id) is { } attributes ? await System.Threading.Tasks.Task.Run(() => PointAttributeCompilation.Compile(attributes)) : null; // a picture that repeats can take seconds (#542)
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
        // The table follows an edit of the card that holds the points.
        var watched = spline ?? (BakedPointSources.Find(model.Kind.Value) is null ? null : node.Workspace.Nodes.FirstOrDefault(item => item.Id == model.Id));
        if (watched is not null)
        {
            void Changed(object? sender, System.ComponentModel.PropertyChangedEventArgs e)
            {
                if (e.PropertyName == nameof(GraphNodeViewModel.Parameters))
                {
                    var now = node.Workspace.CreateCurrentSnapshot();
                    window.SourceChanged(now.Nodes.FirstOrDefault(item => item.Id == model.Id) is { } card ? PointSetTable.Alone(now, card) : model);
                }
            }
            watched.PropertyChanged += Changed;
            window.Closed += (_, _) => watched.PropertyChanged -= Changed;
        }
        window.Show(owner);
    }
}
