namespace LiberaFx.Models.Appearance;

/// <summary>
/// The size of an input of one line, and of a button, a check box or a combo box beside it (#598). These are the only numbers: EditorChrome
/// gives them to XAML as EditorInputHeight (<c>InputPadding.cs</c>), and the layouts, which the converter has too, reckon the height of a card with them.
/// </summary>
public static class InputSize
{
    /// <summary>The least height of an input. A larger font in the settings makes it grow, so it is a MinHeight and never a Height.</summary>
    public const double Height = 20;

    /// <summary>The least height of a row of the Inspector and of a list (#599): an input, 3 above and below it, and the line.</summary>
    public const double RowHeight = Height + 7;
}
