using System.Globalization;
using Avalonia;
using Avalonia.Media;
using Avalonia.Threading;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Figures;
using LiberaFx.Services.Settings;
using LiberaFx.Views.Controls;

namespace LiberaFx.Views.Graph;

/// <summary>#362: draws the figures of a comment, one below the other, in the colours of the theme.</summary>
internal sealed class CommentFigureView : EditorCanvas
{
    private const double Room = 8, Gap = 8;
    private IReadOnlyList<CommentFigure> _figures = [];
    private Dictionary<FigureItem, IReadOnlyList<(double X, double Y)>> _plots = [];
    private int _asked;

    /// <summary>The height of one figure for its width.</summary>
    private const double Shape = .75;

    /// <summary>What the plots gave, for tests.</summary>
    internal IReadOnlyDictionary<FigureItem, IReadOnlyList<(double X, double Y)>> Plots => _plots;

    /// <summary>Shows other figures. The plots come a moment later; opening a graph does not wait for them.</summary>
    public async void Show(IReadOnlyList<CommentFigure> figures)
    {
        var asked = ++_asked;
        (_figures, _plots) = (figures, []);
        IsVisible = figures.Count > 0;
        InvalidateMeasure();
        InvalidateVisual();
        var plots = figures.SelectMany(figure => figure.Items.Where(item => item.Shape == FigureShape.Plot).Select(item => (Item: item, X: figure.X!.Value))).ToArray();
        if (plots.Length == 0) return;
        var made = await Task.WhenAll(plots.Select(plot => FigurePlot.SampleAsync(plot.Item.Text, plot.X.From, plot.X.To)));
        Dispatcher.UIThread.VerifyAccess();
        if (asked != _asked) return;
        var found = new Dictionary<FigureItem, IReadOnlyList<(double X, double Y)>>(ReferenceEqualityComparer.Instance);
        foreach (var (plot, places) in plots.Zip(made)) if (places is not null) found[plot.Item] = places;
        _plots = found;
        InvalidateVisual();
    }

    protected override Size MeasureOverride(Size available)
    {
        var width = double.IsFinite(available.Width) ? available.Width : 160;
        // All figures stay inside the comment: in a low one they are lower.
        return new(width, _figures.Count == 0 ? 0 : Math.Min(available.Height, _figures.Count * (width * Shape + Gap) - Gap));
    }

    public override void Render(DrawingContext context)
    {
        base.Render(context);
        var height = (Bounds.Height + Gap) / Math.Max(1, _figures.Count) - Gap;
        if (height < 4 * Room) return; // no room for a line
        for (var index = 0; index < _figures.Count; index++)
            Draw(context, _figures[index], new Rect(0, index * (height + Gap), Bounds.Width, height));
    }

    private IReadOnlyList<(double X, double Y)> Places(FigureItem item) => item.Shape == FigureShape.Plot ? _plots.GetValueOrDefault(item) ?? [] : item.Places;

    private static ImmutableRange Around(IEnumerable<double> values)
    {
        var (low, high) = (double.PositiveInfinity, double.NegativeInfinity);
        foreach (var value in values.Where(double.IsFinite)) (low, high) = (Math.Min(low, value), Math.Max(high, value));
        return low > high ? new(0, 1) : high - low < 1e-9 ? new(low - .5, high + .5) : new(low, high);
    }

    private readonly record struct ImmutableRange(double From, double To)
    {
        public double Length => To - From;
    }

