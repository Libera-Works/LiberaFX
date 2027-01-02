using System.Text.Json;

namespace LiberaFx.Models.Graph;

/// <summary>#416 (docs/design/game-seed.md §3, §6): where the random numbers of a part of an effect start from: a CPU or GPU Particle, a
/// Spawnable Group or Effect node, a Random node. The numbers are the node parameter's (Enums/SystemSeedSource.json and
/// Enums/RandomSeedSource.json) and the package's.</summary>
public enum SystemSeedSource : byte
{
    /// <summary>The seed of what it is in.</summary>
    Effect = 0,
    /// <summary>Its own Seed alone: the same at every play and in every copy of the effect.</summary>
    Fixed = 1,
    /// <summary>Another one at every play.</summary>
    TrulyRandom = 2,
    /// <summary>The number that the play took from the game's shared source. Random nodes only.</summary>
    Shared = 3
}

public static class SystemSeedSetting
{
    public const string ParameterId = "seedFrom";
    public const string ParameterType = "enum:4160416a-5eed-4b3f-9a52-000000000416";
    /// <summary>The type of a Random node's: with Shared.</summary>
    public const string RandomParameterType = "enum:4160416a-5eed-4b3f-9a52-000000000417";

    public static SystemSeedSource Of(GraphNodeSnapshot system) => Of(system.Parameters);

    /// <summary>Of a Random node.</summary>
    public static SystemSeedSource OfRandom(GraphNodeSnapshot random) => Of(random.Parameters, SystemSeedSource.Shared);

    /// <summary>Whether a Random node at this place can have a source of its own. A particle's other graphs get the number as an attribute; the
    /// nodes that give the numbers of a Field run in the graph around it (LocalFieldLowering).</summary>
    public static bool RandomWorksAt(NodePlace place) => place is NodePlace.Effect or NodePlace.Spawnable or NodePlace.Emission || NodePlaces.IsFieldGraph(place) ||
        NodePlaces.IsCpuStage(place) || NodePlaces.IsGpuStage(place);

    public static SystemSeedSource Of(IReadOnlyList<NodeParameterSnapshot>? parameters, SystemSeedSource last = SystemSeedSource.TrulyRandom)
    {
        var value = parameters?.FirstOrDefault(parameter => parameter.Id == ParameterId)?.Value;
        if (value is not { ValueKind: JsonValueKind.Number } number) return SystemSeedSource.Effect;
        return number.TryGetInt32(out var source) && source >= 0 && source <= (int)last ? (SystemSeedSource)source
            : throw new InvalidDataException("Random from is 0 (as what it is in), 1 (always the same), 2 (truly random) or, on a Random node, 3 (shared).");
    }
}
