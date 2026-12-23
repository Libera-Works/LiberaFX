using System.Globalization;
using System.Text.Json;
using Avalonia;
using Avalonia.Controls;
using Avalonia.Controls.Shapes;
using Avalonia.Layout;
using Avalonia.Media;
using LiberaFx.Models.Graph;
using LiberaFx.Converter.Cpu;
using LiberaFx.Services.PointSets;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;
using LiberaFx.Views.Controls;

namespace LiberaFx.Views.Graph;

// The Attribute Graph's cards (#106): what each card says about its points. Sources show their point and triangle
// counts (an Engine Mesh whether the engine has sent it, an Engine Spline or External Points the slot the game fills);
// Point Set Weight its rule; a Point Set Output its name, its tags (with a Tags button) and a thumbnail of its points.
public sealed partial class LayerFlowView
{
    private const double ThumbnailWidth = 64, ThumbnailHeight = 52;

    private void AddAttributeDetails(GraphWorkspaceViewModel graph, GraphNodeViewModel node, GraphSnapshot snapshot, StackPanel body)
    {
        var text = LocalizationService.Shared;
        var model = snapshot.Nodes.FirstOrDefault(item => item.Id == node.Id);
        if (model is null) return;
        if (model.Kind.Value == PointSetTable.OutputKind)
        {
            AddOutputDetails(graph, node, snapshot, model, body);
            return;
        }
        if (ProceduralResourceSchema.Name(model.Kind) == "ProceduralModel")
        {
            AddShapeDetails(graph, node, model, body);
            return;
        }
        if (GraphWorkspaceViewModel.IsText(model.Kind)) body.Children.Add(new PointSets.TextCardEditor(graph, node)); // #116
        var lines = new List<string>();
        if (BakedPointSources.Find(model.Kind.Value) is not null)
        {
            var file = LiberaFx.Services.PointSets.Files.PointFileCard.Is(model.Kind) ? LiberaFx.Services.PointSets.Files.PointFileCard.File(model) : null;
            if (file is { Length: > 0 }) lines.Add(System.IO.Path.GetFileName(file));
            lines.Add(file is { Length: 0 } ? text.Get("PointSet.File.Choose") : PointSetCardStats.Get(model) is not { } stats ? text.Get("Layers.Card.Computing")
                : stats.Error ?? (stats.Primitives == 0 ? text.Get("Layers.PointSetItemPoints", stats.Points)
                    : text.Get(stats.Lines ? "Layers.Card.PointsAndLines" : "Layers.Card.PointsAndTriangles", stats.Points, stats.Primitives)));
        }
        switch (model.Kind.Value)
        {
            case PointSetTable.AttributesKind:
                lines.Add(text.Get("Layers.Card.Attributes"));
                break;
            case PointSetTable.WeightKind:
                lines.Add(WeightLine(model));
                break;
            case PointSetTable.SortKind:
                lines.Add(SortLine(model));
                break;
            case LiberaFx.Converter.Cpu.PointSetConstraintCompilation.Kind:
                lines.Add(text.Get("Layers.Card.Constrain", Parameter(model, "stretchTopology")));
                if (Parameter(model, "field").Length > 0) lines.Add(text.Get("Layers.Card.ConstrainField", Parameter(model, "field")));
                break;
            case LiberaFx.Converter.Cpu.PointSetConstraintCompilation.ShapeKind:
                lines.Add(text.Get(Parameter(model, "shape") switch { "sphere" => "Constraint.Shape.Sphere", "box" => "Constraint.Shape.Box", _ => "Constraint.Shape.Plane" }));
                break;
            case PointSetTable.EngineSplineKind:
                lines.Add(text.Get("Layers.Card.EngineSpline", Parameter(model, "slot"), Number(model, "count")));
                break;
            case PointSetTable.ExternalPointsKind:
                // #201: a shared name shows the registry's current name (renames follow the id).
                // #215: a library shows its asset-rooted name and how it loads.
                lines.Add(LiberaFx.Services.PointSets.PointSetLibrary.IsLibrary(model)
                    ? text.Get("Layers.Card.LibraryPoints", $"{Parameter(model, "libraryName")}/{Parameter(model, "libraryOutput")}",
                        text.Get(Parameter(model, "libraryLoad") == "soft" ? "PointSet.LibraryLoad.Soft" : "PointSet.LibraryLoad.Hard"))
                    : PointSetTable.IsShared(model)
                    ? text.Get("Layers.Card.SharedPoints", PointSetTable.SharedEntry(model)?.Name ?? Parameter(model, "sharedName"))
                    : PointSetTable.IsBones(model)
                    ? Parameter(model, "bones").Trim() is { Length: > 0 } bones ? text.Get("Layers.Card.Bones", Parameter(model, "slot"), bones)
                        : text.Get("Layers.Card.BonesNone", Parameter(model, "slot"))
                    : text.Get("Layers.Card.ExternalPoints", Parameter(model, "slot")));
                break;
            case PointSetTable.ParticlesKind:
                lines.Add(Parameter(model, "system") is { Length: > 0 } system ? text.Get("Layers.Card.Particles", system) : text.Get("Layers.Card.ParticlesNone"));
                break;
            case PointSetTable.EventsKind:
                // #152: the events of the previous frame (the delay readers see).
                lines.Add(text.Get("Layers.Card.Events", Parameter(model, "system"), text.Get((PointSetTable.EffectiveValue(model, "events").GetString() ?? "death") switch
                {
                    "emitted" => "PointSet.Events.Emitted", "all" => "PointSet.Events.All",
                    PointSetTable.BrokenEventsValue => "PointSet.Events.Broken", PointSetTable.SprayEventsValue => "PointSet.Events.Spray", _ => "PointSet.Events.Death"
                })));
                break;
            case PointSetTable.TopologyKind:
                lines.Add(text.Get("Layers.Card.Topology", Parameter(model, "topology")));
                break;
            case PointSetTable.EngineMeshKind or PointSetTable.SkeletalMeshKind:
            {
                var skeletal = model.Kind.Value == PointSetTable.SkeletalMeshKind;
                if (Parameter(model, "mesh") is { Length: > 0 } mesh) lines.Add(mesh);
                lines.Add(PointSetCardStats.Get(model) is { } stats
                    ? text.Get(skeletal ? "Layers.Card.EngineSkeletal" : "Layers.Card.EngineMesh", stats.Points, stats.Primitives)
                    : text.Get("Layers.Card.EngineWaiting"));
                break;
            }
            case PointSetTable.ProceduralSplineKind:
            {
                var curve = PointSetTable.EffectiveValue(model, "curveType").GetString() == "bezier" ? "Bezier" : "Catmull-Rom";
                var closed = PointSetTable.EffectiveValue(model, "closed").ValueKind == JsonValueKind.True;
                lines.Add(PointSetCardStats.Get(model) is { } stats
                    ? text.Get("Layers.Card.Knots", stats.Points, curve, text.Get(closed ? "Layers.Card.Closed" : "Layers.Card.Open"))
                    : text.Get("Layers.Card.Computing"));
                break;
            }
        }
        if (lines.Count > 0)
            body.Children.Add(new TextBlock
            {
                Text = string.Join("\n", lines), TextWrapping = TextWrapping.Wrap, MaxHeight = 52,
                Foreground = ThemeBrush("EffectMutedForegroundBrush")
            });
    }

