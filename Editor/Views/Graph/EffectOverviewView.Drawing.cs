using Avalonia;
using Avalonia.Automation;
using Avalonia.Automation.Peers;
using Avalonia.Controls;
using Avalonia.Controls.Shapes;
using Path = Avalonia.Controls.Shapes.Path;
using Avalonia.Layout;
using Avalonia.Media;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;

namespace LiberaFx.Views.Graph;

// #202: the pieces of the root page that RootFlow decides: Point Set badges, the Field / Topology / Constraint triangles
// and the read (solid) / write (dashed) lines between World / Local and Effect. #245: every possible connection is drawn,
// faint; the ones the effect uses are strong (class "used"). Each tile holds its name, count and Edit button.
public partial class EffectOverviewView
{
    private const double TriangleWidth = 240, TriangleHeight = 196, TileWidth = 104, TileHeight = 72;

    /// <summary>A triangle tile's Edit button: the graph tag it opens, its control name, tooltip key and whether it is enabled.</summary>
    private sealed record TileEdit(string Tag, string Name, string TipKey, bool Enabled);

    private static IBrush ThemeBrush(string key) =>
        Application.Current?.TryGetResource(key, Application.Current.ActualThemeVariant, out var value) == true && value is IBrush brush
            ? brush : Brushes.Gray;

