using System.Text.Json;
using System.Text.Json.Serialization;
using System.Text.RegularExpressions;
using LiberaFx.Converter.Cpu;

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

/// <summary>
/// #367 (docs/design/shared-point-sets.md §5a): the attribute names whose numbers a read converts from the game's axes and
/// units into the effect's, like Position. Any other name is plain numbers. A name's place in the list plus 1 is its
/// number in the package (Core shared_points::AttributeConversion), so the list only grows.
/// </summary>
public static class SharedPointConversions
{
    public const string Normal = "Normal";
    private static readonly SharedPointAttribute[] Fixed = [new(Normal, "Float3"), new("Velocity", "Float3"), new("Rotation", "Float4"), new("Radius")];

    public static string? TypeOf(string name) => Fixed.FirstOrDefault(item => item.Name == name)?.Type;

    /// <summary>The attribute's number in the package; 0: as sent. Throws when a fixed name has another type.</summary>
    public static int Code(SharedPointAttribute attribute)
    {
        var index = Array.FindIndex(Fixed, item => item.Name == attribute.Name);
        if (index >= 0 && Fixed[index].Width != attribute.Width)
            throw new InvalidDataException($"attribute '{attribute.Name}' is {attribute.Type}, but LIBERA FX converts this name from the game's axes and units as {Fixed[index].Type}. For other content choose another name.");
        return index + 1;
    }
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
    /// The names that the bundled samples read. They need no registration: a sample is opened in any project, and the command line has none.
    /// A project that registers one of them counts first.
    /// </summary>
    public static IReadOnlyList<SharedPointName> Bundled { get; } =
    [
        new(new("20100000-0000-0000-0000-0000000c0001"), "SM_Chandelier/Candles", []),
        new(new("19300000-0000-0000-0000-0000000c0001"), "SM_Chandelier/Chain", [new(PointSetConstraintCompilation.InvMassColumn)])
    ];

    /// <summary>
    /// The entry a reader means: by id first (renames keep working), then by the name it last saw (a project whose
    /// list was recreated), then one of <see cref="Bundled"/>. Null when there is none.
    /// </summary>
    public static SharedPointName? Resolve(Guid id, string? name) => Find(id) ?? FindName(name) ?? Bundled.FirstOrDefault(item => item.Id == id);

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
        if (entry.Attributes.Count(item => item?.Name == SharedPointConversions.Normal) > 1)
            throw new InvalidDataException($"Shared name '{entry.Name}': Attribute '{SharedPointConversions.Normal}' is declared twice.");
        var text = string.Join(", ", entry.Attributes.Where(item => item?.Name != SharedPointConversions.Normal).Select(item => $"{item?.Name}:{item?.Type}"));
        try { PointAttributeColumns.Parse(text); }
        catch (InvalidDataException ex) { throw new InvalidDataException($"Shared name '{entry.Name}': {ex.Message}"); }
        if (entry.Attributes.Any(item => item.Name == AliveAttribute))
            throw new InvalidDataException($"Shared name '{entry.Name}': '{AliveAttribute}' is given to every read; do not register it.");
    }

    public static bool SameSchema(SharedPointName left, SharedPointName right) =>
        left.Attributes.Count == right.Attributes.Count &&
        left.Attributes.Zip(right.Attributes).All(pair => pair.First.Name == pair.Second.Name && pair.First.Width == pair.Second.Width);

    private static string Describe(SharedPointName entry) =>
        entry.Attributes.Count == 0 ? "no attributes" : AttributeText(entry.Attributes);

    /// <summary>"Name:Type, …": the text <see cref="ParseAttributes"/> reads.</summary>
    public static string AttributeText(IReadOnlyList<SharedPointAttribute> attributes) =>
        string.Join(", ", attributes.Select(item => $"{item.Name}:{item.Type}"));

    /// <summary>Reads "Name:Type, …" as a user types it. No type: Float, or the type of a name LIBERA FX converts
    /// (<see cref="SharedPointConversions"/>), which takes no other. Throws with a readable message.</summary>
    public static IReadOnlyList<SharedPointAttribute> ParseAttributes(string? text)
    {
        var attributes = new List<SharedPointAttribute>();
        foreach (var entry in (text ?? "").Split([',', ';', '\n'], StringSplitOptions.RemoveEmptyEntries | StringSplitOptions.TrimEntries))
        {
            var parts = entry.Split(':', 2, StringSplitOptions.TrimEntries);
            var type = parts.Length > 1 ? parts[1] : SharedPointConversions.TypeOf(parts[0]) ?? "Float";
            var attribute = new SharedPointAttribute(parts[0], PointAttributeColumns.Types[PointAttributeColumns.WidthOf(type) - 1]);
            SharedPointConversions.Code(attribute);
            attributes.Add(attribute);
        }
        return attributes;
    }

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
