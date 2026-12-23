using LiberaFx.Models.Graph;

namespace LiberaFx.Services.Preview;

/// <summary>
/// #179 the owner matrices the preview sends to the engines for a motion at a timeline time. Circle, Sphere, Random scatter and
/// Graph are Motion graphs (#187), which Core evaluates (<see cref="PreviewMotionPlayer"/>); Path follows its points, and Drag the
/// motion pad. Everything but Drag depends on the time alone, so scrubbing shows the same place.
/// </summary>
public static class PreviewMotionEvaluator
{
    private const int SamplesPerSegment = 32;
    // One object behind one reference: the senders and the UI ask from different threads, and settings must never meet another graph.
    private sealed record ReadyMadeGraph(PreviewMotion Motion, GraphSnapshot Graph);
    private static ReadyMadeGraph? _readyMade;

    /// <summary>The place of the owner (effect space, metres); the origin for a motion with several copies.</summary>
    public static double[] Offset(PreviewMotion? motion, double seconds, PreviewPoint? dragPosition, GraphSnapshot? graph = null)
    {
        if (motion is null || motion.Kind is PreviewMotionKind.Scatter) return [0, 0, 0];
        var first = Instances(motion, seconds, 0, dragPosition, graph)[0];
        return [first[3], first[7], first[11]];
    }

    /// <summary>
    /// The owner matrices of every preview instance (row-major, column vectors, effect space in metres: the basis
    /// vectors in columns 0-2, the place in column 3). <paramref name="loopCount"/> is how often the timeline has started
    /// again: a Random node gives other places in each loop. <paramref name="graph"/> is the document's Motion graph, for
    /// Graph; without it that choice plays the graph a new one starts with.
    /// </summary>
    public static double[][] Instances(PreviewMotion? motion, double seconds, long loopCount, PreviewPoint? dragPosition,
        GraphSnapshot? graph = null)
    {
        motion ??= new PreviewMotion();
        if (((motion.Kind == PreviewMotionKind.Graph ? graph : null) ?? ReadyMade(motion)) is { } motionGraph)
            return PreviewMotionPlayer.Run(motionGraph, motion.Copies, seconds, loopCount);
        if (motion.Kind == PreviewMotionKind.Drag) return [Yawed(dragPosition ?? default, 0)];
        if (motion.Kind != PreviewMotionKind.Path) return [Yawed(default, 0)];
        // A path can overshoot its points a little; Yawed and Facing keep the place inside the limit of the engines.
        var point = PathPosition(motion, seconds);
        if (motion.PathOrient && motion.PathPoints.Count >= 2 && motion.PathSpeed > 0)
        {
            // The tangent from a short step either side (a ping-pong path faces the way it travels).
            var step = 0.01 / motion.PathSpeed;
            var behind = PathPosition(motion, Math.Max(0, seconds - step));
            var ahead = PathPosition(motion, seconds + step);
            return [Facing(point, new(ahead.X - behind.X, ahead.Y - behind.Y, ahead.Z - behind.Z))];
        }
        return [Yawed(point, 0)];
    }

    // The same settings give the same graph object, so it is compiled once.
    private static GraphSnapshot? ReadyMade(PreviewMotion motion)
    {
        if (_readyMade is { } last && last.Motion == motion) return last.Graph;
        if (PreviewMotionGraph.ReadyMade(motion) is not { } graph) return null;
        _readyMade = new(motion, graph);
        return graph;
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
