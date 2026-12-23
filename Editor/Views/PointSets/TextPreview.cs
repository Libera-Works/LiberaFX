using Avalonia;
using Avalonia.Controls;
using Avalonia.Media;
using LiberaFx.Converter.Cpu;

namespace LiberaFx.Views.PointSets;

/// <summary>Draws the letters that a Text card would hold (#116), from their curves: what one sees here is what gives the points.</summary>
internal sealed class TextPreview : Control
{
    private const double LineStep = 1.2, NoLetter = 0.6, Edge = 12;
    private TextCurves? _letters;

    public TextCurves? Letters
    {
        get => _letters;
        set { _letters = value; InvalidateVisual(); }
    }

    public override void Render(DrawingContext context)
    {
        context.FillRectangle(Brush("EffectSurfaceBrush", Brushes.Transparent), new Rect(Bounds.Size));
        if (_letters is not { Lines.Count: > 0 } letters) return;
        double Advance(int index) => letters.Letters[index] is { State: TextLetterState.Drawn } letter ? (double)letter.Advance / TextCurves.Em : NoLetter;
        var wide = Math.Max(0.5, letters.Lines.Max(line => line.Sum(Advance)));
        var tall = (letters.Lines.Count - 1) * LineStep + 1.3;
        var size = Math.Min((Bounds.Width - 2 * Edge) / wide, (Bounds.Height - 2 * Edge) / tall);
        if (!(size > 0)) return;
        size = Math.Min(size, 160);
        var top = (Bounds.Height - tall * size) / 2;
        var ink = Brush("EffectForegroundBrush", Brushes.Gray);
        var wrong = new Pen(Brush("EffectErrorBrush", Brushes.Red), 1.5);
        using var clip = context.PushClip(new Rect(Bounds.Size));
        for (var line = 0; line < letters.Lines.Count; line++)
        {
            var pen = (Bounds.Width - letters.Lines[line].Sum(Advance) * size) / 2;
            var ground = top + (1 + line * LineStep) * size;
            foreach (var index in letters.Lines[line])
            {
                var letter = letters.Letters[index];
                if (letter.State != TextLetterState.Drawn)
                    context.DrawRectangle(null, wrong, new Rect(pen + size * .06, ground - size * .7, size * (NoLetter - .12), size * .7));
                else if (letter.Curves.Count > 0) context.DrawGeometry(ink, null, Shape(letter, pen, ground, size / TextCurves.Em));
                pen += Advance(index) * size;
            }
        }
    }

    private static StreamGeometry Shape(TextCurves.Letter letter, double x, double y, double scale)
    {
        var geometry = new StreamGeometry();
        using var drawing = geometry.Open();
        drawing.SetFillRule(FillRule.NonZero);
        Point At(double px, double py) => new(x + px * scale, y - py * scale);
        foreach (var knots in letter.Curves)
        {
            drawing.BeginFigure(At(knots[0].X, knots[0].Y), true);
            for (var i = 0; i < knots.Count; i++)
            {
                var (from, to) = (knots[i], knots[(i + 1) % knots.Count]);
                drawing.CubicBezierTo(At(from.X + from.LeaveX, from.Y + from.LeaveY), At(to.X + to.ArriveX, to.Y + to.ArriveY), At(to.X, to.Y));
            }
            drawing.EndFigure(true);
        }
        return geometry;
    }

    private IBrush Brush(string name, IBrush other) => this.TryFindResource(name, ActualThemeVariant, out var value) && value is IBrush brush ? brush : other;
}
