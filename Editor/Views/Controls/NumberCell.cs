using Avalonia;
using Avalonia.Automation;
using Avalonia.Controls;
using Avalonia.Data;
using Avalonia.Data.Converters;
using Avalonia.Layout;
using Avalonia.Markup.Xaml.MarkupExtensions;
using Avalonia.Media;

namespace LiberaFx.Views.Controls;

/// <summary>
/// The box of a number that may be too narrow for it. Without the focus the number is drawn by a text that ends with an ellipsis when
/// it is cut, so it is never read as another number; the tooltip has all of it. With the focus the box shows itself.
/// </summary>
internal static class NumberCell
{
    private static readonly IReadOnlyDictionary<string, Color> AxisColors = new Dictionary<string, Color>
    {
        ["X"] = Color.Parse("#e05252"), ["Y"] = Color.Parse("#5bb85b"), ["Z"] = Color.Parse("#4b8df8"), ["W"] = Color.Parse("#9a9a9a")
    };

    public static Grid Create(TextBox box, string? axis = null)
    {
        var display = new TextBlock
        {
            Name = "NumberDisplay", TextTrimming = TextTrimming.CharacterEllipsis, VerticalAlignment = VerticalAlignment.Center, IsHitTestVisible = false
        };
        // Where the box has its text: inside the border and the padding.
        display.Bind(Layoutable.MarginProperty, new Binding(nameof(box.Padding)) { Source = box, Converter = new FuncValueConverter<Thickness, Thickness>(padding => padding + new Thickness(1)) });
        // Follows a drag on the box too. A formula (#621) draws itself in its colours.
        display.Bind(TextBlock.TextProperty, new Binding(nameof(box.Text)) { Source = box, Converter = new FuncValueConverter<string?, string>(text => text?.TrimStart().StartsWith('=') == true ? "" : text ?? "") });
        display.Bind(TextBlock.ForegroundProperty, new DynamicResourceExtension("EffectForegroundBrush"));
        display.Bind(Visual.OpacityProperty, new Binding(nameof(box.IsEffectivelyEnabled)) { Source = box, Converter = new FuncValueConverter<bool, double>(enabled => enabled ? 1 : .5) });
        box.Bind(ToolTip.TipProperty, new Binding(nameof(box.Text)) { Source = box, StringFormat = (axis is null ? "" : axis + ": ") + "{0}" });
        Rest();
        box.GotFocus += (_, _) =>
        {
            display.IsVisible = false;
            box.ClearValue(TextBox.ForegroundProperty);
            box.ClearValue(TextBox.CaretBrushProperty);
        };
        box.LostFocus += (_, _) => Rest();
        var cell = new Grid { Children = { box, display } };
        if (axis is null) return cell;
        // The colour of the bar stands for the axis; the tooltip and the screen reader say its name.
        box.Classes.Add("axis");
        cell.Children.Add(new Border
        {
            Name = "AxisBar", Width = 2, CornerRadius = new CornerRadius(1), Margin = new Thickness(3, 4, 0, 4), HorizontalAlignment = HorizontalAlignment.Left,
            IsHitTestVisible = false, Background = new SolidColorBrush(AxisColors[axis])
        });
        return cell;

        void Rest()
        {
            display.IsVisible = true;
            box.Foreground = Brushes.Transparent;
            box.CaretBrush = Brushes.Transparent;
        }
    }

    /// <summary>
    /// The numbers of one value side by side, always in one row (#599): in a narrow inspector all boxes get narrower together.
    /// </summary>
    public static Grid Parts(IReadOnlyList<TextBox> boxes)
    {
        var parts = new Grid { ColumnDefinitions = new ColumnDefinitions(string.Join(",", Enumerable.Repeat("*", boxes.Count))), ColumnSpacing = ParameterRow.PartGap };
        for (var index = 0; index < boxes.Count; index++)
        {
            boxes[index].MinWidth = 0;
            boxes[index].Resources["TextControlThemeMinWidth"] = 0.0;
            var cell = Create(boxes[index], new[] { "X", "Y", "Z", "W" }[index]);
            Grid.SetColumn(cell, index);
            parts.Children.Add(cell);
        }
        return parts;
    }
}