    // Name and tags on the left, the thumbnail on the right, the Tags button below.
    private void AddOutputDetails(GraphWorkspaceViewModel graph, GraphNodeViewModel node, GraphSnapshot snapshot, GraphNodeSnapshot output, StackPanel body)
    {
        var text = LocalizationService.Shared;
        var name = Parameter(output, "name");
        var tags = graph.NodeTags(node.Id);
        var row = new Grid { ColumnDefinitions = new ColumnDefinitions("*,Auto") };
        var left = new StackPanel { Spacing = 2 };
        left.Children.Add(new TextBlock { Text = "◎ " + (name.Length > 0 ? name : "—"), TextTrimming = TextTrimming.CharacterEllipsis });
        left.Children.Add(new TextBlock
        {
            Text = tags.Count > 0 ? "# " + string.Join(", ", tags) : text.Get("Layers.Card.NoTags"),
            TextWrapping = TextWrapping.Wrap, MaxHeight = 32, Foreground = ThemeBrush("EffectMutedForegroundBrush")
        });
        var tagsButton = new Button { Content = text.Get("Layers.Card.Tags"), Padding = new Thickness(8, 1), IsEnabled = !graph.IsReadOnly,
            HorizontalAlignment = HorizontalAlignment.Left };
        tagsButton.Click += (_, e) => { ShowTags(graph, node, tagsButton); e.Handled = true; };
        left.Children.Add(tagsButton);
        row.Children.Add(left);
        GraphNodeSnapshot? source = null;
        try { source = PointSetTable.Source(snapshot, output.Id)?.Source; }
        catch (InvalidDataException) { } // an invalid source just has no thumbnail; compiling reports the graph error
        var thumbnail = Thumbnail(source);
        Grid.SetColumn(thumbnail, 1);
        row.Children.Add(thumbnail);
        ToolTip.SetTip(row, text.Get("Layers.Card.OpenViewer"));
        body.Children.Add(row);
    }

