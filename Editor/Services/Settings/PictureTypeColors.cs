using Avalonia.Media;

namespace LiberaFx.Services.Settings;

/// <summary>
/// #464: the colour and the width that a pin and a wire of a picture's graph have for the type of their value. One set for dark schemes and one
/// for light ones: each colour is seen on the graph and on a card, and no two are alike for people who do not tell red from green. A wire
/// is also wider the more numbers it carries, so the colour is never the only sign.
/// </summary>
internal static class PictureTypeColors
{
    private static readonly (string Type, string Dark, string Light, double Width)[] Table =
    [
        ("Float", "#B0E4FF", "#0D62FF", 1.5),
        ("FloatX2", "#27E87A", "#0A5526", 2.25),
        ("FloatX3", "#CB78FF", "#2E0C5E", 3),
        ("FloatX4", "#CC940F", "#A67708", 3.75),
        ("Color", "#DE90AE", "#B82E8A", 3.75)
    ];

    private static readonly Dictionary<string, SolidColorBrush> Brushes = Table.ToDictionary(row => row.Type, row => new SolidColorBrush(Color.Parse(row.Dark)));
    private static readonly Dictionary<string, Pen> Pens = Table.ToDictionary(row => row.Type, row => new Pen(Brushes[row.Type], row.Width));

    public static IReadOnlyList<string> Types { get; } = [.. Table.Select(row => row.Type)];

    /// <summary>The colour of a pin; null for what is no value of a picture, such as a Bool.</summary>
    public static IBrush? Brush(string? type) => type is not null && Brushes.TryGetValue(type, out var brush) ? brush : null;

    public static IPen? Wire(string? type) => type is not null && Pens.TryGetValue(type, out var pen) ? pen : null;

    /// <summary>Takes the set for the ground of the graph. The brushes stay, so what is drawn with them follows.</summary>
    internal static void Follow(bool lightGround)
    {
        foreach (var row in Table) Brushes[row.Type].Color = Color.Parse(lightGround ? row.Light : row.Dark);
    }
}
