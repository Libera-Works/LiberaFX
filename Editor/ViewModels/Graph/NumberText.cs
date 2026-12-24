using System.Globalization;

namespace LiberaFx.ViewModels.Graph;

/// <summary>#457: the text of a number box. Effects run with 32-bit floats, so the box shows the shortest number that gives
/// the same float: 0.33 for a stored 0.32999999999999996.</summary>
public static class NumberText
{
    public static string Show(double value, CultureInfo culture)
    {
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
        if (double.IsFinite(stored) && text == Show(stored, culture)) return true; // NaN: no value yet
        return double.TryParse(text, NumberStyles.Float, culture, out value) && double.IsFinite(value);
    }
}
