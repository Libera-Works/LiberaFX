using Avalonia;
using Avalonia.Controls;
using Avalonia.Layout;
using Avalonia.Media;
using Avalonia.Media.TextFormatting;
using Avalonia.Utilities;

namespace LiberaFx.Views.Controls;

/// <summary>
/// #612: the text of a Code node in its colours, over a box whose own letters are not seen. Each line is drawn by itself and stays while its text does: with one layout for the whole text, a letter in a text of
/// 200 lines took longer than somebody needs to type the next one.
/// </summary>
internal sealed class CodeInk : Control
{
    private static readonly Typeface Letters = new(FormulaInk.Code);
    private readonly TextBox _box;
    private readonly double _lineHeight, _size;
    private (string Text, TextLayout Layout)[] _lines = [];
    private ScrollViewer? _scroll;
    private IReadOnlyList<(int Start, int Length)> _mistakes = [];

    public CodeInk(TextBox box, double lineHeight, double size)
    {
        (_box, _lineHeight, _size) = (box, lineHeight, size);
        Name = "CodeInk";
        IsHitTestVisible = false;
        VerticalAlignment = VerticalAlignment.Top;
        box.PropertyChanged += (_, e) => { if (e.Property == TextBox.TextProperty) Show(); };
        box.TemplateApplied += (_, e) =>
        {
            _scroll = e.NameScope.Find<ScrollViewer>("PART_ScrollViewer");
            if (_scroll is not null) _scroll.ScrollChanged += (_, _) => Place();
            FormulaInk.FollowComposing(box, e, Show);
        };
        // Other colours: every line anew.
        ResourcesChanged += (_, _) => Again();
        ActualThemeVariantChanged += (_, _) => Again();
        Place();
    }

    /// <summary>What has a wave under it, by its place in the whole text.</summary>
    public IReadOnlyList<(int Start, int Length)> Mistakes
    {
        get => _mistakes;
        set { _mistakes = value; InvalidateVisual(); }
    }

    private void Again()
    {
        foreach (var line in _lines) line.Layout.Dispose();
        _lines = [];
        Show();
    }

    public void Show()
    {
        IsVisible = !_box.Classes.Contains("composing");
        if (!IsVisible || VisualRoot is null) return;
        var texts = (_box.Text ?? "").Split('\n');
        // The lines above and below what was typed are the same ones.
        var (first, last) = (0, 0);
        while (first < texts.Length && first < _lines.Length && _lines[first].Text == texts[first]) first++;
        while (last < texts.Length - first && last < _lines.Length - first && _lines[^(last + 1)].Text == texts[^(last + 1)]) last++;
        var lines = new (string, TextLayout)[texts.Length];
        Array.Copy(_lines, lines, first);
        Array.Copy(_lines, _lines.Length - last, lines, lines.Length - last, last);
        for (var index = first; index < _lines.Length - last; index++) _lines[index].Layout.Dispose();
        for (var index = first; index < texts.Length - last; index++) lines[index] = (texts[index], Line(texts[index]));
        _lines = lines;
        InvalidateMeasure();
        InvalidateVisual();
    }

    private IBrush Brush(string name) => this.TryFindResource(name, ActualThemeVariant, out var found) && found is IBrush brush ? brush : Brushes.Gray;

    private TextLayout Line(string text) => new(text, Letters, _size, Brush("EffectForegroundBrush"), lineHeight: _lineHeight, textStyleOverrides:
        [.. FormulaInk.Parts(text, isCode: true).Select(part => new ValueSpan<TextRunProperties>(part.Start, part.Length, new GenericTextRunProperties(Letters, _size, foregroundBrush: Brush(part.Brush))))]);

    protected override void OnAttachedToVisualTree(VisualTreeAttachmentEventArgs e)
    {
        base.OnAttachedToVisualTree(e);
        Again();
    }

    protected override Size MeasureOverride(Size available) => new(_lines.Length == 0 ? 0 : _lines.Max(line => line.Layout.WidthIncludingTrailingWhitespace), _lines.Length * _lineHeight);

    public override void Render(DrawingContext context)
    {
        var start = 0;
        Pen? pen = null;
        for (var index = 0; index < _lines.Length; index++)
        {
            var (text, layout) = _lines[index];
            var top = index * _lineHeight;
            layout.Draw(context, new Point(0, top));
            foreach (var mistake in _mistakes)
            {
                if (mistake.Start < start || mistake.Start > start + text.Length) continue;
                foreach (var place in layout.HitTestTextRange(mistake.Start - start, mistake.Length))
                    Wave(context, pen ??= new Pen(Brush("FormulaMistakeBrush"), 1.2), place.Left, top + place.Bottom - 3, place.Width);
            }
            start += text.Length + 1;
        }
    }

    private static void Wave(DrawingContext context, Pen pen, double x, double y, double width)
    {
        var wave = new StreamGeometry();
        using (var draw = wave.Open())
        {
            draw.BeginFigure(new(x, y), false);
            for (var step = 1; step * 3 <= Math.Max(6, width); step++) draw.LineTo(new(x + step * 3, y + (step % 2 == 0 ? 0 : 2.5)));
            draw.EndFigure(false);
        }
        context.DrawGeometry(null, pen, wave);
    }

    private void Place() => Margin = new Thickness(_box.Padding.Left - (_scroll?.Offset.X ?? 0), _box.Padding.Top, -100000, 0);
}
