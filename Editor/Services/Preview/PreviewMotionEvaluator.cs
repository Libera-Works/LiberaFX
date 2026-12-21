using LiberaFx.Models.Graph;

namespace LiberaFx.Services.Preview;

/// <summary>
/// #179 the owner offset (effect space, metres) the preview sends to the engines for a motion at a timeline time.
/// Circle, Sphere and Path follow the timeline (scrubbing shows the same place); Drag follows the motion pad.
/// </summary>
public static class PreviewMotionEvaluator
{
    private const int SamplesPerSegment = 32;

    public static double[] Offset(PreviewMotion? motion, double seconds, PreviewPoint? dragPosition)
    {
        // Engines refuse offsets beyond ±1000 m; a path can overshoot its points a little.
        var offset = RawOffset(motion ?? new PreviewMotion(), seconds, dragPosition);
        for (var lane = 0; lane < 3; lane++)
            offset[lane] = double.IsFinite(offset[lane])
                ? Math.Clamp(offset[lane], -PreviewMotion.PositionLimit, PreviewMotion.PositionLimit) : 0;
        return offset;
    }

    private static double[] RawOffset(PreviewMotion motion, double seconds, PreviewPoint? dragPosition)
    {
        switch (motion.Kind)
        {
            case PreviewMotionKind.Circle:
            case PreviewMotionKind.Sphere:
            {
                var angle = seconds * motion.Speed;
                var elevation = motion.Kind == PreviewMotionKind.Sphere ? Math.Sin(angle * .7) * Math.PI * .5 : 0;
                var horizontal = Math.Cos(elevation) * motion.Radius;
                return [Math.Cos(angle) * horizontal, Math.Sin(elevation) * motion.Radius, Math.Sin(angle) * horizontal];
            }
            case PreviewMotionKind.Drag:
                return dragPosition is { } drag ? [drag.X, drag.Y, drag.Z] : [0, 0, 0];
            case PreviewMotionKind.Path:
            {
                var point = PathPosition(motion, seconds);
                return [point.X, point.Y, point.Z];
            }
            default:
                return [0, 0, 0];
        }
    }

    /// <summary>
    /// The owner matrices of every preview instance (row-major, column vectors, effect space in metres: the basis
    /// vectors in columns 0-2, the place in column 3). One instance for every motion but Scatter. Scatter draws its
    /// places again on every loop of the timeline (<paramref name="loopCount"/>), the same way every time.
    /// </summary>
    public static double[][] Instances(PreviewMotion? motion, double seconds, long loopCount, PreviewPoint? dragPosition)
    {
        motion ??= new PreviewMotion();
        if (motion.Kind == PreviewMotionKind.Scatter)
        {
            var instances = new double[motion.ScatterCount][];
            for (var index = 0; index < instances.Length; index++)
            {
                double Draw(int lane) => Random01(motion.ScatterSeed, loopCount, index, lane);
                var size = motion.ScatterSize;
                var place = new PreviewPoint((Draw(0) * 2 - 1) * size.X, (Draw(1) * 2 - 1) * size.Y, (Draw(2) * 2 - 1) * size.Z);
                var yaw = motion.ScatterRandomYaw ? Draw(3) * 2 * Math.PI : 0;
                instances[index] = Yawed(place, yaw);
            }
            return instances;
        }
        var offset = Offset(motion, seconds, dragPosition);
        var point = new PreviewPoint(offset[0], offset[1], offset[2]);
        if (motion.Kind == PreviewMotionKind.Path && motion.PathOrient && motion.PathPoints.Count >= 2 && motion.PathSpeed > 0)
        {
            // The tangent from a short step either side (a ping-pong path faces the way it travels).
            var step = 0.01 / motion.PathSpeed;
            var behind = PathPosition(motion, Math.Max(0, seconds - step));
            var ahead = PathPosition(motion, seconds + step);
            return [Facing(point, new(ahead.X - behind.X, ahead.Y - behind.Y, ahead.Z - behind.Z))];
        }
        return [Yawed(point, 0)];
    }

    /// <summary>A matrix that turns by <paramref name="yaw"/> radians around Y (forward +Z towards +X) at a place.</summary>
    public static double[] Yawed(PreviewPoint place, double yaw)
    {
        var cos = Math.Cos(yaw);
        var sin = Math.Sin(yaw);
        return [cos, 0, sin, Clamp(place.X), 0, 1, 0, Clamp(place.Y), -sin, 0, cos, Clamp(place.Z), 0, 0, 0, 1];
    }

    /// <summary>A matrix whose forward (+Z) points along <paramref name="direction"/>, up (+Y) as close to world up as
    /// it can; a vertical or zero direction keeps the identity rotation.</summary>
    public static double[] Facing(PreviewPoint place, PreviewPoint direction)
    {
        var length = Math.Sqrt(direction.X * direction.X + direction.Y * direction.Y + direction.Z * direction.Z);
        if (!(length > 1e-9)) return Yawed(place, 0);
        var f = (X: direction.X / length, Y: direction.Y / length, Z: direction.Z / length);
        // right = up × forward, up' = forward × right.
        var right = (X: f.Z, Y: 0.0, Z: -f.X);
        var rightLength = Math.Sqrt(right.X * right.X + right.Z * right.Z);
        if (rightLength < 1e-6) return Yawed(place, 0);
        right = (right.X / rightLength, 0, right.Z / rightLength);
        var up = (X: f.Y * right.Z - f.Z * right.Y, Y: f.Z * right.X - f.X * right.Z, Z: f.X * right.Y - f.Y * right.X);
        return [right.X, up.X, f.X, Clamp(place.X), right.Y, up.Y, f.Y, Clamp(place.Y), right.Z, up.Z, f.Z, Clamp(place.Z), 0, 0, 0, 1];
    }

