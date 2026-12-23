using Avalonia;
using Avalonia.Controls;
using Avalonia.Markup.Xaml.MarkupExtensions;
using Avalonia.Media;
using LiberaFx.ViewModels.Assets;
using LiberaFx.Views.Controls;

namespace LiberaFx.Views.Assets;

/// <summary>
/// #221: one resource in a <see cref="ResourceListBox"/>. The same controls serve all three forms, only their places
/// change, so the slider goes from one form to the next without making the list again.
/// </summary>
public sealed class ResourceCell : Panel
{
    internal const double Gap = 6;
    private readonly ResourceListBox _list;
    private readonly ResourceThumbnail _thumbnail = new();
    private readonly EditorIconView _icon = new() { Stretch = Stretch.Uniform };
    private readonly TextBlock[] _texts = new TextBlock[4];

    public ResourceCell(ResourceListBox list)
    {
        _list = list;
        // Transparent, not empty: the whole cell takes the pointer.
        Background = Brushes.Transparent;
        ClipToBounds = true;
        Children.Add(_icon);
        Children.Add(_thumbnail);
        for (var column = 0; column < _texts.Length; column++)
        {
            var text = _texts[column] = new TextBlock { TextTrimming = TextTrimming.CharacterEllipsis };
            if (column > 0) text.Bind(TextBlock.ForegroundProperty, new DynamicResourceExtension("EffectMutedForegroundBrush"));
            Children.Add(text);
        }
        // The icon of its kind stands in until the picture is there, and for a resource without one.
        _thumbnail.PropertyChanged += (_, e) =>
        { if (e.Property == Image.SourceProperty) _icon.IsVisible = _thumbnail.Source is null; };
        DataContextChanged += (_, _) => ShowResource();
        Refresh();
    }

    /// <summary>The resource or the language changed.</summary>
    internal void ShowResource()
    {
        if (DataContext is null) return;
        var row = ResourceListRow.From(DataContext);
        _icon.Icon = row.Icon;
        for (var column = 0; column < _texts.Length; column++) _texts[column].Text = row.Text((ResourceListColumn)column);
        ToolTip.SetTip(this, string.Join(Environment.NewLine,
            new[] { row.Name, row.Kind, row.Origin, row.Path }.Where(text => text.Length > 0)));
    }

    /// <summary>The form, the size or a column changed.</summary>
    internal void Refresh()
    {
        if (_list.View is not { } view) return;
        var thumbnails = view.IsThumbnails;
        _thumbnail.Side = view.PictureSide;
        _texts[0].TextAlignment = thumbnails ? TextAlignment.Center : TextAlignment.Left;
        _texts[0].TextWrapping = thumbnails ? TextWrapping.Wrap : TextWrapping.NoWrap;
        _texts[0].MaxLines = thumbnails ? 2 : 1;
        for (var column = 1; column < _texts.Length; column++) _texts[column].IsVisible = view.IsDetails;
        InvalidateMeasure();
        InvalidateArrange();
    }

    protected override Size MeasureOverride(Size availableSize)
    {
        if (_list.View is not { } view) return default;
        var side = view.PictureSide;
        var icon = IconSide(view);
        _icon.Width = _icon.Height = icon;
        _icon.Measure(new Size(icon, icon));
        _thumbnail.Measure(new Size(side, side));
        foreach (var (text, place) in Places(view, availableSize)) text.Measure(place.Size);
        return new Size(double.IsInfinity(availableSize.Width) ? 0 : availableSize.Width,
            double.IsInfinity(availableSize.Height) ? 0 : availableSize.Height);
    }

    protected override Size ArrangeOverride(Size finalSize)
    {
        if (_list.View is not { } view) return finalSize;
        var side = view.PictureSide;
        var picture = view.IsThumbnails
            ? new Rect((finalSize.Width - side) / 2, Gap, side, side)
            : new Rect(Gap, (finalSize.Height - side) / 2, side, side);
        _thumbnail.Arrange(picture);
        var icon = IconSide(view);
        _icon.Arrange(picture.CenterRect(new Rect(0, 0, icon, icon)));
        foreach (var (text, place) in Places(view, finalSize)) text.Arrange(place);
        return finalSize;
    }

    // An icon as large as a large thumbnail would shout louder than the pictures beside it.
    private static double IconSide(ResourceListViewModel view) => view.IsThumbnails
        ? Math.Min(72, view.PictureSide * .5) : Math.Min(24, view.PictureSide);

    private IEnumerable<(TextBlock Text, Rect Place)> Places(ResourceListViewModel view, Size size)
    {
        var line = _list.LineHeight;
        var side = view.PictureSide;
        if (view.IsThumbnails)
        {
            yield return (_texts[0], new Rect(Gap / 2, side + 2 * Gap, Math.Max(0, size.Width - Gap), 2 * line));
            yield break;
        }
        var top = Math.Max(0, (size.Height - line) / 2);
        var left = side + 2 * Gap;
        if (view.IsList)
        {
            yield return (_texts[0], new Rect(left, top, Math.Max(0, size.Width - left - Gap), line));
            yield break;
        }
        var start = 0.0;
        for (var column = 0; column < _texts.Length; column++)
        {
            var end = column == _texts.Length - 1 ? size.Width : start + view.ColumnWidth((ResourceListColumn)column);
            var from = column == 0 ? left : start + Gap;
            yield return (_texts[column], new Rect(from, top, Math.Max(0, Math.Min(end, size.Width) - from - Gap), line));
            start = end;
        }
    }
}
