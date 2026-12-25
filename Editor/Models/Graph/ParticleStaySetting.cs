using System.Text.Json;

namespace LiberaFx.Models.Graph;

/// <summary>#465 (docs/design/particle-stay.md): what happens to a CPU or GPU Particle's particles when their life ends. They
/// disappear, or they stay until the effect (or the instance of a Spawnable Group) ends and their Age stops at a part of their
/// Lifetime.</summary>
public static class ParticleStaySetting
{
    public const string ParameterId = "whenLifeEnds", StopsAtId = "ageStopsAt";
    public const string ParameterType = "enum:4650416a-57a7-4b3f-9a52-000000000465";
    public const int Disappear = 0, Stay = 1;

    /// <summary>The part of the Lifetime (0 to 1) where the Age stops; null when the particles disappear.</summary>
    public static double? StopsAt(GraphNodeSnapshot system)
    {
        JsonElement? Read(string id) => system.Parameters?.FirstOrDefault(parameter => parameter.Id == id)?.Value;
        if (Read(ParameterId) is not { ValueKind: JsonValueKind.Number } choice || !choice.TryGetInt32(out var chosen) || chosen == Disappear) return null;
        var at = Read(StopsAtId) is { ValueKind: JsonValueKind.Number } number ? number.GetDouble() : 1;
        return chosen == Stay && at is >= 0 and <= 1 ? at : throw new InvalidDataException(
            $"'{system.Name}': When life ends is 0 (disappear) or 1 (stay until the effect ends), and Age stops at is from 0 to 1.");
    }

    public static bool Stays(GraphNodeSnapshot system) => StopsAt(system) is not null;
}
