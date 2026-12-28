using System.Globalization;
using Avalonia;
using Avalonia.Controls;
using Avalonia.Media;

namespace LiberaFx.Models.Appearance;

/// <summary>
/// The size of an input of one line, and of a button, a check box or a combo box beside it (#598). These are the only numbers: EditorChrome
/// gives them to XAML as EditorInputHeight and EditorInputPadding (EditorInputGrownHeight is the height with the font of the settings), and the layouts reckon the height of a card with them.
/// </summary>
public static partial class InputSize
{
    /// <summary>The space beside and above the text. Little above it: the text stands in the middle of <see cref="Height"/> anyway.</summary>
    public static readonly Thickness Padding = new(6, 1);

    /// <summary>
    /// <see cref="Padding"/> with the digits of a font in the middle of the box. A line of text has room for accents above and for tails below,
    /// in most fonts not the same, so digits in the middle of the line are not in the middle of the box: in Segoe UI they stand 1 px too low.
    /// </summary>
    /// <remarks>
    /// A low box has less room than a line needs (Segoe UI 14: 18.6). The padding is less than 0 then: the line reaches a little under the border
    /// with the room for its accents, where a letter has nothing. Never more than <see cref="Empty"/> of the font; beyond that the box grows.
    /// </remarks>
    public static Thickness PaddingFor(FontFamily family, double size)
    {
        var line = Digits(family, size);
        var low = line.BuildGeometry(default) is { } digits ? digits.Bounds.Center.Y - line.Height / 2 : 0;
        var free = Math.Max(Room - Math.Ceiling(line.Height), Math.Max((Room - Math.Ceiling(Digits(family, ThemeSettings.DefaultFontSize).Height)) * size / ThemeSettings.DefaultFontSize, -Empty * size));
        var half = Math.Min(free / 2, Padding.Top);
        return new Thickness(Padding.Left, half - low, Padding.Right, half + low);
    }

    /// <summary>The padding of a box with the bar of an axis in it: 2 px of colour, 3 before it and 3 after it.</summary>
    public static Thickness AxisPadding(Thickness padding) => new(8, padding.Top, 4, padding.Bottom);

    private const double Room = Height - 2 - .7; // inside the border, which is 1.33 on each side at 150 %
    private const double Empty = .125;

    /// <summary>How high an input is with a font: <see cref="Height"/>, or more when its line, padding and border need it.</summary>
    public static double HeightFor(FontFamily family, double size)
    {
        var padding = PaddingFor(family, size);
        return Math.Max(Height, Math.Ceiling(Digits(family, size).Height + padding.Top + padding.Bottom + 2));
    }

    private static FormattedText Digits(FontFamily family, double size) =>
        new("0123456789", CultureInfo.InvariantCulture, FlowDirection.LeftToRight, new Typeface(family), size, Brushes.Black);
}

/// <summary><see cref="InputSize"/> as resources.</summary>
public sealed class InputSizeResources : ResourceDictionary
{
    public InputSizeResources()
    {
        this["EditorInputHeight"] = InputSize.Height;
        this["EditorInputPadding"] = InputSize.Padding;
        this["EditorRowHeight"] = InputSize.RowHeight;
        this["EditorAxisPadding"] = InputSize.AxisPadding(InputSize.Padding);
        this["EditorInputGrownHeight"] = InputSize.Height;
    }
}
