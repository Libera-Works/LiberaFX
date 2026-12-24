namespace LiberaFx.Converter.Gpu;

/// <summary>One Constraint Shape as authored (#193, docs/design/constraint-domain.md §12): linked points are held outside
/// (or inside) it in every iteration of the Constraint. Names and defaults are the CPU card's.</summary>
public sealed record ConstraintShapeSettings
{
    /// <summary>"plane", "sphere" or "box".</summary>
    public string Shape { get; init; } = "plane";
    /// <summary>Plane: points stay on the side the normal points to, <see cref="Offset"/> metres along it.</summary>
    public double[] Normal { get; init; } = [0, 1, 0];
    public double Offset { get; init; }
    /// <summary>Sphere and Box: the middle, in the points' space (metres).</summary>
    public double[] Center { get; init; } = [0, 0, 0];
    public double Radius { get; init; } = 0.5;
    /// <summary>Box: half its size along each axis; a negative one counts as 0.</summary>
    public double[] HalfSize { get; init; } = [0.5, 0.5, 0.5];
    /// <summary>Sphere and Box: points stay in it instead of out of it.</summary>
    public bool Inside { get; init; }
}

/// <summary>A shape as the solvers take it: <see cref="Shape"/> 0 Plane, 1 Sphere, 2 Box; Center = a point of the plane or
/// the middle; Size = the plane's unit normal, (radius, 0, 0) or the box's half size (the Collide nodes' inputs).</summary>
public sealed record ConstraintShape(int Shape, bool Inside, double[] Center, double[] Size)
{
    /// <summary>The shape word both solvers read: the kind, and 4 when points stay inside.</summary>
    public uint Kind => (uint)Shape | (Inside ? 4u : 0u);

    /// <summary>#461 CPU: the ids of the four rows of its Matrix in the effect's program; null when it stands still.</summary>
    public IReadOnlyList<Guid>? Rows { get; init; }
}

public static class ConstraintShapes
{
    /// <summary>The most shapes one Constraint takes: kLbMaxConstraintShapes in Core and the engines. Every shape is tested
    /// for every point in every iteration, so the limit is about time.</summary>
    public const int Maximum = 8;

    public static IReadOnlyList<string> Kinds => GpuCollideLowering.Shapes;

    /// <summary>Checks the shape; a problem is thrown with <paramref name="label"/> (the card) in front.</summary>
    public static ConstraintShape Compile(ConstraintShapeSettings settings, string label)
    {
        bool Finite(double value) => double.IsFinite(value) && float.IsFinite((float)value);
        double[] Vector(double[]? value, string name) => value is { Length: 3 } && value.All(Finite) ? value
            : throw new InvalidDataException($"{label}: {name} must be a finite vector.");
        double Number(double value, string name) => Finite(value) ? value : throw new InvalidDataException($"{label}: {name} must be a finite number.");
        var kind = Array.IndexOf(Kinds.ToArray(), settings.Shape);
        switch (kind)
        {
            case GpuCollideLowering.Plane:
                var normal = Vector(settings.Normal, "Normal");
                var length = Math.Sqrt(normal.Sum(lane => lane * lane));
                if (!(length > 0) || !double.IsFinite(length)) throw new InvalidDataException($"{label}: Normal must not be zero.");
                var unit = normal.Select(lane => lane / length).ToArray();
                var offset = Number(settings.Offset, "Offset");
                return new ConstraintShape(kind, false, [.. unit.Select(lane => lane * offset)], unit);
            case GpuCollideLowering.Sphere:
                var radius = Number(settings.Radius, "Radius");
                if (radius < 0) throw new InvalidDataException($"{label}: Radius must be 0 or more.");
                return new ConstraintShape(kind, settings.Inside, Vector(settings.Center, "Center"), [radius, 0, 0]);
            case GpuCollideLowering.Box:
                return new ConstraintShape(kind, settings.Inside, Vector(settings.Center, "Center"),
                    [.. Vector(settings.HalfSize, "Half size").Select(lane => Math.Max(lane, 0))]);
            default:
                throw new InvalidDataException($"{label}: Shape must be plane, sphere or box.");
        }
    }

    /// <summary>The error for a Constraint with too many shapes; <paramref name="label"/> is the first card past the limit.</summary>
    public static string TooMany(string label, string constraint) =>
        $"{label}: a Constraint has at most {Maximum} shapes, and this is number {Maximum + 1} of {constraint}. Remove a shape, or put several into one (a Box for a few Planes).";
}
