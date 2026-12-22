using System.Globalization;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using System.Text.Json.Serialization;
using System.Text.RegularExpressions;

namespace LiberaFx.Models.Graph;

// #290 Global Game I/O (docs/design/global-game-io.md §2): the project's list of inputs and outputs that every effect
// shares. The game sets a global input once and every effect that reads it has it; a global output reports to one place in
// the game. Effects and generated code refer to an entry by its id, so a rename cuts nothing in the effects.

/// <summary>
/// One entry of the list, as project.lfxsettings stores it. <paramref name="Kind"/>: <see cref="GlobalGameIo.InputProperty"/>,
/// <see cref="GlobalGameIo.InputSignal"/> or <see cref="GlobalGameIo.OutputSignal"/>. <paramref name="Type"/>: a name of
/// <see cref="GlobalGameIo.TypeNames"/>; null for a Signal without a value. <paramref name="Initial"/>: what an Input
/// Property holds until the game sets it (a number, true or false, or an array); null is zeros, for a Matrix the identity.
/// </summary>
public sealed record GlobalGameIoEntry(Guid Id, string Name, string Kind, string? Type = null, JsonElement? Initial = null, string? Note = null)
{
    /// <summary>The Property Value Type (Float 0 … World Position 7), or null for a Signal without a value.</summary>
    [JsonIgnore] public int? TypeIndex => GlobalGameIo.TypeIndexOf(Type);
    [JsonIgnore] public bool IsOutput => Kind == GlobalGameIo.OutputSignal;
    [JsonIgnore] public bool IsSignal => Kind != GlobalGameIo.InputProperty;
    /// <summary>The initial value's numbers; empty for a Signal.</summary>
    public IReadOnlyList<double> InitialLanes() => IsSignal || TypeIndex is not { } type ? [] : GlobalGameIo.Lanes(type, Initial);
}

public static partial class GlobalGameIo
{
    public const string InputProperty = "inputProperty";
    public const string InputSignal = "inputSignal";
    public const string OutputSignal = "outputSignal";
    public const int MaximumEntries = 4096;
    public const int MaximumNameLength = 64;
    public const int WorldPositionType = 7;
    public const int MatrixType = 5;
    public const int BoolType = 6;
    public static readonly IReadOnlyList<string> Kinds = [InputProperty, InputSignal, OutputSignal];
    /// <summary>In the order of the Property Value Type of an Input Property.</summary>
    public static readonly IReadOnlyList<string> TypeNames =
        ["Float", "Vector2", "Vector3", "Vector4", "Color", "Matrix", "Bool", "WorldPosition"];

    private static IReadOnlyList<GlobalGameIoEntry> _current = [];

    /// <summary>The active project's list. The editor sets it from the team project, the converter from --project.</summary>
    public static IReadOnlyList<GlobalGameIoEntry> Current
    {
        get => _current;
        set
        {
            Validate(value);
            _current = value;
        }
    }

    public static void ResetCurrent() => _current = [];

    [GeneratedRegex("^[A-Za-z][A-Za-z0-9_]*$")]
    private static partial Regex NamePattern();

    // Words of C++, C# and GDScript, and names that an engine's headers define as macros: the names become code.
    private static readonly HashSet<string> ReservedWords = new((
        "abstract alignas alignof and and_eq as asm assert async auto await base bitand bitor bool breakpoint break byte case catch char checked " +
        "class class_name compl const const_cast consteval constexpr constinit continue decimal decltype default delegate delete do double " +
        "dynamic_cast elif else enum event explicit export extends extern false finally fixed float for foreach friend func goto if " +
        "implicit in inline int interface internal is lock long match mutable namespace new not not_eq null noexcept nullptr object operator or " +
        "or_eq out override params pass preload private protected public readonly ref register reinterpret_cast requires return sbyte " +
        "sealed self short signal signed sizeof stackalloc static static_assert static_cast string struct super switch template this " +
        "thread_local throw true try typedef typeid typename typeof uint ulong unchecked union unsafe unsigned ushort using var virtual " +
        "void volatile when while xor xor_eq yield check checkf ensure verify TEXT PI TAU INF NAN TRUE FALSE NULL Outputs LiberaGlobals").Split(' '),
        StringComparer.Ordinal);

    public static bool IsValidName(string? name) =>
        name is { Length: > 0 and <= MaximumNameLength } && NamePattern().IsMatch(name) && !name.EndsWith('\n') && !ReservedWords.Contains(name);

    public static void RequireName(string? name)
    {
        if (name is not null && ReservedWords.Contains(name))
            throw new InvalidDataException($"'{name}' cannot be the name of a global: it is a word of the languages the names are written in.");
        if (!IsValidName(name))
            throw new InvalidDataException($"'{name}' cannot be the name of a global: use a letter, then letters, digits or '_', at most {MaximumNameLength}.");
    }

