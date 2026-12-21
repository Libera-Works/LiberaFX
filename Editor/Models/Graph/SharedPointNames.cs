using System.Text.Json;
using System.Text.Json.Serialization;
using System.Text.RegularExpressions;

namespace LiberaFx.Models.Graph;

// #201 Shared Point Sets (docs/design/shared-point-sets.md §3): the project's registry of shared names. A shared name
// is rooted at the asset that owns it ("SM_Chandelier_A/Candles"); effects read it by its stable id, so renaming it
// never cuts a reader. A group ("Castle/Candles") lists other names: an effect reading it reads all of them. Every
// name carries its attribute schema; the members of a group share one. Like the render target slots (#112) the list
// belongs to the team project; the compiler resolves ids against the active project's list.

/// <summary>One attribute a shared name carries besides the position (a Point Attributes type).</summary>
public sealed record SharedPointAttribute(string Name, string Type = "Float")
{
    public int Width => PointAttributeColumns.WidthOf(Type);
}

/// <summary>A registered shared name. <paramref name="Members"/>: the ids of the names a group reads; null for a name.</summary>
public sealed record SharedPointName(Guid Id, string Name, IReadOnlyList<SharedPointAttribute> Attributes,
    IReadOnlyList<Guid>? Members = null)
{
    [JsonIgnore] public bool IsGroup => Members is not null;
}

public static partial class SharedPointNames
{
    /// <summary>The reserved attribute every read may take: 1 while the point is published, 0 while it fades.</summary>
    public const string AliveAttribute = "Alive";
    public const int MaximumNames = 4096;
    public const int MaximumAttributes = 15;
    public const int MaximumNameBytes = 512;
    /// <summary>The most names one read expands to (Core kLbMaxSharedReadNames).</summary>
    public const int MaximumReadNames = 64;

    private static readonly JsonSerializerOptions Options = new(JsonSerializerDefaults.Web)
    {
        DefaultIgnoreCondition = JsonIgnoreCondition.WhenWritingNull
    };
    private static IReadOnlyList<SharedPointName> _current = [];

    /// <summary>The active project's registry. The editor sets it from the team project; tools and tests set their own.</summary>
    public static IReadOnlyList<SharedPointName> Current
    {
        get => _current;
        set
        {
            Validate(value);
            _current = value;
        }
    }

    public static void ResetCurrent() => _current = [];

    [GeneratedRegex(@"[\x00-\x1f\x7f]")]
    private static partial Regex ControlPattern();

    /// <summary>Core shared_points::validName: not empty, no leading or trailing '/', no "//", no control characters.</summary>
    public static bool IsValidName(string? name) =>
        name is { Length: > 0 } && System.Text.Encoding.UTF8.GetByteCount(name) <= MaximumNameBytes &&
        !name.StartsWith('/') && !name.EndsWith('/') && !name.Contains("//", StringComparison.Ordinal) &&
        !ControlPattern().IsMatch(name);

    public static SharedPointName? Find(Guid id) => id == Guid.Empty ? null : Current.FirstOrDefault(item => item.Id == id);
    public static SharedPointName? FindName(string? name) =>
        string.IsNullOrEmpty(name) ? null : Current.FirstOrDefault(item => item.Name == name);

    /// <summary>
    /// The entry a reader means: by id first (renames keep working), then by the name it last saw (a project whose
    /// list was recreated). Null when neither is registered.
    /// </summary>
    public static SharedPointName? Resolve(Guid id, string? name) => Find(id) ?? FindName(name);

    /// <summary>The names a read of <paramref name="entry"/> takes: itself, or a group's members in its order.</summary>
    public static IReadOnlyList<string> Expand(SharedPointName entry, IReadOnlyList<SharedPointName>? names = null)
    {
        names ??= Current;
        if (entry.Members is null) return [entry.Name];
        return entry.Members.Select(member => names.First(item => item.Id == member).Name).ToArray();
    }