    private static double Clamp(double value) =>
        double.IsFinite(value) ? Math.Clamp(value, -PreviewMotion.PositionLimit, PreviewMotion.PositionLimit) : 0;

    // SplitMix64 over (seed, loop, instance, lane): the same places on every machine and every run.
    private static double Random01(int seed, long loop, int index, int lane)
    {
        var x = unchecked((ulong)seed * 0x9E3779B97F4A7C15UL ^ (ulong)loop * 0xBF58476D1CE4E5B9UL ^
                          (ulong)index * 0x94D049BB133111EBUL ^ (ulong)lane * 0xD6E8FEB86659FD93UL);
        x = unchecked(x + 0x9E3779B97F4A7C15UL);
        x = unchecked((x ^ (x >> 30)) * 0xBF58476D1CE4E5B9UL);
        x = unchecked((x ^ (x >> 27)) * 0x94D049BB133111EBUL);
        x ^= x >> 31;
        return (x >> 11) * (1.0 / (1UL << 53));
    }

    /// <summary>The place on the path after <paramref name="seconds"/> at the path speed. Loop goes round the closed
    /// path; PingPong goes to the last point and back.</summary>
    public static PreviewPoint PathPosition(PreviewMotion motion, double seconds)
    {
        var points = motion.PathPoints;
        if (points.Count == 0) return default;
        if (points.Count == 1) return points[0];
        var table = Sample(points, motion.PathEnd == PreviewPathEnd.Loop);
        var length = table[^1].Distance;
        if (length <= 0 || !double.IsFinite(seconds)) return points[0];
        var distance = Math.Max(0, seconds) * motion.PathSpeed;
        if (motion.PathEnd == PreviewPathEnd.Loop) distance %= length;
        else
        {
            distance %= 2 * length;
            if (distance > length) distance = 2 * length - distance;
        }
        var low = 0;
        var high = table.Length - 1;
        while (high - low > 1)
        {
            var middle = (low + high) / 2;
            if (table[middle].Distance <= distance) low = middle; else high = middle;
        }
        var a = table[low];
        var b = table[high];
        var span = b.Distance - a.Distance;
        var t = span > 0 ? (distance - a.Distance) / span : 0;
        return new(a.Point.X + (b.Point.X - a.Point.X) * t, a.Point.Y + (b.Point.Y - a.Point.Y) * t,
            a.Point.Z + (b.Point.Z - a.Point.Z) * t);
    }

    /// <summary>The path's length in metres (Loop includes the closing segment).</summary>
    public static double PathLength(PreviewMotion motion) =>
        motion.PathPoints.Count < 2 ? 0 : Sample(motion.PathPoints, motion.PathEnd == PreviewPathEnd.Loop)[^1].Distance;

    private readonly record struct Sampled(PreviewPoint Point, double Distance);

    private static Sampled[] Sample(IReadOnlyList<PreviewPoint> points, bool closed)
    {
        var count = points.Count;
        var segments = closed ? count : count - 1;
        var table = new Sampled[segments * SamplesPerSegment + 1];
        var previous = points[0];
        table[0] = new(previous, 0);
        var distance = 0.0;
        var index = 1;
        for (var segment = 0; segment < segments; segment++)
        {
            var p0 = At(points, segment - 1, closed);
            var p1 = At(points, segment, closed);
            var p2 = At(points, segment + 1, closed);
            var p3 = At(points, segment + 2, closed);
            for (var step = 1; step <= SamplesPerSegment; step++)
            {
                var point = CatmullRom(p0, p1, p2, p3, (double)step / SamplesPerSegment);
                distance += Distance(previous, point);
                table[index++] = new(point, distance);
                previous = point;
            }
        }
        return table;
    }

    private static PreviewPoint At(IReadOnlyList<PreviewPoint> points, int index, bool closed)
    {
        var count = points.Count;
        if (closed) return points[((index % count) + count) % count];
        return points[Math.Clamp(index, 0, count - 1)];
    }

    private static PreviewPoint CatmullRom(PreviewPoint p0, PreviewPoint p1, PreviewPoint p2, PreviewPoint p3, double t)
    {
        var t2 = t * t;
        var t3 = t2 * t;
        double Lane(double a, double b, double c, double d) =>
            0.5 * (2 * b + (c - a) * t + (2 * a - 5 * b + 4 * c - d) * t2 + (3 * b - a - 3 * c + d) * t3);
        return new(Lane(p0.X, p1.X, p2.X, p3.X), Lane(p0.Y, p1.Y, p2.Y, p3.Y), Lane(p0.Z, p1.Z, p2.Z, p3.Z));
    }

    private static double Distance(PreviewPoint a, PreviewPoint b)
    {
        var x = b.X - a.X;
        var y = b.Y - a.Y;
        var z = b.Z - a.Z;
        return Math.Sqrt(x * x + y * y + z * z);
    }
}
