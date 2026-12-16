using System.Text.Json.Serialization;

namespace LiberaFx.Models.Graph;

// #233 budget and significance (docs/design/quality-lod.md §8.3). The effect names a budget group of the project, a
// priority and what the budget may do with an instance of it. Stored with the effect's LOD settings
// (ScopeLodLevels.Budget, GraphSnapshot.LodLevels) and baked into the root render configuration as "budget"
// (LbSpawnableHostQualityStops.cpp loadBudget). The limits themselves are per platform and tier in the .lfxprofile.

/// <summary>The effect's budget settings; null on ScopeLodLevels means the defaults (no group, 0, Hide).</summary>
public sealed record EffectBudget(
    [property: JsonPropertyName("group"), JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)] string? Group = null,
    [property: JsonPropertyName("priority")] int Priority = 0,
    [property: JsonPropertyName("whenOver")] string WhenOver = EffectBudget.Hide)
{
    public const string Hide = "hide";
    public const string Stop = "stop";
    public const string Never = "never";
    public const int MaximumPriority = 1_000_000;
    public const int MaximumGroupLength = 64;
    public const int MaximumGroups = 64;
    public static IReadOnlyList<string> WhenOverValues { get; } = [Hide, Stop, Never];
    public static EffectBudget Default { get; } = new();

    public bool IsDefault => string.IsNullOrEmpty(Group) && Priority == 0 && WhenOver == Hide;

    public static void Validate(EffectBudget budget)
    {
        if (budget.Group is { } group) ValidateGroupName(group);
        if (budget.Priority is < -MaximumPriority or > MaximumPriority)
            throw new InvalidDataException($"Budget priority is -{MaximumPriority}..{MaximumPriority}.");
        if (!WhenOverValues.Contains(budget.WhenOver))
            throw new InvalidDataException("When over budget is hide, stop or never.");
    }

    /// <summary>The same rule as the profile's [budget.&lt;Name&gt;] sections (LbRuntimeProfile.cpp validName).</summary>
    public static void ValidateGroupName(string name)
    {
        if (name.Length is 0 or > MaximumGroupLength ||
            name.Any(c => !(char.IsAsciiLetterOrDigit(c) || c is '_' or '-' or ' ' or '.')))
            throw new InvalidDataException($"A budget group name uses letters, digits, space, '_', '-' or '.' (up to {MaximumGroupLength}): \"{name}\".");
    }
}
