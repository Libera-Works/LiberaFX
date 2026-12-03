using System.Text.Json;
using LiberaFx.Models.Graph;

namespace LiberaFx.Services.Gpu;

public sealed record GpuRibbonWidthKey(double Distance, double Value, double InSlope, double OutSlope,
    double InWeight, double OutWeight, int Interpolation);

public sealed record GpuRibbonWidthProfile(double WidthScale, IReadOnlyList<GpuRibbonWidthKey> Keys)
{
    public static GpuRibbonWidthProfile Identity(double widthScale = 1) =>
        new(widthScale, [new(0, 1, 0, 0, FCurve.DefaultTangentWeight, FCurve.DefaultTangentWeight, 1)]);
}

public sealed record GpuRibbonWidthWave(double Amplitude, double DistanceCycles, double CyclesPerSecond, double PhaseCycles);
public sealed record GpuRibbonTrailSettings(int MaxParticles, int MaxPoints, double MinDistance);

internal static class GpuRibbonWidthValidation
{
    internal static bool FloatValue(double value) => double.IsFinite(value) && float.IsFinite((float)value) &&
        (value == 0 || Math.Abs((float)value) >= 1.1754943508222875e-38f);

    internal static void ValidateTrail(GpuRibbonTrailSettings trail, uint capacity)
    {
        if (trail is null || capacity is < 1 or > 1_000_000 || trail.MaxParticles != capacity ||
            trail.MaxPoints is < 2 or > 1024 || !FloatValue(trail.MinDistance) ||
            trail.MinDistance < 0.0001 || trail.MinDistance > 10000)
            throw new InvalidDataException("GPU Trail requires capacity 1..1000000, maxParticles equal to capacity, 2..1024 points and finite minimum movement 0.0001..10000.");
    }

    internal static void Validate(GpuRibbonWidthProfile profile, GpuRibbonWidthWave? wave)
    {
        if (profile is null || profile.Keys is null || profile.Keys.Count is < 1 or > 32 ||
            !FloatValue(profile.WidthScale) || profile.WidthScale < 0 || profile.WidthScale > 10000)
            throw new InvalidDataException("Invalid GPU Ribbon width profile.");
        var previous = double.NegativeInfinity;
        var previousFloat = float.NegativeInfinity;
        foreach (var key in profile.Keys)
        {
            if (key is null || !FloatValue(key.Distance) || key.Distance < 0 || key.Distance > 1 ||
                key.Distance <= previous || (float)key.Distance <= previousFloat ||
                !FloatValue(key.Value) || key.Value < 0 || key.Value > 1_000_000 ||
                !FloatValue(key.InSlope) || Math.Abs(key.InSlope) > 1_000_000 ||
                !FloatValue(key.OutSlope) || Math.Abs(key.OutSlope) > 1_000_000 ||
                !FloatValue(key.InWeight) || key.InWeight < .01 || key.InWeight > .99 ||
                !FloatValue(key.OutWeight) || key.OutWeight < .01 || key.OutWeight > .99 ||
                key.Interpolation is < 0 or > 2)
                throw new InvalidDataException("Invalid GPU Ribbon width key or float precision.");
            previous = key.Distance;
            previousFloat = (float)key.Distance;
        }
        if (wave is not null &&
            (!FloatValue(wave.Amplitude) || wave.Amplitude < 0 || wave.Amplitude > 1 ||
             !FloatValue(wave.DistanceCycles) || wave.DistanceCycles < 0 || wave.DistanceCycles > 2 ||
             !FloatValue(wave.CyclesPerSecond) || Math.Abs(wave.CyclesPerSecond) > 10 ||
             !FloatValue(wave.PhaseCycles) || wave.PhaseCycles < 0 || wave.PhaseCycles > 1))
            throw new InvalidDataException("Invalid GPU Ribbon width wave.");
    }

    internal static bool ValidShape(JsonElement state)
    {
        var fields = state.EnumerateObject().ToArray();
        if (fields.Count(field => field.Name == "ribbonWidthProfile") > 1 ||
            fields.Count(field => field.Name == "ribbonWidthWave") > 1 ||
            fields.Count(field => field.Name == "ribbonTrail") > 1) return false;
        if (state.TryGetProperty("ribbonTrail", out var trail) && trail.ValueKind != JsonValueKind.Null &&
            !Exact(trail, "maxParticles", "maxPoints", "minDistance")) return false;
        if (!state.TryGetProperty("ribbonWidthProfile", out var profile))
            return !state.TryGetProperty("ribbonWidthWave", out var loneWave) || loneWave.ValueKind == JsonValueKind.Null;
        if (profile.ValueKind == JsonValueKind.Null)
            return !state.TryGetProperty("ribbonWidthWave", out var nullWave) || nullWave.ValueKind == JsonValueKind.Null;
        if (!Exact(profile, "widthScale", "keys") || profile.GetProperty("keys").ValueKind != JsonValueKind.Array)
            return false;
        foreach (var key in profile.GetProperty("keys").EnumerateArray())
            if (!Exact(key, "distance", "value", "inSlope", "outSlope", "inWeight", "outWeight", "interpolation"))
                return false;
        return !state.TryGetProperty("ribbonWidthWave", out var wave) || wave.ValueKind == JsonValueKind.Null ||
            Exact(wave, "amplitude", "distanceCycles", "cyclesPerSecond", "phaseCycles");
    }

    private static bool Exact(JsonElement element, params string[] names)
    {
        if (element.ValueKind != JsonValueKind.Object) return false;
        var properties = element.EnumerateObject().ToArray();
        return properties.Length == names.Length &&
            properties.Select(item => item.Name).Distinct(StringComparer.Ordinal).Count() == names.Length &&
            properties.All(item => names.Contains(item.Name, StringComparer.Ordinal));
    }
}
