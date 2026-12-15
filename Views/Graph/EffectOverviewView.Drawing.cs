using Avalonia;
using Avalonia.Controls;
using Avalonia.Controls.Shapes;
using Path = Avalonia.Controls.Shapes.Path;
using Avalonia.Layout;
using Avalonia.Media;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Settings;

namespace LiberaFx.Views.Graph;

// #202: the pieces of the root page that RootFlow decides: Point Set badges, the Field / Topology / Constraint triangles
// (only the connections in use) and the read (solid) / write (dashed) lines between World / Local and Effect.
public partial class EffectOverviewView
{
    private const double TriangleWidth = 236, TriangleHeight = 132, TileWidth = 92, TileHeight = 34;

    private static IBrush ThemeBrush(string key) =>
        Application.Current?.TryGetResource(key, Application.Current.ActualThemeVariant, out var value) == true && value is IBrush brush
            ? brush : Brushes.Gray;

    private static Control Badge(RootPointSet set)
    {
        var text = LocalizationService.Shared;
        var points = set.Source is null ? "—"
            : Services.PointSets.PointSetCardStats.Get(set.Source) is { } stats ? text.Get("Layers.PointSetItemPoints", stats.Points) : "…";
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

    // Field on top, Topology bottom left, Constraint bottom right. An arrow only for a connection the effect uses.
    private static Control Triangle(string prefix, RootTriangle triangle)
    {
        var text = LocalizationService.Shared;
        var canvas = new Canvas { Width = TriangleWidth, Height = TriangleHeight, Name = prefix + "TriangleCanvas" };
        var field = new Point(TriangleWidth / 2, TileHeight / 2);
        var topology = new Point(TileWidth / 2, TriangleHeight - TileHeight / 2);
        var constraint = new Point(TriangleWidth - TileWidth / 2, TriangleHeight - TileHeight / 2);
        var stroke = ThemeBrush("EffectForegroundBrush");
        if (triangle.FieldToTopology && Edge(field, topology, 4) is var (fromField, toTopology))
            canvas.Children.Add(Arrow(prefix + "FieldToTopology", fromField, toTopology, stroke, false, text.Get("Root.FieldToTopology")));
        if (triangle.TopologyToField && Edge(topology, field, 4) is var (fromTopology, toField))
            canvas.Children.Add(Arrow(prefix + "TopologyToField", fromTopology, toField, stroke, false, text.Get("Root.TopologyToField")));
        canvas.Children.Add(Tile(prefix + "FieldTile", text.Get("Root.Field"), triangle.Fields, field, true));
        canvas.Children.Add(Tile(prefix + "TopologyTile", text.Get("Root.Topology"), triangle.Topologies, topology, true));
        // #193 gives Constraint its World / Local form; until then the corner stays empty.
        var empty = Tile(prefix + "ConstraintTile", text.Get("Root.Constraint"), null, constraint, false);
        ToolTip.SetTip(empty, text.Get("Root.ConstraintLater"));
        canvas.Children.Add(empty);
        return canvas;
    }

    private static Control Tile(string name, string title, int? count, Point center, bool active)
    {
        var body = new StackPanel { HorizontalAlignment = HorizontalAlignment.Center, VerticalAlignment = VerticalAlignment.Center };
        body.Children.Add(new TextBlock { Text = title, FontWeight = FontWeight.SemiBold, FontSize = 12, HorizontalAlignment = HorizontalAlignment.Center });
        if (count is { } value)
            body.Children.Add(new TextBlock { Text = value.ToString(System.Globalization.CultureInfo.InvariantCulture), FontSize = 11,
                HorizontalAlignment = HorizontalAlignment.Center });
        var tile = new Border
        {
            Name = name, Width = TileWidth, Height = TileHeight, CornerRadius = new CornerRadius(6), BorderThickness = new Thickness(1),
            Child = body, Opacity = active ? 1 : 0.45
        };
        tile.Bind(Border.BackgroundProperty, new Avalonia.Markup.Xaml.MarkupExtensions.DynamicResourceExtension("EffectWindowBackgroundBrush"));
        tile.Bind(Border.BorderBrushProperty, new Avalonia.Markup.Xaml.MarkupExtensions.DynamicResourceExtension("EffectBorderBrush"));
        if (!active) tile.BorderBrush = Brushes.Transparent;
        Canvas.SetLeft(tile, center.X - TileWidth / 2);
        Canvas.SetTop(tile, center.Y - TileHeight / 2);
        return tile;
    }

    // Read = solid line toward Effect, write = dashed line toward World / Local. Only the ones in use.
    private static Control EffectLines(string prefix, bool reads, bool writes, bool effectOnRight)
    {
        var text = LocalizationService.Shared;
        const double width = 60, height = 44;
        var canvas = new Canvas { Width = width, Height = height, Name = prefix + "EffectLines" };
        var stroke = ThemeBrush("EffectForegroundBrush");
        Point left(double y) => new(4, y);
        Point right(double y) => new(width - 4, y);
        if (reads)
            canvas.Children.Add(Arrow(prefix + "Reads", effectOnRight ? left(12) : right(12), effectOnRight ? right(12) : left(12), stroke, false,
                text.Get("Root.Reads." + prefix)));
        if (writes)
            canvas.Children.Add(Arrow(prefix + "Writes", effectOnRight ? right(32) : left(32), effectOnRight ? left(32) : right(32), stroke, true,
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

    private static Path Arrow(string name, Point from, Point to, IBrush stroke, bool dashed, string tip)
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
        var path = new Path { Name = name, Data = geometry, Stroke = stroke, StrokeThickness = 1.6 };
        if (dashed) path.StrokeDashArray = [4, 3];
        ToolTip.SetTip(path, tip);
        return path;
    }
}
