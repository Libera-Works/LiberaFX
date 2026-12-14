namespace LiberaFx.Models.Graph;

/// <summary>#179 how the preview moves the effect's owner. Stationary, Circle and Sphere orbit the origin;
/// Drag follows the motion pad (the user moves the owner by hand); Path travels along points.</summary>
public enum PreviewMotionKind { Stationary, Circle, Sphere, Drag, Path }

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

    public bool Equals(PreviewMotion? other) =>
        other is not null && Kind == other.Kind && Radius.Equals(other.Radius) && Speed.Equals(other.Speed) &&
        DragRelease == other.DragRelease && PathSpeed.Equals(other.PathSpeed) && PathEnd == other.PathEnd &&
        PathPoints.SequenceEqual(other.PathPoints);

    public override int GetHashCode()
    {
        var hash = new HashCode();
        hash.Add(Kind); hash.Add(Radius); hash.Add(Speed); hash.Add(DragRelease); hash.Add(PathSpeed); hash.Add(PathEnd);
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