    public static int? TypeIndexOf(string? type)
    {
        for (var index = 0; index < TypeNames.Count; index++)
            if (TypeNames[index] == type) return index;
        return null;
    }

    public static int WidthOf(int type) => type switch { 0 or BoolType => 1, 1 => 2, 2 or WorldPositionType => 3, 3 or 4 => 4, MatrixType => 16, _ => throw new InvalidDataException("Unknown type of a global.") };

    /// <summary>The numbers of a value written in a project file; null is the default (zeros, or the identity Matrix).</summary>
    public static IReadOnlyList<double> Lanes(int type, JsonElement? value)
    {
        var width = WidthOf(type);
        if (value is not { ValueKind: not (JsonValueKind.Null or JsonValueKind.Undefined) } given)
            return type == MatrixType ? Enumerable.Range(0, 16).Select(lane => lane % 5 == 0 ? 1d : 0d).ToArray() : new double[width];
        if (type == BoolType)
            return given.ValueKind is JsonValueKind.True or JsonValueKind.False ? [given.GetBoolean() ? 1 : 0]
                : throw new InvalidDataException("the initial value of a Bool is true or false");
        var items = width == 1 ? [given] : given.ValueKind == JsonValueKind.Array ? given.EnumerateArray().ToArray() : [];
        if (items.Length != width || items.Any(item => item.ValueKind != JsonValueKind.Number || !item.TryGetDouble(out var number) || !float.IsFinite((float)number)))
            throw new InvalidDataException(width == 1 ? "the initial value of a Float is a number"
                : $"the initial value of a {TypeNames[type]} is {width} numbers in [ ]");
        return items.Select(item => item.GetDouble()).ToArray();
    }

    /// <summary>The value as the project file writes it.</summary>
    public static JsonElement Value(int type, IReadOnlyList<double> lanes) => type switch
    {
        BoolType => JsonSerializer.SerializeToElement(lanes[0] != 0),
        0 => JsonSerializer.SerializeToElement(lanes[0]),
        _ => JsonSerializer.SerializeToElement(lanes)
    };

    /// <summary>"1, 0, 0" as a value of the type; empty text is the default.</summary>
    public static JsonElement? ParseInitial(int type, string? text)
    {
        if (string.IsNullOrWhiteSpace(text)) return null;
        text = text.Trim().TrimStart('[').TrimEnd(']');
        if (type == BoolType && bool.TryParse(text, out var on)) return JsonSerializer.SerializeToElement(on);
        var numbers = text.Split(',', StringSplitOptions.TrimEntries).Select(item =>
            double.TryParse(item, NumberStyles.Float, CultureInfo.InvariantCulture, out var number) ? number : double.NaN).ToArray();
        if (numbers.Length != WidthOf(type) || numbers.Any(number => !double.IsFinite(number)) || type == BoolType)
            throw new InvalidDataException(type == BoolType ? "Write true or false." : $"Write {WidthOf(type)} number(s), separated by commas.");
        return Value(type, numbers);
    }

    public static string InitialText(GlobalGameIoEntry entry) => entry.TypeIndex == BoolType
        ? entry.InitialLanes() is [1] ? "true" : "false"
        : string.Join(", ", entry.InitialLanes().Select(lane => lane.ToString("R", CultureInfo.InvariantCulture)));

    public static GlobalGameIoEntry? Find(Guid id) => Find(Current, id);
    public static GlobalGameIoEntry? Find(IReadOnlyList<GlobalGameIoEntry> list, Guid id) =>
        id == Guid.Empty ? null : list.FirstOrDefault(item => item.Id == id);

    /// <summary>The entry of that name among the inputs or the outputs, without regard to case.</summary>
    public static GlobalGameIoEntry? FindName(bool output, string? name) => FindName(Current, output, name);
    public static GlobalGameIoEntry? FindName(IReadOnlyList<GlobalGameIoEntry> list, bool output, string? name) =>
        string.IsNullOrEmpty(name) ? null : list.FirstOrDefault(item => item.IsOutput == output && item.Name.Equals(name, StringComparison.OrdinalIgnoreCase));

    /// <summary>Entries whose name is nearly <paramref name="name"/>, the closest first ("BloodColour" → BloodColor).</summary>
    public static IReadOnlyList<GlobalGameIoEntry> Close(string name, string kind, int maximum = 3)
    {
        static string Plain(string text) => text.Replace("_", "", StringComparison.Ordinal).ToUpperInvariant();
        var wanted = Plain(name);
        if (wanted.Length == 0) return [];
        return Current.Where(item => item.Kind == kind).Select(item => (Item: item, Plain: Plain(item.Name)))
            .Select(item => (item.Item, Distance: wanted.Length >= 4 && item.Plain.Length >= 4 &&
                (item.Plain.StartsWith(wanted, StringComparison.Ordinal) || wanted.StartsWith(item.Plain, StringComparison.Ordinal)) ? 1 : Distance(wanted, item.Plain)))
            .Where(item => item.Distance <= Math.Max(1, wanted.Length / 4))
            .OrderBy(item => item.Distance).ThenBy(item => item.Item.Name, StringComparer.OrdinalIgnoreCase)
            .Take(maximum).Select(item => item.Item).ToArray();
    }

