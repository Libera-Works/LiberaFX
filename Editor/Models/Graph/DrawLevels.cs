using System.Text.Json;
using System.Text.Json.Nodes;
using System.Text.Json.Serialization;

namespace LiberaFx.Models.Graph;

// #146/#185/#247 quality and LOD of draws in the effect (docs/design/quality-lod.md §3.2, §3.3, §4.1, §5).
// The effect has one set of LOD bands per quality tier and one hysteresis, stored as JSON in GraphSnapshot.LodLevels;
// each tier's bands are a project preset (its id plus a copy of its bands) or custom bands. Every scope (the root, each
// Spawnable Group instance) measures its distance from its own origin with these bands. Only an Effect node's copy
// keeps the bands of its own effect (the derived hidden "lodLevels" parameter, written when the copy is refreshed),
// because the memberships inside the copy count that effect's bands.
// A membership per tier sits in the hidden "drawLevels" parameter of every row of the Quality and LOD table: a
// Spawnable Group, a draw (the CPU Particle, GPU Particle or Direct Draw holding renderer cards) and a renderer card.
// "" = every tier, every distance; otherwise a JSON array of five entries, each true (every distance), false (never)
// or a list of band indices of that tier. A card draws where it and every row above it draw (DrawLevelsTree).

/// <summary>One tier's LOD bands of a scope: a project preset (with a copy of its bands) or custom bands.</summary>
public sealed record LodTierBands(
    [property: JsonPropertyName("preset"), JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)] Guid? Preset,
    [property: JsonPropertyName("bands")] IReadOnlyList<double> Bands)
{
    public static LodTierBands None { get; } = new(null, []);
}

