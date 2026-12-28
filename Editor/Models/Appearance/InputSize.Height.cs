namespace LiberaFx.Models.Appearance;

// Without Avalonia: the converter reckons the height of a card too.
public static partial class InputSize
{
    /// <summary>The least height of an input. A larger font in the settings makes it grow, so it is a MinHeight and never a Height.</summary>
    public const double Height = 20;
}
