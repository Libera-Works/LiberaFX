using System.Text;

namespace LiberaFx.Models.Graph;

/// <summary>
/// #289 (docs/design/instance-tags-and-time.md): the effect's game tags, the team's game rules. Never mixed with the
/// effect tags (<see cref="GraphLayers.TagsParameterId"/>, World Field publishing and gathering). Free text, no list:
/// the game may keep them as enums, hashes or its engine's tags. A tag "Battle.Enemy" matches a game query "Battle".
/// Stored on the effect root (GraphSnapshot.GameTags) and baked into the root render configuration as "gameTags";
/// the game adds its own when it creates an instance.
/// </summary>
public static class GameTags
{
    public const int MaxTags = 64;          // Core kLbMaxGameTags (package and creation tags together)
    public const int MaxTagBytes = 255;     // Core kLbMaxGameTagLength
    public const string RenderProperty = "gameTags";

    /// <summary>Trimmed, empty entries dropped, each kept once in the order written; null when none.</summary>
    public static IReadOnlyList<string>? Normalize(IEnumerable<string>? tags)
    {
        if (tags is null) return null;
        var result = new List<string>();
        foreach (var raw in tags)
        {
            var tag = raw?.Trim() ?? string.Empty;
            if (tag.Length != 0 && !result.Contains(tag, StringComparer.Ordinal)) result.Add(tag);
        }
        return result.Count == 0 ? null : result;
    }

    /// <summary>Splits text the user typed: one tag per line, or separated by commas.</summary>
    public static IReadOnlyList<string>? Parse(string? text) =>
        Normalize((text ?? string.Empty).Split(['\n', '\r', ','], StringSplitOptions.None));

    public static string Format(IReadOnlyList<string>? tags) => tags is null ? string.Empty : string.Join(", ", tags);

    /// <summary>Null when the tags can be compiled; otherwise why not.</summary>
    public static string? Error(IReadOnlyList<string>? tags)
    {
        if (tags is null) return null;
        if (tags.Count > MaxTags) return $"An effect has at most {MaxTags} game tags.";
        foreach (var tag in tags)
        {
            if (string.IsNullOrWhiteSpace(tag)) return "A game tag cannot be empty.";
            if (Encoding.UTF8.GetByteCount(tag) > MaxTagBytes) return $"A game tag has at most {MaxTagBytes} bytes: '{tag}'.";
        }
        return null;
    }
}
