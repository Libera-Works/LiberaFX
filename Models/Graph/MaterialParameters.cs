using System.Text.Json.Serialization;
using System.Text.RegularExpressions;

namespace LiberaFx.Models.Graph;

// #300 (docs/design/shared-materials.md, section 4): the parameters a project adds to the values LIBERA FX passes to a
// material per particle, as instance data, so the draws that use them still merge. A parameter's place in the list is its
// number, so the list only grows: removing one keeps its entry as retired and its channels are never given to another.

/// <summary>One project parameter: four floats. <paramref name="Lanes"/> says what x, y, z and w hold (shown to people).</summary>
public sealed record MaterialParameter(string Name, string Meaning = "", IReadOnlyList<string>? Lanes = null,
    IReadOnlyList<float>? Default = null, [property: JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingDefault)] bool Retired = false)
{
    public float DefaultLane(int lane) => Default is { } values && lane < values.Count ? values[lane] : 0;
}

/// <summary>The project's list. <paramref name="Owner"/> names the project in full names: <c>studio.params/Glow</c>.</summary>
public sealed partial record MaterialParameterList(string Owner, IReadOnlyList<MaterialParameter> Parameters)
{
    public const int Lanes = 4;
    /// <summary>Channels 0-31 are LIBERA FX's own.</summary>
    public const int FirstChannel = 32;
    /// <summary>At most 32 project parameters (user, 2026-12-18): channels 32-159. Retired entries count.</summary>
    public const int Maximum = 32;
    public const string ReservedOwner = "libera";
    public const int MaximumNameLength = 64, MaximumTextLength = 512;

    public static int Channel(int index) => FirstChannel + index * Lanes;
    public string FullName(MaterialParameter parameter) => $"{Owner}.params/{parameter.Name}";

    /// <summary>The place of a parameter in use by full name, or -1.</summary>
    public int IndexOf(string? fullName)
    {
        for (var index = 0; index < Parameters.Count; ++index)
            if (!Parameters[index].Retired && FullName(Parameters[index]) == fullName) return index;
        return -1;
    }

    // Both become identifiers in HLSL and Godot shaders. "__" is reserved in GLSL.
    [GeneratedRegex("^[a-z][a-z0-9]*(_[a-z0-9]+)*$")]
    private static partial Regex OwnerPattern();
    [GeneratedRegex("^[A-Za-z][A-Za-z0-9]*(_[A-Za-z0-9]+)*$")]
    private static partial Regex NamePattern();

    public static bool IsValidOwner(string? owner) =>
        owner is { Length: > 0 and <= MaximumNameLength } && owner != ReservedOwner && OwnerPattern().IsMatch(owner);

    public static void Validate(MaterialParameterList? list)
    {
        if (list is null) return;
        if (list.Owner == ReservedOwner) throw new InvalidDataException($"Material parameters: the owner '{ReservedOwner}' is LIBERA FX's own.");
        if (!IsValidOwner(list.Owner))
            throw new InvalidDataException($"Material parameters: the owner '{list.Owner}' must be lower-case letters, digits and single '_', starting with a letter.");
        if (list.Parameters is null) throw new InvalidDataException("Material parameters: a list is required.");
        if (list.Parameters.Count > Maximum)
            throw new InvalidDataException($"Material parameters: a project has at most {Maximum} (channels {FirstChannel}-{Channel(Maximum) - 1}); retired ones count, because their channels are never reused.");
        var names = new HashSet<string>(StringComparer.Ordinal);
        foreach (var item in list.Parameters)
        {
            if (item is null || item.Name is not { Length: > 0 and <= MaximumNameLength } || !NamePattern().IsMatch(item.Name))
                throw new InvalidDataException($"Material parameters: the name '{item?.Name}' must be letters, digits and single '_', starting with a letter.");
            // A retired name stays taken: a package made before would read the new parameter's channels.
            if (!names.Add(item.Name)) throw new InvalidDataException($"Material parameters: '{item.Name}' is in the list twice (a retired name is not used again).");
            if (!Text(item.Meaning) || item.Lanes is { } lanes && (lanes.Count > Lanes || !lanes.All(Text)))
                throw new InvalidDataException($"Material parameters: '{item.Name}' has a meaning or lane text that is too long, spans lines, or names more than {Lanes} lanes.");
            if (item.Default is { } values && (values.Count != Lanes || !values.All(float.IsFinite)))
                throw new InvalidDataException($"Material parameters: '{item.Name}' needs {Lanes} finite default values.");
        }

        static bool Text(string? value) => value is { Length: <= MaximumTextLength } && !value.Any(char.IsControl);
    }

    /// <summary>
    /// Whether <paramref name="next"/> only appends to <paramref name="current"/> and retires entries: the owner, the order and
    /// the names stay, and a retired entry stays retired. Meaning, lane texts and defaults may change.
    /// </summary>
    public static void RequireAppendOnly(MaterialParameterList? current, MaterialParameterList? next)
    {
        if (current is null || current.Parameters.Count == 0) return;
        if (next is null || next.Parameters.Count < current.Parameters.Count)
            throw new InvalidDataException("Material parameters are never deleted: retire one instead, so its channels are not given to another.");
        if (next.Owner != current.Owner)
            throw new InvalidDataException($"Material parameters: the owner stays '{current.Owner}' once a parameter exists; effects and materials store it.");
        for (var index = 0; index < current.Parameters.Count; ++index)
        {
            var (before, after) = (current.Parameters[index], next.Parameters[index]);
            if (before.Name != after.Name)
                throw new InvalidDataException($"Material parameters: entry {index} stays '{before.Name}'; add a new parameter instead of renaming or moving it.");
            if (before.Retired && !after.Retired) throw new InvalidDataException($"Material parameters: '{before.Name}' is retired and stays so.");
        }
    }

    /// <summary>The list with one more parameter at the end.</summary>
    public static MaterialParameterList Append(MaterialParameterList? current, string? owner, MaterialParameter parameter)
    {
        var next = current is { Parameters.Count: > 0 }
            ? new MaterialParameterList(string.IsNullOrEmpty(owner) ? current.Owner : owner, [.. current.Parameters, parameter])
            : new MaterialParameterList(string.IsNullOrEmpty(owner) ? current?.Owner ?? "" : owner, [parameter]);
        Validate(next);
        RequireAppendOnly(current, next);
        return next;
    }

    /// <summary>The list with the named parameter retired.</summary>
    public MaterialParameterList Retire(string name)
    {
        if (!Parameters.Any(item => item.Name == name && !item.Retired))
            throw new InvalidDataException($"Material parameters: no parameter '{name}' is in use.");
        return this with { Parameters = Parameters.Select(item => item.Name == name ? item with { Retired = true } : item).ToArray() };
    }
}
