using Avalonia;
using Avalonia.Automation;
using Avalonia.Controls;
using Avalonia.Layout;
using Avalonia.Media;

namespace LiberaFx.Views.Controls;

/// <summary>
/// #599: one line of a search window: a mark, the name, what is said about it in the quiet colour, and at the right end its kind. The name
/// comes first: it takes the width that it needs. The kind and then the detail get what is left, and are not there when that is too little.
/// A name that does not fit is cut in its middle, for names often differ only at the end. The tooltip has everything.
/// </summary>
public sealed class SearchRow : Panel
{
    private const double Gap = 12, LeastQuiet = 48;
    private readonly Control? _mark;
    private readonly TextBlock _name;
    private readonly TextBlock? _detail, _kind;
    private readonly string _whole;

    public SearchRow(Control? mark, string name, string detail, string kind)
    {
        _mark = mark;
        if (mark is not null) Children.Add(mark);
        _whole = name;
        _name = Add(name, quiet: false)!;
        _detail = Add(detail, quiet: true);
        _kind = Add(kind, quiet: true);
        Background = Brushes.Transparent; // the tooltip is there between the parts as well
        ToolTip.SetTip(this, string.Join(Environment.NewLine, new[] { name, detail, kind }.Where(part => part.Length > 0)));
    }

    private TextBlock? Add(string text, bool quiet)
    {
        if (quiet && text.Length == 0) return null;
        var block = new TextBlock { Text = text, TextTrimming = quiet ? TextTrimming.CharacterEllipsis : TextTrimming.None, TextWrapping = TextWrapping.NoWrap, MaxLines = 1, VerticalAlignment = VerticalAlignment.Center };
        if (quiet) block.Classes.Add("quiet-text");
        Children.Add(block);
        return block;
    }

    protected override Size MeasureOverride(Size available)
    {
        var (left, height) = (available.Width, 0d);
        if (_mark is not null)
        {
            _mark.Measure(available);
            (left, height) = (left - _mark.DesiredSize.Width, _mark.DesiredSize.Height);
        }
        // Without a limit nothing is cut.
        FitName(left);
        left -= _name.DesiredSize.Width;
        height = Math.Max(height, _name.DesiredSize.Height);
        foreach (var part in new[] { _kind, _detail })
        {
            if (part is null) continue;
            part.Measure(Size.Infinity);
            var wanted = part.DesiredSize.Width;
            var room = Math.Min(wanted, left - Gap);
            // A few letters of a long text say nothing.
            if (room < Math.Min(wanted, LeastQuiet)) room = 0;
            part.Measure(new Size(room, double.PositiveInfinity));
            part.Opacity = room > 0 ? 1 : 0;
            if (room <= 0) continue;
            left -= part.DesiredSize.Width + Gap;
            height = Math.Max(height, part.DesiredSize.Height);
        }
        return new Size(double.IsInfinity(available.Width) ? Children.Sum(child => child.DesiredSize.Width) + 2 * Gap : available.Width, height);
    }

    // The most letters that fit, half of them from the beginning and half from the end.
    private void FitName(double width)
    {
        if (Fits(_whole)) return;
        var (least, most) = (0, _whole.Length - 1);
        while (least < most)
        {
            var kept = (least + most + 1) / 2;
            if (Fits(Cut(kept))) least = kept;
            else most = kept - 1;
        }
        Fits(Cut(least));

        bool Fits(string text)
        {
            _name.Text = text;
            _name.Measure(Size.Infinity);
            return _name.DesiredSize.Width <= width;
        }
    }

    private string Cut(int kept) => string.Concat(_whole.AsSpan(0, (kept + 1) / 2).TrimEnd(), "…", _whole.AsSpan(_whole.Length - kept / 2).TrimStart());

    protected override Size ArrangeOverride(Size size)
    {
        var x = 0d;
        void Place(Control part, double at) => part.Arrange(new Rect(at, 0, part.DesiredSize.Width, size.Height));
        if (_mark is not null)
        {
            Place(_mark, 0);
            x = _mark.DesiredSize.Width;
        }
        Place(_name, x);
        x += _name.DesiredSize.Width + Gap;
        if (_detail is not null) Place(_detail, x);
        if (_kind is not null) Place(_kind, Math.Max(x, size.Width - _kind.DesiredSize.Width));
        return size;
    }

    /// <summary>Gives every row of a list its whole text for a screen reader.</summary>
    public static void Describe<T>(ListBox list, Func<T, string> text) where T : class => list.ContainerPrepared += (_, e) =>
    {
        if (list.Items[e.Index] is T item) AutomationProperties.SetName(e.Container, text(item));
    };

    /// <summary>The parts that are there, with a comma between them.</summary>
    public static string Join(params string?[] parts) => string.Join(", ", parts.Where(part => !string.IsNullOrEmpty(part)));
}
