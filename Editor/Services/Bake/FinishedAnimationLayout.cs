using System.Globalization;
using System.Numerics;

namespace LiberaFx.Services.Bake;

/// <summary>
/// How a finished texture says where a vertex or a piece is (#351, docs/design/vat-model.md, section 4). Tools differ in it, and nothing in the
/// file tells: <see cref="FinishedAnimation"/> finds it by trying, and the author can change it.
/// </summary>
/// <param name="Offsets">The numbers are added to the resting place; else they are the place.</param>
/// <param name="FromBelow">The rows count from the bottom of the picture: the second UV has its zero there.</param>
/// <param name="Axes">For effect X, Y and Z the axis of the file and its sign, as "-x,z,-y".</param>
/// <param name="Unit">Metres in one unit of the file.</param>
/// <param name="WFirst">Pieces: the rotation is stored as w, x, y, z.</param>
/// <param name="Backwards">Pieces: the rotation is stored as the way back to rest.</param>
public sealed record FinishedAnimationLayout(bool Offsets, bool FromBelow, string Axes, float Unit, bool WFirst = false, bool Backwards = false)
{
    /// <summary>The axes of the usual tools, then every other way to swap and turn three axes.</summary>
    public static readonly IReadOnlyList<string> AllAxes = Every();
    public static readonly IReadOnlyList<float> Units = [100, 1, 0.01f, 0.001f];

    // Y up and right-handed (as .glb), Z up and right-handed, Z up and left-handed (X forward), Y up and left-handed.
    private static string[] Every()
    {
        List<string> all = ["-x,y,z", "-x,z,-y", "y,z,x", "x,y,z"];
        foreach (var order in (string[])["xyz", "xzy", "yxz", "yzx", "zxy", "zyx"])
            for (var signs = 0; signs < 8; signs++)
            {
                var axes = string.Join(",", order.Select((axis, at) => (signs >> at & 1) != 0 ? $"-{axis}" : $"{axis}"));
                if (!all.Contains(axes)) all.Add(axes);
            }
        return [.. all];
    }

    /// <summary>One line that an author can read and change: "offsets; above; -x,z,-y; 0.01; xyzw; forward".</summary>
    public override string ToString() => string.Join("; ", Offsets ? "offsets" : "places", FromBelow ? "below" : "above", Axes,
        Unit.ToString("0.######", CultureInfo.InvariantCulture), WFirst ? "wxyz" : "xyzw", Backwards ? "back" : "forward");

    /// <summary>The layout of such a line; the last two, for the rotations of pieces, may be missing.</summary>
    public static FinishedAnimationLayout Parse(string text)
    {
        var parts = text.Split(';', StringSplitOptions.TrimEntries);
        bool Is(int at, string yes, string no)
        {
            var part = at < parts.Length ? parts[at] : no;
            return part == yes || (part == no ? false : throw Unknown($"'{part}' is neither {no} nor {yes}."));
        }
        InvalidDataException Unknown(string why) => new($"This is no layout of the textures: {why} Write auto, or a line such as offsets; above; -x,z,-y; 0.01; xyzw; forward.");
        if (parts.Length is < 4 or > 6) throw Unknown("it needs four to six parts.");
        if (!float.TryParse(parts[3], NumberStyles.Float, CultureInfo.InvariantCulture, out var unit) || !float.IsFinite(unit) || unit <= 0)
            throw Unknown($"'{parts[3]}' is no unit.");
        var axes = string.Join(",", parts[2].Split(',', StringSplitOptions.TrimEntries));
        AxisMap.Of(axes);
        return new(Is(0, "offsets", "places"), Is(1, "below", "above"), axes, unit, Is(4, "wxyz", "xyzw"), Is(5, "back", "forward"));
    }

    /// <summary>The axes as a matrix without the unit.</summary>
    internal AxisMap Map() => AxisMap.Of(Axes);
}

/// <summary>A swap of the axes and their signs.</summary>
internal readonly record struct AxisMap(int X, int Y, int Z, Vector3 Signs)
{
    public static AxisMap Of(string axes)
    {
        var parts = axes.Split(',', StringSplitOptions.TrimEntries);
        if (parts.Length != 3 || !FinishedAnimationLayout.AllAxes.Contains(string.Join(",", parts)))
            throw new InvalidDataException($"'{axes}' are no axes. Write for right, up and forward the axis of the file, for example -x,z,-y.");
        int Lane(int at) => parts[at][^1] - 'x';
        float Sign(int at) => parts[at][0] == '-' ? -1 : 1;
        return new(Lane(0), Lane(1), Lane(2), new(Sign(0), Sign(1), Sign(2)));
    }

    public Vector3 Turn(Vector3 value) => new Vector3(value[X], value[Y], value[Z]) * Signs;

    /// <summary>1 when a right hand stays a right hand, else -1.</summary>
    public float Hand => ((X, Y, Z) is (0, 1, 2) or (1, 2, 0) or (2, 0, 1) ? 1 : -1) * Signs.X * Signs.Y * Signs.Z;

    /// <summary>A rotation in the new axes: its axis turns with them, and a mirror turns it the other way.</summary>
    public Quaternion Turn(Quaternion value) => new(Turn(new Vector3(value.X, value.Y, value.Z)) * Hand, value.W);
}
