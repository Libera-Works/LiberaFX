namespace LiberaFx.Models.Graph;

/// <summary>
/// #147 fixed-step simulation (docs/design/time-determinism.md, "Fixed step"): an effect may run its simulation in
/// whole steps of 1/rate s of effect time instead of one step per frame, so the same total time gives the same steps
/// at any frame rate. Off by default (rate 0). At most <see cref="GraphSnapshot.FixedStepMaxSteps"/> steps run per
/// frame; time beyond that is dropped. Matches kLbFixedStepRates / kLbFixedStepMaxStepsLimit in LbSpawnablePackage.h.
/// </summary>
public static class FixedStepSettings
{
    public const int Off = 0;
    public static readonly IReadOnlyList<int> Rates = [30, 60, 120];
    public const int DefaultMaxSteps = 4;
    public const int MinMaxSteps = 1;
    public const int MaxMaxSteps = 16;

    public static bool IsValidRate(int rate) => rate == Off || Rates.Contains(rate);

    public static void Validate(int rate, int maxSteps)
    {
        if (!IsValidRate(rate))
            throw new InvalidDataException($"Fixed step rate must be off (0) or one of {string.Join(", ", Rates)} Hz.");
        if (maxSteps < MinMaxSteps || maxSteps > MaxMaxSteps)
            throw new InvalidDataException($"Fixed step max steps per frame must be between {MinMaxSteps} and {MaxMaxSteps}.");
    }
}
