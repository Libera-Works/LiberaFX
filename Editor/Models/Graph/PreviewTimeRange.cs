namespace LiberaFx.Models.Graph;

/// <summary>
/// #178 the preview time range a user set for an effect, in seconds (root only, saved in the .lfxproj). Null on the
/// root snapshot means Auto: the preview plays until the effect ends (the Core host's root finishes), then restarts;
/// an effect that never ends plays on. A user range is document state so everyone opening the file sees it.
/// </summary>
public sealed record PreviewTimeRange(double Start, double End)
{
    public const double Limit = 100_000;

    public static void Validate(PreviewTimeRange? range)
    {
        if (range is null) return;
        if (!double.IsFinite(range.Start) || !double.IsFinite(range.End) ||
            Math.Abs(range.Start) > Limit || Math.Abs(range.End) > Limit || range.End <= range.Start)
            throw new InvalidDataException(
                $"The preview time range must be finite, within ±{Limit} s, and end after it starts.");
    }
}
