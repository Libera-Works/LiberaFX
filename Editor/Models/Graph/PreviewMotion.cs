namespace LiberaFx.Models.Graph;

/// <summary>#179 how the preview moves the effect's owner. Stationary, Circle and Sphere orbit the origin;
/// Drag follows the motion pad (the user moves the owner by hand); Path travels along points; Scatter plays several
/// instances at random places in a box at once; Graph asks the document's Motion graph where each copy stands (#187,
/// <see cref="PreviewMotionGraph"/>).</summary>
public enum PreviewMotionKind { Stationary, Circle, Sphere, Drag, Path, Scatter, Graph }

/// <summary>#179 what the owner does when the drag on the motion pad ends: stay where it was let go, or go back to
/// the origin.</summary>
public enum PreviewDragRelease { Stay, Return }

/// <summary>#179 what a path does at its last point: Loop closes the path (last point back to the first, no jump),
/// PingPong travels back the same way.</summary>
public enum PreviewPathEnd { Loop, PingPong }

/// <summary>#179 a point in effect space, in metres (X right, Y up, Z forward).</summary>
public readonly record struct PreviewPoint(double X, double Y, double Z);

/// <summary>
/// #179 the preview motion of an effect (root only, saved in the .lfxproj like the #178 preview range, never in a
/// package). Null on the root snapshot means Stationary. Everyone who opens the file previews the same motion; the
/// engines only apply the owner offset the editor sends.
/// </summary>
public sealed record PreviewMotion
{
    public const double PositionLimit = 1000;
    public const int MaxPathPoints = 64;
    public const int MaxInstances = 64;

    /// <summary>The place with each coordinate within the limit; 0 for one that is no number.</summary>
    internal static PreviewPoint InsideLimit(PreviewPoint place)
    {
        static double Inside(double value) => double.IsFinite(value) ? Math.Clamp(value, -PositionLimit, PositionLimit) : 0;
        return new(Inside(place.X), Inside(place.Y), Inside(place.Z));
    }

    public PreviewMotionKind Kind { get; init; }
    /// <summary>Circle and Sphere: the orbit radius in metres.</summary>
    public double Radius { get; init; } = 2;
    /// <summary>Circle and Sphere: radians per second.</summary>
    public double Speed { get; init; } = 1;
    public PreviewDragRelease DragRelease { get; init; }
    /// <summary>Path: the points the owner passes through (Catmull-Rom); with fewer than two it stays on the first
    /// point (or the origin).</summary>
    public IReadOnlyList<PreviewPoint> PathPoints { get; init; } = [];
    /// <summary>Path: metres per second along the path.</summary>
    public double PathSpeed { get; init; } = 2;
    public PreviewPathEnd PathEnd { get; init; }
    /// <summary>Path: the owner turns to face along the path (its forward, +Z, follows the tangent).</summary>
    public bool PathOrient { get; init; }
    /// <summary>Scatter and Graph: how many copies play at once (1-64).</summary>
    public int ScatterCount { get; init; } = 5;
    /// <summary>Scatter: the box's half size in metres; each instance is placed in ±this around the origin.</summary>
    public PreviewPoint ScatterSize { get; init; } = new(2, 0, 2);
    /// <summary>Scatter: each instance also turns by a random angle around Y.</summary>
    public bool ScatterRandomYaw { get; init; }
    /// <summary>Scatter: the random seed; the places are drawn again on every loop of the timeline.</summary>
    public int ScatterSeed { get; init; } = 1;

    /// <summary>How many copies of the effect play.</summary>
    [System.Text.Json.Serialization.JsonIgnore]
    public int Copies => Kind is PreviewMotionKind.Scatter or PreviewMotionKind.Graph ? ScatterCount : 1;

    // A new graph is a ring, which one copy does not show; Circle and Sphere stay the one copy that they are.
    internal int CopiesAsGraph => Kind is PreviewMotionKind.Circle or PreviewMotionKind.Sphere ? 1 : ScatterCount;

    public bool Equals(PreviewMotion? other) =>
        other is not null && Kind == other.Kind && Radius.Equals(other.Radius) && Speed.Equals(other.Speed) &&
        DragRelease == other.DragRelease && PathSpeed.Equals(other.PathSpeed) && PathEnd == other.PathEnd &&
        PathOrient == other.PathOrient && ScatterCount == other.ScatterCount && ScatterSize == other.ScatterSize &&
        ScatterRandomYaw == other.ScatterRandomYaw && ScatterSeed == other.ScatterSeed &&
        PathPoints.SequenceEqual(other.PathPoints);

    public override int GetHashCode()
    {
        var hash = new HashCode();
        hash.Add(Kind); hash.Add(Radius); hash.Add(Speed); hash.Add(DragRelease); hash.Add(PathSpeed); hash.Add(PathEnd);
        hash.Add(PathOrient); hash.Add(ScatterCount); hash.Add(ScatterSize); hash.Add(ScatterRandomYaw); hash.Add(ScatterSeed);
        foreach (var point in PathPoints) hash.Add(point);
        return hash.ToHashCode();
    }

    /// <summary>Null for the default (Stationary with default settings), so an untouched document stores nothing.</summary>
    public static PreviewMotion? Normalize(PreviewMotion? motion) => motion is null || motion == new PreviewMotion() ? null : motion;

    public static void Validate(PreviewMotion? motion)
    {
        if (motion is null) return;
        if (!Enum.IsDefined(motion.Kind) || !Enum.IsDefined(motion.DragRelease) || !Enum.IsDefined(motion.PathEnd))
            throw new InvalidDataException("The preview motion has an unknown kind, release or path end.");
        if (!double.IsFinite(motion.Radius) || motion.Radius is < 0 or > PositionLimit)
            throw new InvalidDataException($"The preview motion radius must be 0 to {PositionLimit} m.");
        if (!double.IsFinite(motion.Speed) || motion.Speed is < 0 or > 100)
            throw new InvalidDataException("The preview motion speed must be 0 to 100 radians per second.");
        if (!double.IsFinite(motion.PathSpeed) || motion.PathSpeed is < 0 or > 1000)
            throw new InvalidDataException("The preview path speed must be 0 to 1000 m/s.");
        if (motion.ScatterCount is < 1 or > MaxInstances)
            throw new InvalidDataException($"The preview plays 1 to {MaxInstances} copies.");
        if (!InRange(motion.ScatterSize.X) || !InRange(motion.ScatterSize.Y) || !InRange(motion.ScatterSize.Z) ||
            motion.ScatterSize.X < 0 || motion.ScatterSize.Y < 0 || motion.ScatterSize.Z < 0)
            throw new InvalidDataException($"The scatter box size must be 0 to {PositionLimit} m on each axis.");
        if (motion.PathPoints is null || motion.PathPoints.Count > MaxPathPoints)
            throw new InvalidDataException($"A preview path has at most {MaxPathPoints} points.");
        foreach (var point in motion.PathPoints)
        {
            if (!InRange(point.X) || !InRange(point.Y) || !InRange(point.Z))
                throw new InvalidDataException($"Preview path points must be finite and within ±{PositionLimit} m.");
        }
    }

    public static bool InRange(double value) => double.IsFinite(value) && Math.Abs(value) <= PositionLimit;
}
