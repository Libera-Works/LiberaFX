using System.Text.RegularExpressions;
using Avalonia;
using Avalonia.Controls;
using Avalonia.Controls.Documents;
using Avalonia.Data;
using Avalonia.Input;
using Avalonia.Layout;
using Avalonia.Markup.Xaml.MarkupExtensions;
using Avalonia.Media;
using Avalonia.VisualTree;
using LiberaFx.Converter.Language;

namespace LiberaFx.Views.Controls;

/// <summary>#621: the text of a formula in colours: numbers, functions, and values. It lies over a box whose own letters are not seen, and goes with it when the box scrolls.</summary>
internal sealed partial class FormulaInk : TextBlock
{
    public static readonly FontFamily Code = new("Cascadia Mono,Consolas,monospace");
    private readonly TextBox _box;
    private readonly bool _isCode;
    private ScrollViewer? _scroll;
    private IReadOnlyList<(int Start, int Length)> _mistakes = [];

    [GeneratedRegex(@"(?<c>//[^\n]*)|`[^`\n]*`?|'[^'\n]*'?|(?<n>(?:\d+\.?\d*|\.\d+)(?:[eE][-+]?\d+)?)|(?<w>[\p{L}_][\p{L}\p{N}_.]*)(?<f>\s*\()?", RegexOptions.CultureInvariant)]
    private static partial Regex Words();

    /// <param name="isFormula">Whether the text of the box is a formula now; another one is drawn by the box itself.</param>
    /// <param name="lineHeight">For a text with many lines: how high each one is.</param>
    public FormulaInk(TextBox box, Func<string, bool> isFormula, double? lineHeight = null)
    {
        (_box, IsFormula, _isCode) = (box, isFormula, lineHeight is not null);
        if (lineHeight is { } height) LineHeight = height;
        Name = "FormulaInk";
        IsHitTestVisible = false;
        VerticalAlignment = _isCode ? VerticalAlignment.Top : VerticalAlignment.Center;
        TextWrapping = TextWrapping.NoWrap;
        FontFamily = Code;
        Bind(FontSizeProperty, new Binding(nameof(box.FontSize)) { Source = box });
        Bind(ForegroundProperty, new DynamicResourceExtension("EffectForegroundBrush"));
        box.PropertyChanged += (_, e) =>
        {
            if (e.Property == TextBox.TextProperty || e.Property == InputElement.IsFocusedProperty || e.Property == TextBox.PaddingProperty) Show();
        };
        box.TemplateApplied += (_, e) =>
        {
            _scroll = e.NameScope.Find<ScrollViewer>("PART_ScrollViewer");
            if (_scroll is not null) _scroll.ScrollChanged += (_, _) => Place();
        };
        Show();
    }

    private Func<string, bool> IsFormula { get; }

    public void Show()
    {
        var text = _box.Text ?? "";
        IsVisible = IsFormula(text);
        Inlines?.Clear();
        if (!IsVisible) return;
        // At rest the text ends with an ellipsis when it is too long; while somebody types, it goes with the caret.
        TextTrimming = _isCode || _box.IsFocused ? TextTrimming.None : TextTrimming.CharacterEllipsis;
        Write(Inlines ??= [], text);
        Place();
    }

    /// <summary>The same colours for a text that no box has.</summary>
    internal static void Write(InlineCollection inlines, string text)
    {
        var at = 0;
        foreach (Match word in Words().Matches(text))
        {
            if (word.Index > at) inlines.Add(new Run(text[at..word.Index]));
            if (word.Groups["c"].Success) Add(inlines, word.Value, "FormulaCommentBrush");
            else if (word.Groups["n"].Success) Add(inlines, word.Value, "FormulaNumberBrush");
            else if (word.Value == "output" && IsLineStart(text, word.Index) || word.Value == "input" && text[..word.Index].TrimEnd().EndsWith(':')) inlines.Add(new Run(word.Value));
            else if (word.Groups["w"].Success && IsTypeOfInput(text, word.Index)) inlines.Add(new Run(word.Value));
            else if (word.Groups["w"] is { Success: true } name)
            {
                Add(inlines, name.Value, word.Groups["f"].Success ? "FormulaFunctionBrush" : "FormulaValueBrush");
                if (word.Groups["f"].Success) inlines.Add(new Run(word.Groups["f"].Value));
            }
            else Add(inlines, word.Value, "FormulaValueBrush");
            at = word.Index + word.Length;
        }
        if (at < text.Length) inlines.Add(new Run(text[at..]));
    }

    // These words are signs of the line and no values, so they have no colour.
    private static bool IsLineStart(string text, int at) => at == 0 || text[(text.LastIndexOf('\n', at - 1) + 1)..at].Trim().Length == 0;
    private static bool IsTypeOfInput(string text, int at)
    {
        var before = text.AsSpan(0, at).TrimEnd(' ');
        return before.EndsWith("input", StringComparison.Ordinal) && before[..^5].TrimEnd(' ').EndsWith(":", StringComparison.Ordinal);
    }

    /// <summary>What has a wave under it.</summary>
    public IReadOnlyList<(int Start, int Length)> Mistakes
    {
        get => _mistakes;
        set { _mistakes = value; InvalidateVisual(); }
    }

    protected override void RenderTextLayout(DrawingContext context, Point origin)
    {
        base.RenderTextLayout(context, origin);
        if (_mistakes.Count == 0 || !this.TryFindResource("FormulaMistakeBrush", ActualThemeVariant, out var found) || found is not IBrush brush) return;
        var pen = new Pen(brush, 1.2);
        foreach (var (start, length) in _mistakes)
            foreach (var place in TextLayout.HitTestTextRange(start, length))
            {
                var wave = new StreamGeometry();
                using (var draw = wave.Open())
                {
                    var (x, y) = (origin.X + place.Left, origin.Y + place.Bottom - 3);
                    draw.BeginFigure(new(x, y), false);
                    for (var step = 1; step * 3 <= Math.Max(6, place.Width); step++) draw.LineTo(new(x + step * 3, y + (step % 2 == 0 ? 0 : 2.5)));
                    draw.EndFigure(false);
                }
                context.DrawGeometry(null, pen, wave);
            }
    }

    private static void Add(InlineCollection inlines, string text, string brush)
    {
        var run = new Run(text);
        run.Bind(TextElement.ForegroundProperty, new DynamicResourceExtension(brush));
        inlines.Add(run);
    }

    private void Place()
    {
        if (_isCode)
        {
            Margin = new Thickness(_box.Padding.Left - (_scroll?.Offset.X ?? 0), _box.Padding.Top, -100000, 0);
            return;
        }
        var scrolled = _box.IsFocused ? _scroll?.Offset.X ?? 0 : 0;
        var padding = _box.Padding;
        Margin = new Thickness(padding.Left + 1 - scrolled, 0, _box.IsFocused ? -100000 : padding.Right + 1, 0);
    }
}
