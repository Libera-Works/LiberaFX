using System.Globalization;

namespace LiberaFx.Views.Timeline;

/// <summary>The numbers of a scale. Its lines are counted, not added up: a sum ends near 0 and not at 0, and is written as "-0" (#628).</summary>
public static class ScaleText
{
    /// <summary>The lines from one end to the other: which one, counted from 0, and its value.</summary>
    public static IEnumerable<(long Index, double Value)> Lines(double from, double to, double step)
    {
        if (!(step > 0) || !double.IsFinite(from / step) || !double.IsFinite(to / step)) yield break;
        for (var index = (long)Math.Ceiling(from / step); index * step <= to; index++) yield return (index, index * step);
    }

    /// <summary>With as many digits as the step needs, so that two lines never have the same number.</summary>
    public static string Of(double value, double step)
    {
        var digits = Math.Clamp((int)Math.Ceiling(-Math.Log10(step) - 1e-9), 0, 10);
        return (Math.Round(value, digits) + 0.0).ToString("0." + new string('#', Math.Max(2, digits)), CultureInfo.CurrentCulture);
    }
}