    private static Control Badge(RootPointSet set)
    {
        var text = LocalizationService.Shared;
        var points = set.Source is null ? "—"
            : Services.PointSets.PointSetCardStats.Get(set.Source) is { } stats ? stats.Error is null ? text.Get("Layers.PointSetItemPoints", stats.Points) : "—" : "…";
        var row = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 6 };
        row.Children.Add(new TextBlock { Text = set.Name, FontWeight = FontWeight.SemiBold, VerticalAlignment = VerticalAlignment.Center });
        var badge = new Border
        {
            Padding = new Thickness(6, 1), CornerRadius = new CornerRadius(8), BorderThickness = new Thickness(1),
            Child = new TextBlock { Text = text.Get("Root.Origin." + set.Origin), FontSize = 11 }
        };
        badge.Bind(Border.BorderBrushProperty, new Avalonia.Markup.Xaml.MarkupExtensions.DynamicResourceExtension("EffectMutedForegroundBrush"));
        row.Children.Add(badge);
        var count = new TextBlock { Text = points, FontSize = 11, VerticalAlignment = VerticalAlignment.Center };
        count.Bind(TextBlock.ForegroundProperty, new Avalonia.Markup.Xaml.MarkupExtensions.DynamicResourceExtension("EffectMutedForegroundBrush"));
        row.Children.Add(count);
        return new Border { Name = "PointSetBadge_" + set.Name, Child = row, Margin = new Thickness(0, 0, 14, 4) };
    }

    // Field on top, Topology bottom left, Constraint bottom right. Every arrow always shows; the used ones are strong. A
    // Constraint never writes a Field, so that side has one arrow (#193).
    private Control Triangle(string prefix, RootTriangle triangle, IReadOnlyDictionary<string, (NotDrawnState? State, Action Open)> notDrawn, TileEdit fieldEdit, TileEdit topologyEdit, TileEdit constraintEdit)
    {
        var text = LocalizationService.Shared;
        var canvas = new Canvas { Width = TriangleWidth, Height = TriangleHeight, Name = prefix + "TriangleCanvas" };
        var field = new Point(TriangleWidth / 2, TileHeight / 2);
        var topology = new Point(TileWidth / 2, TriangleHeight - TileHeight / 2);
        var constraint = new Point(TriangleWidth - TileWidth / 2, TriangleHeight - TileHeight / 2);
        var (fromField, toTopology) = Edge(field, topology, 4);
        canvas.Children.Add(Arrow(prefix + "FieldToTopology", fromField, toTopology, triangle.FieldToTopology, false, text.Get("Root.FieldToTopology")));
        var (fromTopology, toField) = Edge(topology, field, 4);
        canvas.Children.Add(Arrow(prefix + "TopologyToField", fromTopology, toField, triangle.TopologyToField, false, text.Get("Root.TopologyToField")));
        canvas.Children.Add(Tile(prefix + "FieldTile", text.Get("Root.Field"), triangle.Fields, field, EditButton(fieldEdit), notDrawn[prefix + "Field"]));
        canvas.Children.Add(Tile(prefix + "TopologyTile", text.Get("Root.Topology"), triangle.Topologies, topology, EditButton(topologyEdit), notDrawn[prefix + "Topology"]));
        var (toConstraint, atConstraint) = Edge(topology, constraint, 4);
        canvas.Children.Add(Arrow(prefix + "TopologyToConstraint", toConstraint, atConstraint, triangle.TopologyToConstraint, false, text.Get("Root.TopologyToConstraint")));
        var (fromConstraint, backToTopology) = Edge(constraint, topology, 4);
        canvas.Children.Add(Arrow(prefix + "ConstraintToTopology", fromConstraint, backToTopology, triangle.ConstraintToTopology, false, text.Get("Root.ConstraintToTopology")));
        var (downFromField, intoConstraint) = Edge(field, constraint, 0);
        canvas.Children.Add(Arrow(prefix + "FieldToConstraint", downFromField, intoConstraint, triangle.FieldToConstraint, false, text.Get("Root.FieldToConstraint")));
        canvas.Children.Add(Tile(prefix + "ConstraintTile", text.Get("Root.Constraint"), triangle.Constraints, constraint, EditButton(constraintEdit), (null, () => { })));
        return canvas;
    }

    private Button EditButton(TileEdit edit)
    {
        var button = new Button
        {
            Name = edit.Name, Tag = edit.Tag, Content = LocalizationService.Shared.Get("Root.Edit"), IsEnabled = edit.Enabled,
            FontSize = 11, Padding = new Thickness(10, 1), MinHeight = 0, HorizontalAlignment = HorizontalAlignment.Center
        };
        ToolTip.SetTip(button, LocalizationService.Shared.Get(edit.TipKey));
        button.Click += OnEditGraphClick;
        return button;
    }

    // A tile: name, count and Edit button.
    private static Control Tile(string name, string title, int count, Point center, Button edit, (NotDrawnState? State, Action Open) notDrawn)
    {
        var body = new StackPanel { HorizontalAlignment = HorizontalAlignment.Center, VerticalAlignment = VerticalAlignment.Center, Spacing = 2 };
        var mark = new Controls.NotDrawnMark { Name = name + "NotDrawn", State = notDrawn.State };
        mark.Open += (_, _) => notDrawn.Open();
        body.Children.Add(new StackPanel
        {
            Orientation = Orientation.Horizontal, HorizontalAlignment = HorizontalAlignment.Center,
            Children = { mark, new TextBlock { Text = title, FontWeight = FontWeight.SemiBold, FontSize = 12, VerticalAlignment = VerticalAlignment.Center } }
        });
        body.Children.Add(new TextBlock { Text = count.ToString(System.Globalization.CultureInfo.InvariantCulture), FontSize = 11,
            HorizontalAlignment = HorizontalAlignment.Center });
        body.Children.Add(edit);
        var tile = new Border
        {
            Name = name, Width = TileWidth, Height = TileHeight, CornerRadius = new CornerRadius(6), BorderThickness = new Thickness(1),
            Child = body
        };
        tile.Bind(Border.BackgroundProperty, new Avalonia.Markup.Xaml.MarkupExtensions.DynamicResourceExtension(notDrawn.State is null ? "EffectWindowBackgroundBrush" : "EffectNodeNotDrawnBrush"));
        tile.Bind(Border.BorderBrushProperty, new Avalonia.Markup.Xaml.MarkupExtensions.DynamicResourceExtension("EffectBorderBrush"));
        if (notDrawn.State is not null)
            tile.Bind(Avalonia.Controls.Documents.TextElement.ForegroundProperty, new Avalonia.Markup.Xaml.MarkupExtensions.DynamicResourceExtension("EffectNodeNotDrawnTextBrush"));
        Canvas.SetLeft(tile, center.X - TileWidth / 2);
        Canvas.SetTop(tile, center.Y - TileHeight / 2);
        return tile;
    }

    // The Effect card's line for one kind of node: its display name and how many there are, muted when there are none.
    private static Control CountLine(string kind, int count, string? nameKey = null)
    {
        var definition = GraphNodeDefinition.Find(new GraphNodeKind(kind))!;
        var name = LocalizationService.Shared.GetNodeLabel(nameKey ?? definition.DisplayNameKey, definition.Name);
        var number = count.ToString(System.Globalization.CultureInfo.InvariantCulture);
        var row = new Grid { ColumnDefinitions = new("*,Auto"), ColumnSpacing = 8 };
        foreach (var (text, column) in new[] { (name, 0), (number, 1) })
        {
            var block = new TextBlock { Text = text, FontSize = 12, FontWeight = FontWeight.SemiBold, TextTrimming = TextTrimming.CharacterEllipsis };
            if (count == 0) block.Bind(TextBlock.ForegroundProperty, new Avalonia.Markup.Xaml.MarkupExtensions.DynamicResourceExtension("EffectMutedForegroundBrush"));
            // A screen reader reads the line as one.
            AutomationProperties.SetAccessibilityView(block, AccessibilityView.Raw);
            Grid.SetColumn(block, column);
            row.Children.Add(block);
        }
        var line = new Border { Name = "EffectCount_" + kind, Padding = new Thickness(10, 4), CornerRadius = new CornerRadius(6), BorderThickness = new Thickness(1), Child = row };
        line.Classes.Set("none", count == 0);
        line.Bind(Border.BackgroundProperty, new Avalonia.Markup.Xaml.MarkupExtensions.DynamicResourceExtension("EffectWindowBackgroundBrush"));
        line.Bind(Border.BorderBrushProperty, new Avalonia.Markup.Xaml.MarkupExtensions.DynamicResourceExtension("EffectBorderBrush"));
        AutomationProperties.SetName(line, $"{name}: {number}");
        AutomationProperties.SetControlTypeOverride(line, AutomationControlType.Text);
        AutomationProperties.SetAccessibilityView(line, AccessibilityView.Content);
        return line;
    }

    // Read = solid line toward Effect, write = dashed line toward World / Local. Both always show; the used ones are strong.
    private static Control EffectLines(string prefix, bool reads, bool writes, bool effectOnRight)
    {
        var text = LocalizationService.Shared;
        const double width = 60, height = 44;
        var canvas = new Canvas { Width = width, Height = height, Name = prefix + "EffectLines" };
        Point left(double y) => new(4, y);
        Point right(double y) => new(width - 4, y);
        canvas.Children.Add(Arrow(prefix + "Reads", effectOnRight ? left(12) : right(12), effectOnRight ? right(12) : left(12), reads, false,
            text.Get("Root.Reads." + prefix)));
        canvas.Children.Add(Arrow(prefix + "Writes", effectOnRight ? right(32) : left(32), effectOnRight ? left(32) : right(32), writes, true,
            text.Get("Root.Writes." + prefix)));
        return canvas;
    }

    // A line between two tile centres, cut at the tile edges and moved sideways by `across` (so both directions show).
    private static (Point From, Point To) Edge(Point from, Point to, double across)
    {
        var dx = to.X - from.X;
        var dy = to.Y - from.Y;
        var length = Math.Max(1e-6, Math.Sqrt(dx * dx + dy * dy));
        var (ux, uy) = (dx / length, dy / length);
        var cut = Math.Min(Math.Abs(ux) > 1e-6 ? TileWidth / 2 / Math.Abs(ux) : double.MaxValue,
            Math.Abs(uy) > 1e-6 ? TileHeight / 2 / Math.Abs(uy) : double.MaxValue) + 3;
        var (px, py) = (-uy * across, ux * across);
        return (new Point(from.X + ux * cut + px, from.Y + uy * cut + py), new Point(to.X - ux * cut + px, to.Y - uy * cut + py));
    }

    // A used arrow is strong (class "used"); an unused one is drawn faint in the muted colour.
    private static Path Arrow(string name, Point from, Point to, bool used, bool dashed, string tip)
    {
        var dx = to.X - from.X;
        var dy = to.Y - from.Y;
        var length = Math.Max(1e-6, Math.Sqrt(dx * dx + dy * dy));
        var (ux, uy) = (dx / length, dy / length);
        const double head = 7;
        var a = new Point(to.X - ux * head - uy * head * 0.6, to.Y - uy * head + ux * head * 0.6);
        var b = new Point(to.X - ux * head + uy * head * 0.6, to.Y - uy * head - ux * head * 0.6);
        var geometry = new StreamGeometry();
        using (var context = geometry.Open())
        {
            context.BeginFigure(from, false);
            context.LineTo(to);
            context.EndFigure(false);
            context.BeginFigure(a, false);
            context.LineTo(to);
            context.LineTo(b);
            context.EndFigure(false);
        }
        var path = new Path
        {
            Name = name, Data = geometry, Stroke = ThemeBrush(used ? "EffectForegroundBrush" : "EffectMutedForegroundBrush"),
            StrokeThickness = used ? 1.8 : 1.2, Opacity = used ? 1 : 0.35
        };
        path.Classes.Set("used", used);
        if (dashed) path.StrokeDashArray = [4, 3];
        ToolTip.SetTip(path, tip);
        return path;
    }
}