    // The source's points as they are seen along +Z and a little from above (so a flat circle is not a line), fitted into the box.
    private static Control Thumbnail(GraphNodeSnapshot? source)
    {
        var canvas = new Canvas { Width = ThumbnailWidth, Height = ThumbnailHeight, ClipToBounds = true, Margin = new Thickness(6, 0, 0, 0) };
        var frame = new Border
        {
            Width = ThumbnailWidth, Height = ThumbnailHeight, CornerRadius = new CornerRadius(4),
            Background = new SolidColorBrush(Color.FromRgb(16, 18, 24)), Child = canvas, VerticalAlignment = VerticalAlignment.Top
        };
        if (source is null || PointSetCardStats.Get(source) is not { Sample.Length: >= 3 } stats) return frame;
        var orbit = new EffectOrbit(turn: 0, pitch: .4);
        (double Right, double Up, double Near) At(int point) => orbit.Project(stats.Sample[point], stats.Sample[point + 1], stats.Sample[point + 2]);
        double minX = double.MaxValue, maxX = double.MinValue, minY = double.MaxValue, maxY = double.MinValue;
        for (var i = 0; i < stats.Sample.Length; i += 3)
        {
            var (right, up, _) = At(i);
            minX = Math.Min(minX, right); maxX = Math.Max(maxX, right);
            minY = Math.Min(minY, up); maxY = Math.Max(maxY, up);
        }
        var scale = Math.Min((ThumbnailWidth - 8) / Math.Max(maxX - minX, 1e-6), (ThumbnailHeight - 8) / Math.Max(maxY - minY, 1e-6));
        var brush = new SolidColorBrush(Color.FromRgb(120, 200, 255));
        for (var i = 0; i < stats.Sample.Length; i += 3)
        {
            var dot = new Ellipse { Width = 2, Height = 2, Fill = brush };
            var (right, up, _) = At(i);
            Canvas.SetLeft(dot, ThumbnailWidth / 2 + (right - (minX + maxX) / 2) * scale - 1);
            Canvas.SetTop(dot, ThumbnailHeight / 2 - (up - (minY + maxY) / 2) * scale - 1);
            canvas.Children.Add(dot);
        }
        return frame;
    }

    private static void ShowTags(GraphWorkspaceViewModel graph, GraphNodeViewModel node, Control anchor)
    {
        if (graph.IsReadOnly) return;
        var id = node.Id;
        GraphEditorView.ShowTagPicker(anchor, graph.NodeTags(id), tags => graph.RunAuthoringAction(() => graph.SetNodeTags(id, tags)));
    }

    // #183: how Sort Points orders the points and how many strips it makes.
    private static string SortLine(GraphNodeSnapshot node)
    {
        var text = LocalizationService.Shared;
        string Value(string id) => PointSetTable.EffectiveValue(node, id) is { ValueKind: JsonValueKind.String } value ? value.GetString() ?? "" : "";
        string Format(string id) => PointSetTable.EffectiveValue(node, id) is { ValueKind: JsonValueKind.Number } value
            ? value.GetDouble().ToString("0.###", CultureInfo.InvariantCulture) : "?";
        var sortBy = Value("sortBy") switch
        {
            "keep" => text.Get("PointSet.SortBy.Keep"),
            "axis" => $"{text.Get("PointSet.SortBy.Axis")} {Value("axis").ToUpperInvariant()}",
            "angle" => $"{text.Get("PointSet.SortBy.Angle")} {Value("axis").ToUpperInvariant()}",
            "distance" => text.Get("PointSet.SortBy.Distance"),
            _ => $"{Value("attribute")}.{Value("lane")}"
        };
        if (PointSetTable.EffectiveValue(node, "descending").ValueKind == JsonValueKind.True) sortBy += " ↓";
        var strips = Value("strips") switch
        {
            "parts" => text.Get("Layers.Card.SortStrips.Parts", Format("parts")),
            "attribute" => text.Get("Layers.Card.SortStrips.Attribute", Value("stripAttribute"), Value("stripLane"), Format("stripStep")),
            _ => text.Get("Layers.Card.SortStrips.One")
        };
        return text.Get("Layers.Card.Sort", sortBy, strips);
    }

    private static string WeightLine(GraphNodeSnapshot node)
    {
        var text = LocalizationService.Shared;
        var attribute = PointSetTable.EffectiveValue(node, "attribute").GetString() ?? "Color";
        if (attribute == "Bones") return text.Get("Layers.Card.WeightBones", Parameter(node, "bones"));
        string Format(string id) => PointSetTable.EffectiveValue(node, id) is { ValueKind: JsonValueKind.Number } value
            ? value.GetDouble().ToString("0.###", CultureInfo.InvariantCulture) : "?";
        return text.Get("Layers.Card.Weight", attribute, PointSetTable.EffectiveValue(node, "lane").GetString() ?? "x", Format("low"), Format("high"));
    }

    private static string Parameter(GraphNodeSnapshot node, string id) =>
        PointSetTable.EffectiveValue(node, id) is { ValueKind: JsonValueKind.String } value ? value.GetString()?.Trim() ?? "" : "";

    private static string Number(GraphNodeSnapshot node, string id) =>
        PointSetTable.EffectiveValue(node, id) is { ValueKind: JsonValueKind.Number } value
            ? value.GetDouble().ToString("0", CultureInfo.InvariantCulture) : "1";
}
