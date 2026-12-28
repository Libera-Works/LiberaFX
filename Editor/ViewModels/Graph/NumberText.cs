using System.Globalization;

namespace LiberaFx.ViewModels.Graph;

/// <summary>#457: the text of a number box. Effects run with 32-bit floats, so the box shows the shortest number that gives
/// the same float: 0.33 for a stored 0.32999999999999996.
/// #598: a number that may have a fraction always shows its point, 1.0, so that it is told apart from a whole number, 1.
/// Every box for such a number takes its text from here.</summary>
public static class NumberText
{
    /// <param name="whole">The number means a whole one (a seed, a count) though a float holds it.</param>
    public static string Show(double value, CultureInfo culture, bool whole = false) =>
        whole ? Shortest(value, culture) : WithPoint(Shortest(value, culture), culture);

    /// <summary>At most so many digits behind the point, and always one.</summary>
    public static string Show(double value, int decimals, CultureInfo culture) =>
        value.ToString("0.0" + new string('#', decimals - 1), culture);

    /// <summary>The text of a number, with ".0" behind it when it has neither a point nor an exponent.</summary>
    public static string WithPoint(string text, CultureInfo culture) =>
        text.Length > 0 && char.IsAsciiDigit(text[^1]) && text.All(letter => char.IsAsciiDigit(letter) || culture.NumberFormat.NegativeSign.Contains(letter))
            ? text + culture.NumberFormat.NumberDecimalSeparator + "0" : text;

    private static string Shortest(double value, CultureInfo culture)
    {
        if (value == 0) value = 0; // also -0, which a sign in front of 0 gives
        var carried = (float)value;
        // What no float can hold keeps all its digits.
        if (!float.IsFinite(carried) || carried == 0 && value != 0) return value.ToString("R", culture);
        // Through the text of the float, but written like a double: 100000000, not 1E+08.
        return double.Parse(carried.ToString("R", CultureInfo.InvariantCulture), CultureInfo.InvariantCulture).ToString("R", culture);
    }

    /// <summary>The number in a box. While the text is still the one shown for <paramref name="stored"/>, it is that number with
    /// all its digits: looking at a value or leaving its box does not change it.</summary>
    public static bool Read(string? text, double stored, CultureInfo culture, out double value)
    {
        value = stored;
        if (double.IsFinite(stored) && (text == Show(stored, culture) || text == Shortest(stored, culture))) return true; // NaN: no value yet
        return double.TryParse(text, NumberStyles.Float, culture, out value) && double.IsFinite(value);
    }

    /// <summary>The same for a text of <see cref="Show(double, int, CultureInfo)"/>: digits that the box does not show are kept.</summary>
    public static bool Read(string? text, double stored, int decimals, CultureInfo culture, out double value)
    {
        value = stored;
        if (double.IsFinite(stored) && text == Show(stored, decimals, culture)) return true;
        return double.TryParse(text, NumberStyles.Float, culture, out value) && double.IsFinite(value);
    }
}
