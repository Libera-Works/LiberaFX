using System.Text.RegularExpressions;
using Avalonia;
using Avalonia.Controls;
using Avalonia.Controls.Documents;
using Avalonia.Controls.Presenters;
using Avalonia.Controls.Primitives;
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

    [GeneratedRegex(@"(?<c>//[^\n]*)|`[^`\n]*`?|'[^'\n]*'?|(?<n>(?:\d+\.?\d*|\.\d+)(?:[eE][-+]?\d+)?)|(?<w>[\p{L}_][\p{L}\p{N}_.]*)(?<f>\s*\()?", RegexOptions.CultureInvariant)]
    private static partial Regex Words();

    // sum 8 { … }
    [GeneratedRegex(@"^(?:sum|average|min|max) +\d+ *\{", RegexOptions.CultureInvariant)]
    private static partial Regex Turns();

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
            FollowComposing(box, e, Show);
        };
        Show();
    }

    private Func<string, bool> IsFormula { get; }

    /// <summary>Whether the input method is putting a word together in this box.</summary>
    public static bool IsComposing(TextBox box) => box.GetVisualDescendants().OfType<TextPresenter>().Any(letters => !string.IsNullOrEmpty(letters.PreeditText));

    /// <summary>What the input method puts together is no text of the box yet, so the box itself has to show it: until the word is done it has the class "composing".</summary>
    internal static void FollowComposing(TextBox box, TemplateAppliedEventArgs template, Action changed)
    {
        if (template.NameScope.Find<TextPresenter>("PART_TextPresenter") is { } letters)
            letters.PropertyChanged += (_, change) =>
            {
                if (change.Property != TextPresenter.PreeditTextProperty) return;
                box.Classes.Set("composing", !string.IsNullOrEmpty(letters.PreeditText));
                changed();
            };
    }

    public void Show()
    {
        var text = _box.Text ?? "";
        IsVisible = IsFormula(text) && !_box.Classes.Contains("composing");
        Inlines?.Clear();
        if (!IsVisible) return;
        // At rest the text ends with an ellipsis when it is too long; while somebody types, it goes with the caret.
        TextTrimming = _box.IsFocused ? TextTrimming.None : TextTrimming.CharacterEllipsis;
        Write(Inlines ??= [], text);
        Place();
    }

    /// <summary>The same colours for a text that no box has.</summary>
    internal static void Write(InlineCollection inlines, string text, bool isCode = false)
    {
        var at = 0;
        foreach (var (start, length, brush) in Parts(text, isCode))
        {
            if (start > at) inlines.Add(new Run(text[at..start]));
            var run = new Run(text.Substring(start, length));
            run.Bind(TextElement.ForegroundProperty, new DynamicResourceExtension(brush));
            inlines.Add(run);
            at = start + length;
        }
        if (at < text.Length) inlines.Add(new Run(text[at..]));
    }

    /// <summary>What has a colour, with the name of its brush.</summary>
    /// <param name="isCode">The text of a Code node, which has signs that are words.</param>
    internal static IEnumerable<(int Start, int Length, string Brush)> Parts(string text, bool isCode)
    {
        foreach (Match word in Words().Matches(text))
        {
            var name = word.Groups["w"];
            if (word.Groups["c"].Success) yield return (word.Index, word.Length, "FormulaCommentBrush");
            else if (word.Groups["n"].Success) yield return (word.Index, word.Length, "FormulaNumberBrush");
            else if (!name.Success) yield return (word.Index, word.Length, "FormulaValueBrush");
            else if (word.Value == "output" && IsLineStart(text, word.Index) || word.Value == "input" && text[..word.Index].TrimEnd().EndsWith(':') || IsTypeOfInput(text, word.Index)) continue;
            else yield return (name.Index, name.Length, word.Groups["f"].Success || isCode && (name.Value is "and" or "or" or "not" || Turns().IsMatch(text[name.Index..Math.Min(text.Length, name.Index + 16)])) ? "FormulaFunctionBrush" : "FormulaValueBrush");
        }
    }

    // These words are signs of the line and no values, so they have no colour.
    private static bool IsLineStart(string text, int at) => at == 0 || text[(text.LastIndexOf('\n', at - 1) + 1)..at].Trim().Length == 0;
    private static bool IsTypeOfInput(string text, int at)
    {
        var before = text.AsSpan(0, at).TrimEnd(' ');
        return before.EndsWith("input", StringComparison.Ordinal) && before[..^5].TrimEnd(' ').EndsWith(":", StringComparison.Ordinal);
    }

    private void Place()
    {
        var scrolled = _box.IsFocused ? _scroll?.Offset.X ?? 0 : 0;
        var padding = _box.Padding;
        Margin = new Thickness(padding.Left + 1 - scrolled, 0, _box.IsFocused ? -100000 : padding.Right + 1, 0);
    }
}