/// <summary>A scope's LOD settings: five tiers of bands, the hysteresis fraction and (#249) the transition window in
/// seconds (quality-lod.md §8.2; absent = the project's value, QualityLevels.CurrentTransition).</summary>
public sealed record ScopeLodLevels(
    [property: JsonPropertyName("hysteresis")] double Hysteresis,
    [property: JsonPropertyName("tiers")] IReadOnlyList<LodTierBands> Tiers,
    [property: JsonPropertyName("transition")] double? Transition = null)
{
    /// <summary>#233: the effect's budget group, priority and When over budget (null = the defaults).</summary>
    [JsonPropertyName("budget"), JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    public EffectBudget? Budget { get; init; }

    public static ScopeLodLevels Default { get; } =
        new(DrawLevels.DefaultHysteresis, Enumerable.Repeat(LodTierBands.None, QualityLevels.TierCount).ToArray());
}

/// <summary>A renderer's membership at one tier: every distance, never, or some bands.</summary>
public sealed record TierMembership(bool All, IReadOnlyList<int> Bands)
{
    public static TierMembership Always { get; } = new(true, []);
    public static TierMembership Never { get; } = new(false, []);
    public bool IsNever => !All && Bands.Count == 0;
}

public static class DrawLevels
{
    /// <summary>A row's membership (hidden, JSON): renderer cards, draws and Spawnable Groups.</summary>
    public const string RendererParameterId = "drawLevels";
    /// <summary>An Effect node copy's bands (hidden, JSON, derived from its effect file; never edited).</summary>
    public const string ScopeParameterId = "lodLevels";
    public const double DefaultHysteresis = 0.1;
    public const double MaximumHysteresis = 0.5;
    /// <summary>#249: the LOD transition window in seconds (0 = instant), as LbDrawLevels.h kLbDefaultLodTransition.</summary>
    public const double DefaultTransition = 0.5;
    public const double MaximumTransition = 10;

    /// <summary>#249: a window length is 0..MaximumTransition seconds (null = not set).</summary>
    public static void ValidateTransition(double? seconds)
    {
        if (seconds is { } value && (!double.IsFinite(value) || value < 0 || value > MaximumTransition))
            throw new InvalidDataException($"LOD transition is 0..{MaximumTransition} seconds.");
    }
    private static readonly JsonSerializerOptions Options = new(JsonSerializerDefaults.Web);

    public static IReadOnlyList<TierMembership> AlwaysEverywhere { get; } =
        Enumerable.Repeat(TierMembership.Always, QualityLevels.TierCount).ToArray();

    // ---- scope ---------------------------------------------------------------------------------------------------

    public static void Validate(ScopeLodLevels levels)
    {
        if (!double.IsFinite(levels.Hysteresis) || levels.Hysteresis < 0 || levels.Hysteresis > MaximumHysteresis)
            throw new InvalidDataException($"LOD hysteresis is 0..{MaximumHysteresis}.");
        ValidateTransition(levels.Transition);
        if (levels.Tiers is not { Count: QualityLevels.TierCount })
            throw new InvalidDataException($"LOD levels list {QualityLevels.TierCount} tiers.");
        foreach (var tier in levels.Tiers)
        {
            if (tier?.Bands is null) throw new InvalidDataException("Each tier lists its LOD bands.");
            QualityLevels.ValidateBands(tier.Bands);
        }
        if (levels.Budget is { } budget) EffectBudget.Validate(budget);
    }

    /// <summary>The scope's settings, or null when nothing is stored (no bands anywhere, default hysteresis).</summary>
    public static ScopeLodLevels? ParseScope(string? json)
    {
        if (string.IsNullOrWhiteSpace(json)) return null;
        ScopeLodLevels? levels;
        try { levels = JsonSerializer.Deserialize<ScopeLodLevels>(json, Options); }
        catch (JsonException error) { throw new InvalidDataException("LOD levels are not valid JSON: " + error.Message); }
        if (levels is null) return null;
        Validate(levels);
        return levels;
    }

    /// <summary>"" for the default (no bands, default hysteresis), else the JSON stored.</summary>
    public static string SerializeScope(ScopeLodLevels? levels)
    {
        if (levels is null || IsDefault(levels)) return "";
        Validate(levels);
        return JsonSerializer.Serialize(levels, Options);
    }

    public static bool IsDefault(ScopeLodLevels levels) =>
        levels.Hysteresis == DefaultHysteresis && levels.Transition is null && levels.Tiers.All(tier => tier.Preset is null && tier.Bands.Count == 0) &&
        (levels.Budget is null || levels.Budget.IsDefault);

    public static ScopeLodLevels Effective(ScopeLodLevels? levels) => levels ?? ScopeLodLevels.Default;

    /// <summary>Validates stored settings; null when they are the default (nothing to store).</summary>
    public static ScopeLodLevels? Normalize(ScopeLodLevels? levels)
    {
        if (levels is null) return null;
        Validate(levels);
        return IsDefault(levels) ? null : levels;
    }

    /// <summary>The bands an Effect node copy carries from its effect (null = default).</summary>
    public static ScopeLodLevels? Stored(GraphNodeSnapshot spawnable) =>
        ParseScope(DrawOrder.Text(spawnable.Parameters, ScopeParameterId));

    /// <summary>
    /// The bands a tier compiles with: a preset's current bands when the project defines it, else the stored copy.
    /// <paramref name="note"/> says when the copy had to be used.
    /// </summary>
    public static IReadOnlyList<double> Resolve(LodTierBands tier, IReadOnlyList<LodPreset> presets, out string? note)
    {
        note = null;
        if (tier.Preset is not { } id) return tier.Bands;
        if (presets.FirstOrDefault(preset => preset.Id == id) is { } preset) return preset.Bands;
        note = $"LOD preset {id:D} is not in the project settings; its saved copy ({Describe(tier.Bands)}) is used.";
        return tier.Bands;
    }

    /// <summary>The scope with every preset tier's copy refreshed from the project's presets (what saving stores).</summary>
    public static ScopeLodLevels Refresh(ScopeLodLevels levels, IReadOnlyList<LodPreset> presets) =>
        levels with { Tiers = levels.Tiers.Select(tier => tier with { Bands = Resolve(tier, presets, out _) }).ToArray() };

    public static string Describe(IReadOnlyList<double> bands) =>
        bands.Count == 0 ? "no bands" : string.Join(" / ", bands.Select(band => band.ToString("0.###", System.Globalization.CultureInfo.InvariantCulture))) + " m";

    // ---- Hide or Stop (#231, quality-lod.md §8.1) -------------------------------------------------------------------

    /// <summary>A Spawnable Group's or a CPU / GPU Particle's "When off" (hidden): "stop" or "" (Hide, the default).</summary>
    public const string WhenOffParameterId = "whenOff";
    public const string StopValue = "stop";

    /// <summary>Whether the row kind has a When off setting: Spawnable Groups and CPU / GPU Particles (they simulate).</summary>
    public static bool CanStop(GraphNodeSnapshot node) =>
        node.Kind == GraphNodeKind.SpawnableGroup || node.Kind.Value is "CpuParticle" or "GpuParticle";

    /// <summary>The row stops its simulation where it is off (else it is only hidden).</summary>
    public static bool Stops(GraphNodeSnapshot node) =>
        CanStop(node) && DrawOrder.Text(node.Parameters, WhenOffParameterId) == StopValue;

    // ---- Feature Levels (#391, target-renderers.md §12) ------------------------------------------------------------

    /// <summary>The Feature Levels a row is off at (hidden, JSON: [1]); absent = on at all. It never names a renderer.</summary>
    public const string OffAtParameterId = "offAtFeatureLevels";
    private const string OffAtForm = "\"offAtFeatureLevels\" is a list of Feature Levels, such as [1]: 1 (minimal), 2 (reduced) or 3 (full).";

    /// <summary>The bit of a Feature Level in a mask of them.</summary>
    public static int LevelBit(int level) => LiberaFeatureLevels.IsValid(level) ? 1 << (level - 1)
        : throw new ArgumentOutOfRangeException(nameof(level), "A Feature Level is 1 (minimal), 2 (reduced) or 3 (full).");

    /// <summary>The Feature Levels the row itself is off at, as a mask.</summary>
    public static int OffAt(GraphNodeSnapshot node)
    {
        if (DrawOrder.Text(node.Parameters, OffAtParameterId) is not { Length: > 0 } json) return 0;
        int[]? levels;
        try { levels = JsonSerializer.Deserialize<int[]>(json); }
        catch (JsonException) { throw new InvalidDataException(OffAtForm); }
        return levels is not null && levels.All(LiberaFeatureLevels.IsValid) ? levels.Aggregate(0, (mask, level) => mask | LevelBit(level)) : throw new InvalidDataException(OffAtForm);
    }

    /// <summary>The stored form of a mask; "" for none.</summary>
    public static string SerializeOffAt(int mask) => mask == 0 ? "" : JsonSerializer.Serialize(LevelsOf(mask));

    public static IReadOnlyList<int> LevelsOf(int mask) =>
        [.. Enumerable.Range(LiberaFeatureLevels.Minimal, LiberaFeatureLevels.Full).Where(level => (mask & LevelBit(level)) != 0)];

    // ---- renderer ------------------------------------------------------------------------------------------------

    /// <summary>A row's membership (always five entries); every tier and distance when nothing is stored.</summary>
    public static IReadOnlyList<TierMembership> Membership(GraphNodeSnapshot node) =>
        ParseMembership(DrawOrder.Text(node.Parameters, RendererParameterId));

    /// <summary>Where both draw: every distance only when both do; otherwise the bands both list.</summary>
    public static TierMembership Intersect(TierMembership left, TierMembership right) =>
        left.All ? right : right.All ? left : new TierMembership(false, left.Bands.Intersect(right.Bands).Order().ToArray());

    /// <summary>The membership with band lists widened to every distance (a non-empty list) or kept never.</summary>
    public static IReadOnlyList<TierMembership> TiersOnly(IReadOnlyList<TierMembership> membership) =>
        membership.Select(tier => tier.IsNever ? TierMembership.Never : TierMembership.Always).ToArray();

    public static IReadOnlyList<TierMembership> ParseMembership(string? json)
    {
        if (string.IsNullOrWhiteSpace(json)) return AlwaysEverywhere;
        JsonNode? node;
        try { node = JsonNode.Parse(json); }
        catch (JsonException error) { throw new InvalidDataException("A renderer's LOD membership is not valid JSON: " + error.Message); }
        if (node is not JsonArray { Count: QualityLevels.TierCount } array)
            throw new InvalidDataException($"A renderer's LOD membership lists {QualityLevels.TierCount} tiers.");
        var result = new TierMembership[QualityLevels.TierCount];
        for (var tier = 0; tier < result.Length; tier++)
            result[tier] = array[tier] switch
            {
                JsonValue value when value.TryGetValue<bool>(out var all) => all ? TierMembership.Always : TierMembership.Never,
                JsonArray bands => new TierMembership(false, bands.Select(Band).Distinct().Order().ToArray()),
                _ => throw new InvalidDataException("A tier's LOD membership is true, false or a list of band indices.")
            };
        return result;

        static int Band(JsonNode? band) =>
            band is JsonValue value && value.TryGetValue<int>(out var index) && index is >= 0 and < QualityLevels.MaximumBands
                ? index : throw new InvalidDataException($"An LOD band index is 0..{QualityLevels.MaximumBands - 1}.");
    }

    public static string SerializeMembership(IReadOnlyList<TierMembership> membership)
    {
        if (membership.Count != QualityLevels.TierCount)
            throw new InvalidDataException($"A renderer's LOD membership lists {QualityLevels.TierCount} tiers.");
        if (membership.All(tier => tier.All)) return "";
        var array = new JsonArray();
        foreach (var tier in membership)
            array.Add(tier.All ? JsonValue.Create(true) : tier.Bands.Count == 0 ? JsonValue.Create(false)
                : new JsonArray(tier.Bands.Distinct().Order().Select(band => (JsonNode)JsonValue.Create(band)).ToArray()));
        return array.ToJsonString();
    }

    /// <summary>
    /// The drawLevels entry index the compiler's LOD pass (DrawLevelsLowering) wrote into the renderer's parameter (a
    /// number); null for an unlowered renderer or one drawn at every tier and distance.
    /// </summary>
    public static int? LoweredEntry(GraphNodeSnapshot renderer) =>
        renderer.Parameters?.FirstOrDefault(parameter => parameter.Id == RendererParameterId)?.Value is
            { ValueKind: JsonValueKind.Number } value && value.TryGetInt32(out var entry) && entry >= 0 ? entry : null;

    /// <summary>The package form of a membership (drawLevels.entries[i], LbDrawLevels.h).</summary>
    public static JsonArray PackageEntry(IReadOnlyList<TierMembership> membership)
    {
        var array = new JsonArray();
        foreach (var tier in membership)
            array.Add(tier.All ? JsonValue.Create(true) : tier.Bands.Count == 0 ? JsonValue.Create(false)
                : new JsonArray(tier.Bands.Select(band => (JsonNode)JsonValue.Create(band)).ToArray()));
        return array;
    }
}