    private static int Distance(string left, string right)
    {
        var row = Enumerable.Range(0, right.Length + 1).ToArray();
        for (var i = 1; i <= left.Length; i++)
        {
            var diagonal = row[0];
            row[0] = i;
            for (var j = 1; j <= right.Length; j++)
                (diagonal, row[j]) = (row[j], Math.Min(Math.Min(row[j], row[j - 1]) + 1, diagonal + (left[i - 1] == right[j - 1] ? 0 : 1)));
        }
        return row[^1];
    }

    /// <summary>Checks a list. An entry without an id passes (<see cref="WithIds"/> gives it one when the file is saved).</summary>
    public static void Validate(IReadOnlyList<GlobalGameIoEntry>? list)
    {
        if (list is null) throw new InvalidDataException("A list of globals is required.");
        if (list.Count > MaximumEntries) throw new InvalidDataException($"A project has at most {MaximumEntries} globals.");
        var ids = new Dictionary<Guid, string>();
        var names = new Dictionary<(bool Output, string Name), string>();
        foreach (var entry in list)
        {
            if (entry is null) throw new InvalidDataException("The list of globals has an empty entry.");
            RequireName(entry.Name);
            if (!Kinds.Contains(entry.Kind))
                throw new InvalidDataException($"Global '{entry.Name}': the kind is '{entry.Kind}'; use {string.Join(", ", Kinds)}.");
            if (entry.Type is null ? !entry.IsSignal : entry.TypeIndex is null || entry.IsSignal && entry.TypeIndex == BoolType)
                throw new InvalidDataException($"Global '{entry.Name}': the type is '{entry.Type}'; use {string.Join(", ", TypeNames.Where(type => !entry.IsSignal || type != "Bool"))}" +
                    (entry.IsSignal ? ", or none for a Signal without a value." : "."));
            if (entry.IsSignal && entry.Initial is not null)
                throw new InvalidDataException($"Global '{entry.Name}': only an inputProperty has an initial value; a Signal carries its own.");
            try { _ = entry.InitialLanes(); }
            catch (InvalidDataException ex) { throw new InvalidDataException($"Global '{entry.Name}': {ex.Message}."); }
            if (entry.Id != Guid.Empty && !ids.TryAdd(entry.Id, entry.Name))
                throw new InvalidDataException($"Globals '{ids[entry.Id]}' and '{entry.Name}' have the same id {entry.Id:D}. Remove the id of the newer one; it gets its own when the file is saved.");
            if (!names.TryAdd((entry.IsOutput, entry.Name.ToUpperInvariant()), entry.Name))
                throw new InvalidDataException($"Global '{entry.Name}': the {(entry.IsOutput ? "outputs" : "inputs")} already have '{names[(entry.IsOutput, entry.Name.ToUpperInvariant())]}' (upper and lower case count as the same).");
        }
    }

    /// <summary>The list with an id for every entry that has none.</summary>
    public static IReadOnlyList<GlobalGameIoEntry> WithIds(IReadOnlyList<GlobalGameIoEntry> list) =>
        list.All(entry => entry.Id != Guid.Empty) ? list : list.Select(entry => entry.Id == Guid.Empty ? entry with { Id = Guid.NewGuid() } : entry).ToArray();

    /// <summary>The command line never writes the project file, so there an entry without an id is an error.</summary>
    public static IReadOnlyList<GlobalGameIoEntry> RequireIds(IReadOnlyList<GlobalGameIoEntry> list, string file) =>
        list.FirstOrDefault(entry => entry.Id == Guid.Empty) is not { } entry ? list
            : throw new InvalidDataException($"{file}: global '{entry.Name}' has no id. Open the project in the editor and save the list (Settings ▸ Project ▸ Global Game I/O), or write \"id\": \"{Guid.NewGuid():D}\" into it.");

    /// <summary>The id a name that is not in the list has inside effects and packages: the same in every effect.</summary>
    public static Guid ProvisionalId(bool output, string name) => new(SHA256.HashData(Encoding.UTF8.GetBytes(
        $"LiberaFx.GlobalGameIo.Provisional.v1:{(output ? "out" : "in")}:{name.ToUpperInvariant()}")).AsSpan(0, 16), bigEndian: true);
}
