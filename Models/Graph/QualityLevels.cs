using System.Text.Json.Serialization;

namespace LiberaFx.Models.Graph;

// #146/#185 (docs/design/quality-lod.md §3.1, §3.2.1): the project's quality tier slots and LOD band presets. Core knows
// five tier slots (0 Low … 4 Cinematic); the project file renames them, marks which ones the project uses and picks
// the default tier. Names never reach packages. LOD presets are named band lists (metres) an effect may reference.

/// <summary>One of the five quality tier slots as the project names it.</summary>
public sealed record QualityTierSlot(
    [property: JsonPropertyName("name")] string Name,
    [property: JsonPropertyName("used")] bool Used = true);

/// <summary>A named LOD band preset of the project: increasing distances in metres.</summary>
public sealed record LodPreset(
    [property: JsonPropertyName("id")] Guid Id,
    [property: JsonPropertyName("name")] string Name,
    [property: JsonPropertyName("bands")] IReadOnlyList<double> Bands);

public static class QualityLevels
{
    /// <summary>Core's tier slots (HostQualityTier).</summary>
    public const int TierCount = 5;
    /// <summary>Core's validation limit per tier (kLbMaxLodBands): against corrupt data, not a design limit.</summary>
    public const int MaximumBands = 64;
    public const int MaximumPresets = 256;
    /// <summary>Core's largest band distance in metres (kLbMaxLodDistance).</summary>
    public const double MaximumDistance = 1e9;
    public const int MaximumNameLength = 64;
    public const int DefaultTier = 2;
    public static readonly IReadOnlyList<QualityTierSlot> DefaultTiers =
        [new("Low"), new("Medium"), new("High"), new("Ultra"), new("Cinematic")];

    private static IReadOnlyList<QualityTierSlot> _tiers = DefaultTiers;
    private static IReadOnlyList<LodPreset> _presets = [];

    /// <summary>The active project's tier slots (always five). The editor sets it from the team project.</summary>
    public static IReadOnlyList<QualityTierSlot> Tiers
    {
        get => _tiers;
        set => _tiers = Effective(value);
    }

    /// <summary>The active project's default tier (0..4).</summary>
    public static int CurrentDefaultTier { get; set; } = DefaultTier;

    /// <summary>#249: the active project's LOD transition window in seconds (effects without their own use it).</summary>
    public static double CurrentTransition { get; set; } = DrawLevels.DefaultTransition;

    private static IReadOnlyList<string> _budgetGroups = [];

    /// <summary>#233: the active project's budget group names.</summary>
    public static IReadOnlyList<string> BudgetGroups
    {
        get => _budgetGroups;
        set => _budgetGroups = value ?? [];
    }

    /// <summary>#233: names are unique (ordinal), at most EffectBudget.MaximumGroups, each a valid profile section name.</summary>
    public static void ValidateBudgetGroups(IReadOnlyList<string>? groups)
    {
        if (groups is null) return;
        if (groups.Count > EffectBudget.MaximumGroups)
            throw new InvalidDataException($"At most {EffectBudget.MaximumGroups} budget groups.");
        foreach (var group in groups) EffectBudget.ValidateGroupName(group);
        if (groups.Distinct(StringComparer.Ordinal).Count() != groups.Count)
            throw new InvalidDataException("Budget group names are unique.");
    }

    /// <summary>The active project's LOD presets.</summary>
    public static IReadOnlyList<LodPreset> Presets
    {
        get => _presets;
        set => _presets = value ?? [];
    }

    public static IReadOnlyList<QualityTierSlot> Effective(IReadOnlyList<QualityTierSlot>? tiers) =>
        tiers is { Count: TierCount } ? tiers : DefaultTiers;

    /// <summary>The indices of the tiers the project uses (all five when the project marks none).</summary>
    public static IReadOnlyList<int> UsedTiers(IReadOnlyList<QualityTierSlot>? tiers = null)
    {
        var list = Effective(tiers ?? _tiers);
        var used = Enumerable.Range(0, TierCount).Where(index => list[index].Used).ToArray();
        return used.Length > 0 ? used : Enumerable.Range(0, TierCount).ToArray();
    }

    public static LodPreset? FindPreset(Guid id) => _presets.FirstOrDefault(preset => preset.Id == id);

    public static void ValidateTiers(IReadOnlyList<QualityTierSlot>? tiers, int? defaultTier)
    {
        if (tiers is not null)
        {
            if (tiers.Count != TierCount)
                throw new InvalidDataException($"The quality tier list has exactly {TierCount} slots.");
            foreach (var tier in tiers)
                if (tier is null || string.IsNullOrWhiteSpace(tier.Name) || tier.Name.Length > MaximumNameLength)
                    throw new InvalidDataException($"A quality tier name is 1..{MaximumNameLength} characters.");
            if (!tiers.Any(tier => tier.Used)) throw new InvalidDataException("At least one quality tier is used.");
        }
        if (defaultTier is { } value && (value < 0 || value >= TierCount))
            throw new InvalidDataException($"The default quality tier is 0..{TierCount - 1}.");
    }

    /// <summary>Bands: at most <see cref="MaximumBands"/>, finite, positive, strictly increasing.</summary>
    public static void ValidateBands(IReadOnlyList<double>? bands)
    {
        if (bands is null) throw new InvalidDataException("LOD bands are missing.");
        if (bands.Count > MaximumBands) throw new InvalidDataException($"A tier has at most {MaximumBands} LOD bands.");
        var previous = 0.0;
        foreach (var band in bands)
        {
            if (!double.IsFinite(band) || band <= previous || band > MaximumDistance)
                throw new InvalidDataException("LOD band distances are finite, above 0, increasing and at most 1e9 m.");
            previous = band;
        }
    }

    public static void ValidatePresets(IReadOnlyList<LodPreset>? presets)
    {
        if (presets is null) return;
        if (presets.Count > MaximumPresets) throw new InvalidDataException($"A project has at most {MaximumPresets} LOD presets.");
        var ids = new HashSet<Guid>();
        var names = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        foreach (var preset in presets)
        {
            if (preset is null || preset.Id == Guid.Empty || !ids.Add(preset.Id))
                throw new InvalidDataException("Every LOD preset has its own id.");
            if (string.IsNullOrWhiteSpace(preset.Name) || preset.Name.Length > MaximumNameLength || !names.Add(preset.Name))
                throw new InvalidDataException($"LOD preset names are 1..{MaximumNameLength} characters and unique.");
            ValidateBands(preset.Bands);
            if (preset.Bands.Count == 0) throw new InvalidDataException($"LOD preset '{preset.Name}' has no bands.");
        }
    }
}
