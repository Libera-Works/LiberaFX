using System.Text.Json;

namespace LiberaFx.Models.Graph;

/// <summary>#416 (docs/design/game-seed.md §3): where a CPU or GPU Particle's random numbers start from. The numbers are the node
/// parameter's (Enums/SystemSeedSource.json) and the package's.</summary>
public enum SystemSeedSource : byte
{
    /// <summary>The seed of the effect it is in.</summary>
    Effect = 0,
    /// <summary>Its own Seed alone: the same at every play and in every copy of the effect.</summary>
    Fixed = 1,
    /// <summary>Another one at every play.</summary>
    TrulyRandom = 2
}

public static class SystemSeedSetting
{
    public const string ParameterId = "seedFrom";
    public const string ParameterType = "enum:4160416a-5eed-4b3f-9a52-000000000416";

    public static SystemSeedSource Of(GraphNodeSnapshot system) => Of(system.Parameters);

    public static SystemSeedSource Of(IReadOnlyList<NodeParameterSnapshot>? parameters)
    {
        var value = parameters?.FirstOrDefault(parameter => parameter.Id == ParameterId)?.Value;
        if (value is not { ValueKind: JsonValueKind.Number } number) return SystemSeedSource.Effect;
        return number.TryGetInt32(out var source) && source is >= 0 and <= 2 ? (SystemSeedSource)source
            : throw new InvalidDataException("Random from of a particle system is 0 (effect), 1 (always the same) or 2 (truly random).");
    }
}