    public static void Validate(IReadOnlyList<SharedPointName>? names)
    {
        if (names is null) throw new InvalidDataException("A shared name list is required.");
        if (names.Count > MaximumNames) throw new InvalidDataException($"A project registers at most {MaximumNames} shared names.");
        var ids = new HashSet<Guid>();
        var seen = new HashSet<string>(StringComparer.Ordinal);
        foreach (var entry in names)
        {
            if (entry is null || entry.Id == Guid.Empty) throw new InvalidDataException("Every shared name needs an id.");
            if (!IsValidName(entry.Name))
                throw new InvalidDataException($"Shared name '{entry.Name}': use the owning asset's name, then '/' and the selection (for example SM_Chandelier_A/Candles); no empty parts, no control characters, at most {MaximumNameBytes} bytes.");
            if (!ids.Add(entry.Id)) throw new InvalidDataException($"Shared name '{entry.Name}': its id is used twice.");
            if (!seen.Add(entry.Name)) throw new InvalidDataException($"Shared name '{entry.Name}' is registered twice.");
            ValidateAttributes(entry);
        }
        foreach (var group in names.Where(item => item.Members is not null))
        {
            if (group.Members!.Count is 0 or > MaximumReadNames)
                throw new InvalidDataException($"Group '{group.Name}' lists 1 to {MaximumReadNames} names.");
            if (group.Members.Distinct().Count() != group.Members.Count)
                throw new InvalidDataException($"Group '{group.Name}' lists a name twice.");
            foreach (var id in group.Members)
            {
                var member = names.FirstOrDefault(item => item.Id == id)
                    ?? throw new InvalidDataException($"Group '{group.Name}' lists a name that is not registered.");
                if (member.Members is not null)
                    throw new InvalidDataException($"Group '{group.Name}' lists group '{member.Name}'; list its names instead.");
                if (!SameSchema(member, group))
                    throw new InvalidDataException($"Group '{group.Name}': '{member.Name}' carries {Describe(member)}, the group {Describe(group)}. Give them the same attributes.");
            }
        }
    }

    private static void ValidateAttributes(SharedPointName entry)
    {
        if (entry.Attributes is null) throw new InvalidDataException($"Shared name '{entry.Name}' needs an attribute list (it may be empty).");
        if (entry.Attributes.Count > MaximumAttributes)
            throw new InvalidDataException($"Shared name '{entry.Name}' carries at most {MaximumAttributes} attributes.");
        var text = string.Join(", ", entry.Attributes.Select(item => $"{item?.Name}:{item?.Type}"));
        try { PointAttributeColumns.Parse(text); }
        catch (InvalidDataException ex) { throw new InvalidDataException($"Shared name '{entry.Name}': {ex.Message}"); }
        if (entry.Attributes.Any(item => item.Name == AliveAttribute))
            throw new InvalidDataException($"Shared name '{entry.Name}': '{AliveAttribute}' is given to every read; do not register it.");
    }

    public static bool SameSchema(SharedPointName left, SharedPointName right) =>
        left.Attributes.Count == right.Attributes.Count &&
        left.Attributes.Zip(right.Attributes).All(pair => pair.First.Name == pair.Second.Name && pair.First.Width == pair.Second.Width);

    private static string Describe(SharedPointName entry) =>
        entry.Attributes.Count == 0 ? "no attributes" : string.Join(", ", entry.Attributes.Select(item => $"{item.Name}:{item.Type}"));

    public static IReadOnlyList<SharedPointName> Parse(string json)
    {
        var names = JsonSerializer.Deserialize<List<SharedPointName>>(json, Options)
            ?? throw new InvalidDataException("The shared name list is empty.");
        Validate(names);
        return names;
    }

    public static string Serialize(IReadOnlyList<SharedPointName> names)
    {
        Validate(names);
        return JsonSerializer.Serialize(names, Options);
    }
}
