using System.Text.Json.Serialization;

namespace LiberaFx.Models.Graph;

/// <summary>#416 (docs/design/game-seed.md): where the random numbers of a play start from.</summary>
[JsonConverter(typeof(JsonStringEnumConverter<SeedSource>))]
public enum SeedSource
{
    /// <summary>Use Seed: a typed number, the same at every play.</summary>
    Fixed,
    /// <summary>The next seed of the running game's shared source.</summary>
    Shared,
    /// <summary>Another one at every play and every start of the game.</summary>
    TrulyRandom
}

/// <summary>An effect's Use Seed. On a Spawnable Group's or Effect node's child graph a number that all its instances have.</summary>
public sealed record SeedSetting(SeedSource Source, uint Number = 0)
{
    /// <summary>Use Seed on, 0: what an effect without a setting has.</summary>
    public static readonly SeedSetting Default = new(SeedSource.Fixed);

    /// <summary>What a document keeps: null for the first state, no left-over number of a source that uses none.</summary>
    public static SeedSetting? Saved(SeedSetting? setting) => setting switch
    {
        null => null,
        { Source: SeedSource.Fixed } => setting.Number == 0 ? null : setting,
        _ => setting.Number == 0 ? setting : setting with { Number = 0 }
    };
}
