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
    private ScrollViewer? _scroll;

    [GeneratedRegex(@"`[^`]*`?|'[^']*'?|(?<n>(?:\d+\.?\d*|\.\d+)(?:[eE][-+]?\d+)?)|(?<w>[\p{L}_][\p{L}\p{N}_.]*)(?<f>\s*\()?", RegexOptions.CultureInvariant)]
    private static partial Regex Words();

    /// <param name="isFormula">Whether the text of the box is a formula now; another one is drawn by the box itself.</param>
    public FormulaInk(TextBox box, Func<string, bool> isFormula)
    {
        (_box, IsFormula) = (box, isFormula);
        Name = "FormulaInk";
        IsHitTestVisible = false;
        VerticalAlignment = VerticalAlignment.Center;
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
        TextTrimming = _box.IsFocused ? TextTrimming.None : TextTrimming.CharacterEllipsis;
        Inlines ??= [];
        var at = 0;
        foreach (Match word in Words().Matches(text))
        {
            if (word.Index > at) Inlines.Add(new Run(text[at..word.Index]));
            if (word.Groups["n"].Success) Add(word.Value, "FormulaNumberBrush");
            else if (word.Groups["w"] is { Success: true } name)
            {
                Add(name.Value, word.Groups["f"].Success ? "FormulaFunctionBrush" : "FormulaValueBrush");
                if (word.Groups["f"].Success) Inlines.Add(new Run(word.Groups["f"].Value));
            }
            else Add(word.Value, "FormulaValueBrush");
            at = word.Index + word.Length;
        }
        if (at < text.Length) Inlines.Add(new Run(text[at..]));
        Place();
    }

    private void Add(string text, string brush)
    {
        var run = new Run(text);
        run.Bind(TextElement.ForegroundProperty, new DynamicResourceExtension(brush));
        Inlines!.Add(run);
    }

    private void Place()
    {
        var scrolled = _box.IsFocused ? _scroll?.Offset.X ?? 0 : 0;
        var padding = _box.Padding;
        Margin = new Thickness(padding.Left + 1 - scrolled, 0, _box.IsFocused ? -100000 : padding.Right + 1, 0);
    }
}