    private void Draw(DrawingContext context, CommentFigure figure, Rect place)
    {
        context.DrawRectangle(Ground("EffectSurfaceBrush"), null, place, 3, 3);
        var all = figure.Items.SelectMany(Places).ToArray();
        var x = figure.X is { } wide ? new ImmutableRange(wide.From, wide.To) : Around(all.Select(point => point.X));
        var y = figure.Y is { } tall ? new ImmutableRange(tall.From, tall.To) : Around(all.Select(point => point.Y));
        var inner = place.Deflate(Room);
        var line = Text("0", Brushes.Gray, caption: true).Height;
        if (figure.Title.Length > 0)
        {
            context.DrawText(Fitted(figure.Title, Ink("CurveLabel"), inner.Width), inner.TopLeft);
            inner = inner.WithHeight(Math.Max(1, inner.Height - line - 2)).Translate(new(0, line + 2));
        }
        // The labels have rows of their own above the picture, so that no line crosses them.
        var (right, rows) = (0d, 0);
        foreach (var item in figure.Items.Where(item => item.Label.Length > 0))
        {
            var label = Fitted(item.Label, Brush(item.Color), inner.Width);
            if (rows == 0 || right + label.Width > inner.Width)
            {
                if (rows == 2 || inner.Height < 3 * line) break;
                (right, rows) = (0, rows + 1);
                inner = inner.WithHeight(inner.Height - line - 2).Translate(new(0, line + 2));
            }
            context.DrawText(label, new(inner.X + right, inner.Y - line - 2));
            right += label.Width + 10;
        }
        if (figure.Axes)
        {
            // The numbers of the ends of both axes, outside the lines.
            var (low, high) = (Text(Written(y.From), Ink("CurveLabel"), true), Text(Written(y.To), Ink("CurveLabel"), true));
            var left = Math.Min(inner.Width / 2, Math.Max(low.Width, high.Width) + 4);
            inner = new Rect(inner.X + left, inner.Y, inner.Width - left, Math.Max(1, inner.Height - line - 2));
            context.DrawText(high, new(inner.X - high.Width - 4, inner.Y));
            context.DrawText(low, new(inner.X - low.Width - 4, inner.Bottom - low.Height));
            var (first, last) = (Text(Written(x.From), Ink("CurveLabel"), true), Text(Written(x.To), Ink("CurveLabel"), true));
            context.DrawText(first, new(inner.X, inner.Bottom + 2));
            context.DrawText(last, new(inner.Right - last.Width, inner.Bottom + 2));
        }
        var (scaleX, scaleY) = (inner.Width / x.Length, inner.Height / y.Length);
        if (figure.Equal) scaleX = scaleY = Math.Min(scaleX, scaleY);
        var centre = inner.Center;
        Point At((double X, double Y) point) => new(centre.X + (point.X - x.From - x.Length / 2) * scaleX, centre.Y - (point.Y - y.From - y.Length / 2) * scaleY);
        if (figure.Axes)
        {
            context.DrawLine(InkPen("CurveAxis"), inner.BottomLeft, inner.BottomRight);
            context.DrawLine(InkPen("CurveAxis"), inner.TopLeft, inner.BottomLeft);
            if (y is { From: < 0, To: > 0 }) context.DrawLine(InkPen("CurveGrid"), At((x.From, 0)), At((x.To, 0)));
            if (x is { From: < 0, To: > 0 }) context.DrawLine(InkPen("CurveGrid"), At((0, y.From)), At((0, y.To)));
        }
        using (context.PushClip(inner.Inflate(2)))
            foreach (var item in figure.Items) DrawItem(context, item, Places(item), At, inner);
    }

    private void DrawItem(DrawingContext context, FigureItem item, IReadOnlyList<(double X, double Y)> places, Func<(double X, double Y), Point> at, Rect inner)
    {
        var brush = Brush(item.Color);
        var pen = new Pen(brush, 1.5, lineJoin: PenLineJoin.Round);
        switch (item.Shape)
        {
            case FigureShape.Points:
                foreach (var place in places) context.DrawEllipse(brush, null, at(place), places.Count > 64 ? 1.5 : 2.5, places.Count > 64 ? 1.5 : 2.5);
                break;
            case FigureShape.Text:
                var words = Fitted(item.Text, brush, inner.Width);
                // Above its place, and all of it in the picture.
                var corner = at(places[0]) - new Point(words.Width / 2, words.Height + 3);
                context.DrawText(words, new(Math.Clamp(corner.X, inner.X, Math.Max(inner.X, inner.Right - words.Width)), Math.Clamp(corner.Y, inner.Y, Math.Max(inner.Y, inner.Bottom - words.Height))));
                break;
            default:
                var line = new StreamGeometry();
                using (var draw = line.Open())
                {
                    var open = false;
                    foreach (var place in places)
                    {
                        // A pole of a plot: the line ends and begins again.
                        if (!double.IsFinite(place.Y) || Math.Abs(at(place).Y) > 1e6) { if (open) draw.EndFigure(false); open = false; continue; }
                        if (open) draw.LineTo(at(place));
                        else { draw.BeginFigure(at(place), false); open = true; }
                    }
                    if (open) draw.EndFigure(false);
                }
                context.DrawGeometry(null, pen, line);
                if (item.Shape == FigureShape.Arrow) Head(context, pen, at(places[0]), at(places[1]));
                break;
        }
    }

    private static void Head(DrawingContext context, IPen pen, Point from, Point to)
    {
        var way = (Vector)(from - to);
        if (way.Length < 1) return;
        way = way.Normalize() * 6;
        var side = new Vector(-way.Y, way.X) * .6;
        context.DrawLine(pen, to, to + way + side);
        context.DrawLine(pen, to, to + way - side);
    }

    private FormattedText Fitted(string text, IBrush brush, double width)
    {
        var drawn = Text(text, brush, caption: true);
        (drawn.MaxTextWidth, drawn.MaxLineCount, drawn.Trimming) = (Math.Max(8, width), 1, TextTrimming.CharacterEllipsis);
        return drawn;
    }

    private IBrush Brush(string color) => color switch
    {
        "red" => Ground("FormulaAxisXBrush"), "green" => Ground("FormulaAxisYBrush"), "blue" => Ground("FormulaAxisZBrush"), "grey" => Ground("FormulaAxisWBrush"), _ => Ink("CurveLine")
    };

    private static string Written(double value) => value.ToString("0.###", CultureInfo.InvariantCulture);
}
