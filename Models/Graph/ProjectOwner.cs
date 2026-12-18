using System.Text.RegularExpressions;

namespace LiberaFx.Models.Graph;

/// <summary>
/// The project's one owner name (top-level <c>owner</c> in project.lfxsettings): the first part of every full name the project
/// gives out, <c>&lt;owner&gt;.params/Glow</c> (#300) and <c>&lt;owner&gt;.nodes.&lt;area&gt;</c> (#294). Every feature that uses it checks it here.
/// </summary>
public static partial class ProjectOwner
{
    /// <summary>LIBERA FX's own names.</summary>
    public const string Reserved = "libera";
    public const int MaximumLength = 64;

    // It becomes part of identifiers in HLSL and Godot shaders. "__" is reserved in GLSL.
    [GeneratedRegex("^[a-z][a-z0-9]*(_[a-z0-9]+)*$")]
    private static partial Regex Pattern();

    public static bool IsValid(string? owner) =>
        owner is { Length: > 0 and <= MaximumLength } && owner != Reserved && Pattern().IsMatch(owner);

    public static void Validate(string? owner)
    {
        if (owner == Reserved) throw new InvalidDataException($"The project owner '{Reserved}' is LIBERA FX's own.");
        if (!IsValid(owner))
            throw new InvalidDataException($"The project owner '{owner}' must be lower-case letters, digits and single '_', starting with a letter.");
    }

    /// <summary>Refuses another owner while something uses the current one. <paramref name="users"/> names what does.</summary>
    public static void RequireUnchanged(string? current, string? next, IReadOnlyList<string> users)
    {
        if (current != next && users.Count > 0)
            throw new InvalidDataException($"The project owner stays '{current}': effects and materials store names that start with it ({string.Join(", ", users.Take(3))}{(users.Count > 3 ? ", …" : "")}).");
    }
}
