namespace LiberaFx.Models.Graph;

/// <summary>
/// What a Geometry Part node selects (#192, docs/design/geometry-plan.md). The nodes after it change only that part, up to the next
/// Geometry Part, or to a node that joins, copies or keeps.
/// </summary>
public sealed record GeometryPart
{
    public static readonly string[] Rules = ["box", "direction", "uv", "every", "everything"];
    public const int Box = 0, ByDirection = 1, Uv = 2, EveryFew = 3, Everything = 4;

    /// <summary>An index of <see cref="Rules"/>.</summary>
    public int By { get; init; }
    public float[] Center { get; init; } = [0, .5f, 0];
    public float[] Size { get; init; } = [10, 1, 10];
    public float[] Direction { get; init; } = [0, 1, 0];
    public float Angle { get; init; } = 45;
    public float[] UvFrom { get; init; } = [0, 0];
    public float[] UvTo { get; init; } = [1, .5f];
    public int First { get; init; }
    public int Run { get; init; } = 1;
    public int Every { get; init; } = 2;
    /// <summary>What the rule does not take.</summary>
    public bool Rest { get; init; }

    /// <summary>A box and a range of the UV take points; a direction and a count take triangles.</summary>
    public bool OnTriangles => By is ByDirection or EveryFew;

    /// <summary>Whether a point can go in or out when the points move.</summary>
    public bool FollowsPoints => By is Box or ByDirection;

    public void Validate(string node)
    {
        var wrong = By switch
        {
            Box when Size.Any(size => size < 0) => "a Size that is not negative",
            ByDirection when Direction.Sum(axis => (double)axis * axis) <= 1e-12 => "a Direction that is not 0",
            ByDirection when Angle is < 0 or > 180 => "an Angle from 0 to 180 degrees",
            EveryFew when First < 0 || Run < 1 || Every < Run => "a First from 0 on, and a How many from 1 to Out of",
            _ => null
        };
        if (wrong is not null) throw new InvalidDataException($"'{node}' needs {wrong}.");
    }

    /// <summary>For each row, the row of the Geometry Part whose part its geometry still has selected, or -1.</summary>
    public static int[] Selected(IReadOnlyList<GeometryRow> rows)
    {
        var selected = new int[rows.Count];
        for (var index = 0; index < rows.Count; index++)
            selected[index] = rows[index] switch
            {
                { Part.By: Everything } => -1,
                { Part: not null } => index,
                { Modifier: not null } row => selected[row.Inputs[0]],
                _ => -1
            };
        return selected;
    }

    /// <summary>Refuses what Core refuses, with the names of the nodes.</summary>
    public static void Check(IReadOnlyList<GeometryRow> rows, bool[] changing)
    {
        var selected = Selected(rows);
        for (var index = 0; index < rows.Count; index++)
        {
            var row = rows[index];
            if (row.Inputs.Count == 0 || selected[row.Inputs[0]] is var part && part < 0 && !row.Keeps) continue;
            if (row.Keeps && part < 0)
                throw new InvalidDataException($"'{row.Name}' keeps a part, but none is selected. Put a Geometry Part before it.");
            if (row.Keeps && rows[part].Part!.FollowsPoints && changing[rows[part].Inputs[0]])
                throw new InvalidDataException($"'{row.Name}' cannot keep the part of '{rows[part].Name}': the points move while playing, so the part would change its size. Put both before the node that moves, or select by UV or every few triangles.");
            if (row.Modifier is { } modifier && GeometryBudget.Enabled(modifier) && AddsPoints(modifier))
                throw new InvalidDataException($"'{row.Name}' adds points, so it cannot change only the part of '{rows[part].Name}'. Put a Geometry Keep Part before it and join the rest with a Merge, or select everything before it.");
        }
    }

    private static bool AddsPoints(ProceduralModifier modifier) => ProceduralResourceSchema.ModifierNames[modifier.Kind] is "Array" or "Subdivide" or "Solidify" ||
        ProceduralResourceSchema.ModifierNames[modifier.Kind] is "Mirror" && (modifier.Flags & 8) != 0;
}
