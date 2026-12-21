namespace LiberaFx.Models.Graph;

public sealed record CpuRibbonWidthWave(double Amplitude, double DistanceCycles, double CyclesPerSecond, double PhaseCycles);
public sealed record CpuRibbonTrailSettings(int MaxParticles, int MaxPoints, double MinDistance)
{
    public static CpuRibbonTrailSettings Default => new(32, 8, 0.1);

    internal static void Validate(CpuRibbonTrailSettings trail)
    {
        if (trail is null || trail.MaxParticles is < 1 or > 1024 || trail.MaxPoints is < 2 or > 4096 ||
            !double.IsFinite(trail.MinDistance) || trail.MinDistance < 0.0001 || trail.MinDistance > 10000)
            throw new InvalidDataException("Invalid CPU Ribbon Trail settings.");
    }
}

internal sealed record CpuRibbonWidthProfile(double WidthScale, FCurveSnapshot Curve)
{
    internal const int MaximumKeys = 32;

    internal static CpuRibbonWidthProfile Identity(double widthScale) =>
        Validate(new(widthScale, new FCurveSnapshot([
            new(Guid.NewGuid(), 0, 1, 0, 0, CurveInterpolation.Linear)
        ])));

    internal static CpuRibbonWidthProfile Validate(CpuRibbonWidthProfile profile)
    {
        if (profile is null || !double.IsFinite(profile.WidthScale) ||
            profile.WidthScale < 0 || profile.WidthScale > ParticleTopology.MaxWidth ||
            profile.Curve?.Keys is null || profile.Curve.Keys.Count is < 1 or > MaximumKeys)
            throw new InvalidDataException("Invalid CPU Ribbon width profile.");
        FCurve.Validate(profile.Curve);
        foreach (var key in profile.Curve.Keys)
            if (key.TimeSeconds < 0 || key.TimeSeconds > 1 || key.Value < 0)
                throw new InvalidDataException("CPU Ribbon width keys require normalized distance and nonnegative value.");
        return profile;
    }

    internal static void ValidateWave(CpuRibbonWidthWave wave)
    {
        if (wave is null || !double.IsFinite(wave.Amplitude) || wave.Amplitude < 0 || wave.Amplitude > 1 ||
            !double.IsFinite(wave.DistanceCycles) || wave.DistanceCycles < 0 || wave.DistanceCycles > 2 ||
            !double.IsFinite(wave.CyclesPerSecond) || Math.Abs(wave.CyclesPerSecond) > 10 ||
            !double.IsFinite(wave.PhaseCycles) || wave.PhaseCycles < 0 || wave.PhaseCycles > 1)
            throw new InvalidDataException("Invalid CPU Ribbon width wave.");
    }
}
