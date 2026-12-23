using LiberaFx.Models.Graph;

namespace LiberaFx.Services.PointSets.Files;

/// <summary>A value of a file that an author wants (docs/design/point-files.md §3): it becomes the attribute <paramref name="Name"/>.</summary>
public sealed record PointFilePick(string Name, string Value)
{
    /// <summary>A value with a longer name in its file cannot be chosen.</summary>
    public const int MaxFileName = 64;

    /// <summary>The choice as a card keeps it: a line "attribute=value of the file" each. An attribute name has no =.</summary>
    public static string Text(IEnumerable<PointFilePick> picks) => string.Join('\n', picks.Select(pick => pick.Name + "=" + pick.Value));

    /// <summary>Reads <see cref="Text"/>. A line without an attribute name takes the one that <see cref="NameFor"/> makes.</summary>
    public static IReadOnlyList<PointFilePick> Parse(string text)
    {
        var picks = new List<PointFilePick>();
        foreach (var line in text.Split('\n', StringSplitOptions.RemoveEmptyEntries | StringSplitOptions.TrimEntries))
        {
            var sign = line.IndexOf('=');
            var pick = sign < 0 ? new PointFilePick(NameFor(line, 0, picks.Select(other => other.Name)), line) : new(line[..sign].Trim(), line[(sign + 1)..].Trim());
            if (!PointAttributeColumns.IsName(pick.Name))
                throw new InvalidDataException(PointAttributeColumns.IsBuiltIn(pick.Name)
                    ? $"'{pick.Name}' is a built-in attribute; give the value '{pick.Value}' another name."
                    : $"'{pick.Name}' cannot be the name of an attribute: start with a letter or _ and use only letters, digits and _ (up to {PointAttributeColumns.MaximumNameLength}).");
            if (pick.Value.Length is 0 or > MaxFileName) throw new InvalidDataException($"Attribute '{pick.Name}' needs the name of a value of the file.");
            if (picks.Any(other => other.Name == pick.Name)) throw new InvalidDataException($"Two values of the file have the attribute name '{pick.Name}'. Give each its own.");
            if (picks.Any(other => other.Value == pick.Value)) throw new InvalidDataException($"The value '{pick.Value}' of the file is chosen twice.");
            picks.Add(pick);
        }
        if (picks.Count > PointAttributeColumns.MaximumColumns)
            throw new InvalidDataException($"A Point Set has at most {PointAttributeColumns.MaximumColumns} attributes of its own; {picks.Count} values are chosen.");
        return picks;
    }

    /// <summary>
    /// The attribute name a value starts with: its own, as far as that is a name, and with a _ behind it where the name is taken or
    /// means something else here. A width of 0 is one that nobody knows yet.
    /// </summary>
    public static string NameFor(string value, int width, IEnumerable<string> taken)
    {
        var name = string.Concat(value.Select(letter => char.IsAsciiLetterOrDigit(letter) ? letter : '_'));
        if (name.Length == 0 || char.IsAsciiDigit(name[0])) name = "_" + name;
        name = name[..Math.Min(name.Length, PointAttributeColumns.MaximumNameLength - 8)];
        var used = taken.ToHashSet(StringComparer.Ordinal);
        while (!PointAttributeColumns.IsName(name) || used.Contains(name) || width > 0 && ReservedWidth(name) is { } other && other != width) name += "_";
        return name;
    }

    /// <summary>The width of a name whose numbers turn with the axes and scale with the unit (#367), or null for any other name.</summary>
    public static int? ReservedWidth(string name) => SharedPointConversions.TypeOf(name) is { } type ? PointAttributeColumns.WidthOf(type) : null;
}
