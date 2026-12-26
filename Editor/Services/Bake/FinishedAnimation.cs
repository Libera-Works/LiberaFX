using System.Diagnostics;
using System.Numerics;
using LiberaFx.Services.Files;

namespace LiberaFx.Services.Bake;

/// <summary>The mesh that the textures belong to, at rest in effect axes. Texels: the second UV, which names the texel of each vertex.</summary>
public sealed record FinishedMesh(float[] Vertices, uint[] Indices, Vector2[] Texels)
{
    public Vector3 Position(int vertex) => new(Vertices[vertex * 12], Vertices[vertex * 12 + 1], Vertices[vertex * 12 + 2]);
    public Vector3 Normal(int vertex) => new(Vertices[vertex * 12 + 3], Vertices[vertex * 12 + 4], Vertices[vertex * 12 + 5]);
}

/// <summary>What the author says about the textures. Null: found, or taken from the picture.</summary>
/// <param name="Pieces">The second picture holds rotations; every vertex of a piece has the same texel.</param>
/// <param name="Range">For numbers that a tool has scaled to 0 to 1: the smallest and the largest value.</param>
public sealed record FinishedAnimationAnswers(bool Pieces, float FrameRate = VertexAnimationSampler.DefaultFrameRate, int? Frames = null, bool? Loop = null,
    (float Low, float High)? Range = null, FinishedAnimationLayout? Layout = null);

/// <param name="Sure">The layout is the only one that keeps the mesh whole. Else the author has to look at the picture.</param>
/// <param name="Scaled">Every number lies between 0 and 1 and no layout fits: the smallest and the largest value are needed.</param>
/// <param name="Frames">The number of frames that the picture's height gives.</param>
/// <param name="EitherWay">A frame has a single row and the author did not say where the rows begin: read from the other end, the same movement
/// runs backwards, and no mesh tears. Only a look at it can tell.</param>
public sealed record FinishedAnimationResult(VertexAnimationFrames Animation, FinishedAnimationLayout Layout, bool Sure, bool Scaled, int Frames, bool EitherWay);

/// <summary>
/// Turns the finished textures of another tool into frames (#351, docs/design/vat-model.md, section 4). The layout is found by trying: a
/// wrong one tears the mesh, and torn edges can be measured. What the measure cannot tell apart, such as the two sides of a flat
/// cloth, is reported as not sure.
/// </summary>
internal static class FinishedAnimation
{
    /// <summary>A mean change of an edge's length up to this is a movement; more is a torn mesh.</summary>
    private const float Whole = 0.15f;
    private const int MostEdges = 400, MostFrames = 12;
    private static readonly TimeSpan MostTime = TimeSpan.FromSeconds(5);

    /// <param name="second">Pieces: the rotations. Vertices: the normals, or null.</param>
    public static FinishedAnimationResult Read(FinishedMesh mesh, ExrFile places, ExrFile? second, FinishedAnimationAnswers answers, CancellationToken cancellation = default)
    {
        if (!float.IsFinite(answers.FrameRate) || answers.FrameRate is < 1 or > 240)
            throw new InvalidDataException("The frame rate of a Vertex Animation is 1 to 240 frames a second.");
        if (answers.Pieces && second is null) throw new InvalidDataException("Moving parts need a second .exr file with their rotations.");
        if (second is not null && (second.Width != places.Width || second.Height != places.Height))
            throw new InvalidDataException($"The two .exr files have different sizes: {places.Width} x {places.Height} and {second.Width} x {second.Height}.");
        if (answers.Range is { } range && !(range.High > range.Low && float.IsFinite(range.High - range.Low)))
            throw new InvalidDataException("The largest value has to be larger than the smallest one.");
        var source = new Source(mesh, places, second, answers);
        var layout = answers.Layout;
        var sure = true;
        if (layout is null) (layout, sure) = answers.Pieces ? FindPieces(source, cancellation) : FindVertices(source, cancellation);
        var scaled = !sure && answers.Range is null && answers.Layout is null && source.InsideOne();
        return new(answers.Pieces ? Pieces(source, layout, cancellation) : Vertices(source, layout, cancellation), layout, sure, scaled, source.HeightFrames,
            answers.Layout is null && source.RowsPerFrame == 1);
    }

    // ---- the pictures ----

    private sealed class Source
    {
        public readonly FinishedMesh Mesh;
        public readonly ExrFile Places;
        public readonly ExrFile? Second;
        public readonly FinishedAnimationAnswers Answers;
        /// <summary>Of each vertex: the column, and the row inside the picture.</summary>
        public readonly (int X, int Y)[] Texels;
        public readonly int Frames, HeightFrames, RowsPerFrame;
        public readonly float Size;
        public readonly bool SecondInsideOne;
        private readonly int _firstRow;

        public Source(FinishedMesh mesh, ExrFile places, ExrFile? second, FinishedAnimationAnswers answers)
        {
            (Mesh, Places, Second, Answers) = (mesh, places, second, answers);
            SecondInsideOne = second is not null && InsideOne(second) && !HasDirections(second);
            // Some tools write no UV: then the picture has one column for each vertex, in the order of the file.
            var vertices = mesh.Vertices.Length / 12;
            if (mesh.Texels.Length == 0 && places.Width == vertices)
                Mesh = mesh = mesh with { Texels = [.. Enumerable.Range(0, vertices).Select(vertex => new Vector2((vertex + 0.5f) / vertices, 0.5f / places.Height))] };
            if (mesh.Texels.Length == 0) throw new InvalidDataException("The model has no second UV, which names the texel of each vertex. Write it out together with the textures.");
            // A row of vertices whose UV lies on the very edge means the first row.
            var edge = mesh.Texels.All(texel => texel.Y == mesh.Texels[0].Y) && mesh.Texels[0].Y is 0 or 1;
            Texels = [.. mesh.Texels.Select(texel => (Texel(texel.X, places.Width), edge ? (int)texel.Y * (places.Height - 1) : Texel(texel.Y, places.Height)))];
            _firstRow = Texels.Min(texel => texel.Y);
            RowsPerFrame = Texels.Max(texel => texel.Y) - _firstRow + 1;
            HeightFrames = places.Height / RowsPerFrame;
            Frames = answers.Frames ?? HeightFrames;
            if (Frames < 2) throw new InvalidDataException("The textures have a single frame, or the second UV of the model does not belong to them.");
            if (Frames > HeightFrames) throw new InvalidDataException($"The textures have room for {HeightFrames} frames, not {Frames}.");
            var (low, high) = (mesh.Position(0), mesh.Position(0));
            for (var vertex = 1; vertex < Texels.Length; vertex++) (low, high) = (Vector3.Min(low, mesh.Position(vertex)), Vector3.Max(high, mesh.Position(vertex)));
            Size = Vector3.Distance(low, high);
            if (!(Size > 0) || !float.IsFinite(Size)) throw new InvalidDataException("The model has no size.");
        }

        private static int Texel(float at, int count)
        {
            var place = at * (double)count - 0.5;
            var texel = Math.Round(place);
            if (!(Math.Abs(place - texel) <= 0.3) || texel < 0 || texel >= count)
                throw new InvalidDataException("The second UV of the model does not point at the middle of a texel: the model and the textures do not belong together.");
            return (int)texel;
        }

        private int At(int vertex, int frame, bool fromBelow)
        {
            var (x, y) = Texels[vertex];
            // The first frame lies at the end of the picture where the UVs point, and the others go on from there.
            if (fromBelow) y = Places.Height - 1 - y;
            var first = fromBelow ? Places.Height - 1 - _firstRow - (RowsPerFrame - 1) : _firstRow;
            var down = first < Places.Height - RowsPerFrame - first || Places.Height == RowsPerFrame;
            return (Math.Clamp(y + (down ? frame : -frame) * RowsPerFrame, 0, Places.Height - 1) * Places.Width + x) * 4;
        }

        public Vector3 Place(int vertex, int frame, bool fromBelow)
        {
            var at = At(vertex, frame, fromBelow);
            var value = new Vector3(Places.Pixels[at], Places.Pixels[at + 1], Places.Pixels[at + 2]);
            return Answers.Range is { } range ? new Vector3(range.Low) + value * (range.High - range.Low) : value;
        }

        public Vector4 Other(int vertex, int frame, bool fromBelow) => new(Second!.Pixels.AsSpan(At(vertex, frame, fromBelow), 4));

        public bool InsideOne() => InsideOne(Places);
        private static bool InsideOne(ExrFile picture)
        {
            for (var at = 0; at < picture.Pixels.Length; at++)
                if (at % 4 != 3 && picture.Pixels[at] is not (>= 0 and <= 1)) return false;
            return true;
        }

        // A model that is flat along the axes has normals between 0 and 1 as they are; their length is 1, that of scaled ones is not.
        private static bool HasDirections(ExrFile picture)
        {
            int count = 0, whole = 0;
            for (var at = 0; at < picture.Pixels.Length; at += 4)
            {
                var length = new Vector3(picture.Pixels.AsSpan(at, 3)).Length();
                if (length == 0) continue; // a texel without a vertex
                ++count;
                if (Math.Abs(length - 1) < 0.02f) ++whole;
            }
            return whole > count * 0.9f;
        }

        public int[] SomeFrames() => Frames <= MostFrames ? [.. Enumerable.Range(0, Frames)]
            : [.. Enumerable.Range(0, MostFrames).Select(at => (int)((long)at * (Frames - 1) / (MostFrames - 1)))];
    }

    // ---- finding the layout ----

    // A trial with its two measures: how much the lengths of the edges change over the frames, and how far the edges are from their
    // resting ones in the frame that is nearest to them. Directions count only in the second.
    private sealed record Trial(FinishedAnimationLayout Layout, float Stretch, float FromRest)
    {
        public float Fault => Stretch + FromRest / 4;
    }

    private static (FinishedAnimationLayout, bool Sure) FindVertices(Source source, CancellationToken cancellation)
    {
        var edges = SomeEdges(source.Mesh);
        var watch = Stopwatch.StartNew();
        // Places before offsets: read as offsets in a tiny unit they would seem to fit, too. For the same reason the largest unit that keeps the
        // mesh whole wins: every movement looks harmless when it is made small enough. With one row a frame both ends of the picture fit
        // alike, and .glb counts from above; with more, the wrong end mixes up the vertices of a frame.
        Trial? nearest = null;
        foreach (var offsets in (bool[])[false, true])
            foreach (var unit in FinishedAnimationLayout.Units)
            {
                var trials = new List<Trial>();
                foreach (var fromBelow in source.RowsPerFrame == 1 ? (bool[])[false] : [false, true])
                    foreach (var axes in FinishedAnimationLayout.AllAxes)
                    {
                        cancellation.ThrowIfCancellationRequested();
                        if (watch.Elapsed > MostTime) return (nearest?.Layout ?? new(offsets, fromBelow, axes, unit), false);
                        trials.Add(Try(source, edges, new(offsets, fromBelow, axes, unit)));
                    }
                var best = trials.MinBy(trial => trial.Fault)!; // the first of equals: the axes of the usual tools
                if (nearest is null || best.Fault < nearest.Fault) nearest = best;
                if (best.Stretch > Whole || !offsets && best.FromRest > 2 * Whole) continue;
                // The last frame lies as the resting mesh and the first one does not: the rows run the other way, or it is built up from pieces.
                var turned = best.Layout with { FromBelow = !best.Layout.FromBelow };
                if (source.RowsPerFrame == 1 && FromRest(source, edges, turned, 0) < 0.02f && FromRest(source, edges, best.Layout, 0) > 0.1f) return (turned, false);
                return (best.Layout, !trials.Any(trial => trial.Fault <= best.Fault * 1.1f + 0.01f && Differs(source, trial.Layout, best.Layout)));
            }
        return (nearest!.Layout, false);
    }

    private static float FromRest(Source source, (int A, int B)[] edges, FinishedAnimationLayout layout, int frame)
    {
        var map = layout.Map();
        double off = 0;
        foreach (var (a, b) in edges)
        {
            var rest = source.Mesh.Position(b) - source.Mesh.Position(a);
            off += Math.Min((Moved(source, layout, map, b, frame) - Moved(source, layout, map, a, frame) - rest).Length() / rest.Length(), 4);
        }
        return double.IsFinite(off) ? (float)(off / edges.Length) : 4;
    }

    private static Trial Try(Source source, (int A, int B)[] edges, FinishedAnimationLayout layout)
    {
        var map = layout.Map();
        double stretch = 0, nearest = double.MaxValue;
        var frames = source.SomeFrames();
        foreach (var frame in frames)
        {
            double off = 0;
            foreach (var (a, b) in edges)
            {
                var rest = source.Mesh.Position(b) - source.Mesh.Position(a);
                var now = map.Turn(source.Place(b, frame, layout.FromBelow) - source.Place(a, frame, layout.FromBelow)) * layout.Unit;
                if (layout.Offsets) now += rest;
                var length = rest.Length();
                stretch += Math.Min(Math.Abs(now.Length() / length - 1), 4);
                off += Math.Min((now - rest).Length() / length, 4);
            }
            nearest = Math.Min(nearest, off / edges.Length);
        }
        var torn = (float)(stretch / edges.Length / frames.Length);
        // A number that is none in the file.
        return new(layout, float.IsFinite(torn) ? torn : 4, double.IsFinite(nearest) ? (float)Math.Min(nearest, 4) + Tilt(source, layout, map) : 4);
    }

    // The normals of the file against the sides of the triangles: only they tell the two sides of a flat cloth apart.
    private static float Tilt(Source source, FinishedAnimationLayout layout, AxisMap map)
    {
        if (source.Second is null) return 0;
        var indices = source.Mesh.Indices;
        var step = Math.Max(1, indices.Length / 3 / 100) * 3;
        double off = 0;
        var count = 0;
        var frame = source.Frames / 3;
        for (var at = 0; at + 2 < indices.Length; at += step)
        {
            Vector3 Corner(int corner) => Moved(source, layout, map, (int)indices[at + corner], frame);
            var side = Vector3.Cross(Corner(1) - Corner(0), Corner(2) - Corner(0));
            var normal = NormalOf(source, layout, map, (int)indices[at], frame);
            if (!(side.Length() > 0) || normal == Vector3.Zero) continue;
            off += 1 - Vector3.Dot(Vector3.Normalize(side), normal);
            ++count;
        }
        return count == 0 || !double.IsFinite(off) ? 0 : (float)(off / count);
    }

    // Whether two layouts put a vertex at clearly different places.
    private static bool Differs(Source source, FinishedAnimationLayout a, FinishedAnimationLayout b)
    {
        AxisMap first = a.Map(), second = b.Map();
        var step = Math.Max(1, source.Texels.Length / 200);
        foreach (var frame in source.SomeFrames())
            for (var vertex = 0; vertex < source.Texels.Length; vertex += step)
                if (Vector3.Distance(Moved(source, a, first, vertex, frame), Moved(source, b, second, vertex, frame)) > source.Size * 0.01f) return true;
        return false;
    }

    private static (int A, int B)[] SomeEdges(FinishedMesh mesh)
    {
        var step = Math.Max(1, mesh.Indices.Length / 3 / MostEdges) * 3;
        var edges = new List<(int, int)>();
        for (var at = 0; at + 2 < mesh.Indices.Length; at += step)
        {
            var edge = ((int)mesh.Indices[at + at / 3 % 3], (int)mesh.Indices[at + (at / 3 + 1) % 3]);
            if (Vector3.Distance(mesh.Position(edge.Item1), mesh.Position(edge.Item2)) > 0) edges.Add(edge);
        }
        return edges.Count > 0 ? [.. edges] : throw new InvalidDataException("The model has no triangles.");
    }

    private static Vector3 Moved(Source source, FinishedAnimationLayout layout, AxisMap map, int vertex, int frame)
    {
        var value = map.Turn(source.Place(vertex, frame, layout.FromBelow)) * layout.Unit;
        return layout.Offsets ? value + source.Mesh.Position(vertex) : value;
    }

    // Normals are stored as they are, or from 0 to 1.
    private static Vector3 NormalOf(Source source, FinishedAnimationLayout layout, AxisMap map, int vertex, int frame)
    {
        var stored = source.Other(vertex, frame, layout.FromBelow);
        var normal = new Vector3(stored.X, stored.Y, stored.Z);
        if (source.SecondInsideOne) normal = normal * 2 - Vector3.One;
        var length = normal.Length();
        return length > 1e-3f && float.IsFinite(length) ? map.Turn(normal / length) : Vector3.Zero;
    }

    // ---- every vertex moves ----

    private static VertexAnimationFrames Vertices(Source source, FinishedAnimationLayout layout, CancellationToken cancellation)
    {
        var count = source.Texels.Length;
        VertexAnimationSampler.CheckVertices(count);
        VertexAnimationSampler.CheckRows(count, source.Frames);
        var map = layout.Map();
        var shapes = new Vector3[source.Frames][];
        for (var frame = 0; frame < source.Frames; frame++)
        {
            cancellation.ThrowIfCancellationRequested();
            shapes[frame] = new Vector3[count];
            for (var vertex = 0; vertex < count; vertex++) shapes[frame][vertex] = Moved(source, layout, map, vertex, frame);
        }
        var (frames, loop) = Loop(source, source.Frames, Enumerable.Range(0, count).Max(vertex => Vector3.Distance(shapes[0][vertex], shapes[^1][vertex])));
        var positions = new float[count * frames * 3];
        var normals = new float[positions.Length];
        var corners = source.Second is null ? Corners(source.Mesh) : [];
        for (var frame = 0; frame < frames; frame++)
        {
            cancellation.ThrowIfCancellationRequested();
            var worked = source.Second is null ? FromTriangles(source.Mesh, shapes[frame], corners) : null;
            for (var vertex = 0; vertex < count; vertex++)
            {
                var at = (frame * count + vertex) * 3;
                shapes[frame][vertex].CopyTo(positions, at);
                var normal = worked?[vertex] ?? NormalOf(source, layout, map, vertex, frame);
                (normal == Vector3.Zero ? source.Mesh.Normal(vertex) : normal).CopyTo(normals, at);
            }
        }
        Finite(positions);
        return new(false, frames, source.Answers.FrameRate, loop, source.Mesh.Vertices, source.Mesh.Indices) { Positions = positions, Normals = normals };
    }

    // The vertices that are one corner of the surface: the same place and normal at rest. A UV seam then stays smooth, a hard edge hard.
    private static int[] Corners(FinishedMesh mesh)
    {
        var known = new Dictionary<(Vector3, Vector3), int>();
        var corners = new int[mesh.Texels.Length];
        for (var vertex = 0; vertex < corners.Length; vertex++)
        {
            var normal = mesh.Normal(vertex) * 100;
            var key = (mesh.Position(vertex), new Vector3(MathF.Round(normal.X), MathF.Round(normal.Y), MathF.Round(normal.Z)));
            if (!known.TryGetValue(key, out corners[vertex])) known.Add(key, corners[vertex] = known.Count);
        }
        return corners;
    }

    private static Vector3[] FromTriangles(FinishedMesh mesh, Vector3[] shape, int[] corners)
    {
        var sums = new Vector3[corners.Length];
        for (var at = 0; at + 2 < mesh.Indices.Length; at += 3)
        {
            int a = (int)mesh.Indices[at], b = (int)mesh.Indices[at + 1], c = (int)mesh.Indices[at + 2];
            var side = Vector3.Cross(shape[b] - shape[a], shape[c] - shape[a]); // a large triangle counts more
            foreach (var vertex in (ReadOnlySpan<int>)[a, b, c]) sums[corners[vertex]] += side;
        }
        return [.. corners.Select(corner => sums[corner].Length() is > 0 and var length && float.IsFinite(length) ? sums[corner] / length : Vector3.Zero)];
    }

    // ---- moving parts ----

    // The vertices of each piece: they have the same texel.
    private static (uint[] PieceOf, int[] First, Vector3[] Middle) Parts(Source source)
    {
        var known = new Dictionary<(int, int), int>();
        var pieceOf = new uint[source.Texels.Length];
        var first = new List<int>();
        List<Vector3> low = [], high = [];
        for (var vertex = 0; vertex < pieceOf.Length; vertex++)
        {
            var position = source.Mesh.Position(vertex);
            if (!known.TryGetValue(source.Texels[vertex], out var piece))
            {
                known.Add(source.Texels[vertex], piece = first.Count);
                first.Add(vertex);
                low.Add(position);
                high.Add(position);
            }
            pieceOf[vertex] = (uint)piece;
            (low[piece], high[piece]) = (Vector3.Min(low[piece], position), Vector3.Max(high[piece], position));
        }
        if (first.Count > VertexAnimationSampler.MaximumPieces)
            throw new InvalidDataException($"The model has {first.Count} moving parts; a Vertex Animation has at most {VertexAnimationSampler.MaximumPieces}.");
        return (pieceOf, [.. first], [.. low.Zip(high, (a, b) => (a + b) / 2)]);
    }

    // The frame in which the parts are turned least, and whether w comes first there: at rest a rotation is 1 in w and 0 in the others.
    private static (int Frame, bool WFirst, float Off) RestFrame(Source source, int[] first, bool fromBelow)
    {
        var best = (Frame: 0, WFirst: false, Off: float.MaxValue);
        for (var frame = 0; frame < source.Frames; frame++)
        {
            float last = 0, front = 0;
            foreach (var vertex in first)
            {
                var stored = source.Other(vertex, frame, fromBelow);
                last += 1 - Math.Min(Math.Abs(stored.W), 1);
                front += 1 - Math.Min(Math.Abs(stored.X), 1);
            }
            if (last / first.Length < best.Off) best = (frame, false, last / first.Length);
            if (front / first.Length < best.Off) best = (frame, true, front / first.Length);
        }
        return best;
    }

    private static (FinishedAnimationLayout, bool Sure) FindPieces(Source source, CancellationToken cancellation)
    {
        var (_, first, middle) = Parts(source);
        var watch = Stopwatch.StartNew();
        (FinishedAnimationLayout Layout, float Off)? best = null;
        var others = new List<(FinishedAnimationLayout Layout, float Off)>();
        // At rest the pivots lie as the middles of the parts do. Offsets are all 0 there, so nothing tells their axes.
        foreach (var fromBelow in (bool[])[false, true])
        {
            if (best is { Off: <= Whole }) break;
            var rest = RestFrame(source, first, fromBelow);
            foreach (var unit in FinishedAnimationLayout.Units)
                foreach (var axes in FinishedAnimationLayout.AllAxes)
                {
                    cancellation.ThrowIfCancellationRequested();
                    if (watch.Elapsed > MostTime) return (best?.Layout ?? new(false, fromBelow, axes, unit, rest.WFirst), false);
                    var layout = new FinishedAnimationLayout(false, fromBelow, axes, unit, rest.WFirst);
                    var map = layout.Map();
                    double off = 0;
                    var step = Math.Max(1, first.Length / 300);
                    var count = 0;
                    for (var piece = 0; piece < first.Length; piece += step, count++)
                        off += Math.Min(Vector3.Distance(Moved(source, layout, map, first[piece], rest.Frame), middle[piece]) / source.Size, 4);
                    (FinishedAnimationLayout Layout, float Off) trial = (layout, double.IsFinite(off) ? (float)(off / count) + Math.Min(rest.Off, 1) : 4);
                    others.Add(trial);
                    if (best is null || trial.Off < best.Value.Off) best = trial;
                }
        }
        if (best!.Value.Off > Whole)
        {
            var below = RestFrame(source, first, true);
            var above = RestFrame(source, first, false);
            var fromBelow = below.Off < above.Off;
            return (new(true, fromBelow, FinishedAnimationLayout.AllAxes[0], 1, (fromBelow ? below : above).WFirst), false);
        }
        var found = best.Value;
        return (found.Layout, first.Length > 3 && !others.Any(other => other.Off <= found.Off * 1.5f + 0.01f && other.Layout != found.Layout && Differs(source, other.Layout, found.Layout)));
    }

    private static VertexAnimationFrames Pieces(Source source, FinishedAnimationLayout layout, CancellationToken cancellation)
    {
        var (pieceOf, first, middle) = Parts(source);
        VertexAnimationSampler.CheckVertices(pieceOf.Length);
        VertexAnimationSampler.CheckRows(first.Length * 2L, source.Frames + 1);
        var map = layout.Map();
        var rest = RestFrame(source, first, layout.FromBelow).Frame;
        // The pivot is what the file moves: the place in the resting frame. Offsets do not say it, so it is the middle of the part.
        var pivots = new float[first.Length * 3];
        var poses = new float[first.Length * source.Frames * 8];
        for (var piece = 0; piece < first.Length; piece++)
        {
            var pivot = layout.Offsets ? middle[piece] : map.Turn(source.Place(first[piece], rest, layout.FromBelow)) * layout.Unit;
            pivot.CopyTo(pivots, piece * 3);
            var before = Quaternion.Identity;
            for (var frame = 0; frame < source.Frames; frame++)
            {
                if (frame % 64 == 0) cancellation.ThrowIfCancellationRequested();
                var place = map.Turn(source.Place(first[piece], frame, layout.FromBelow)) * layout.Unit + (layout.Offsets ? pivot : Vector3.Zero);
                var turn = Rotation(source, layout, map, first[piece], frame);
                if (Quaternion.Dot(before, turn) < 0) turn = -turn;
                before = turn;
                var at = (frame * first.Length + piece) * 8;
                place.CopyTo(poses, at);
                poses[at + 3] = 1;
                (poses[at + 4], poses[at + 5], poses[at + 6], poses[at + 7]) = (turn.X, turn.Y, turn.Z, turn.W);
            }
        }
        Finite(poses);
        var last = (source.Frames - 1) * first.Length * 8;
        var apart = Enumerable.Range(0, first.Length).Max(piece =>
        {
            Vector4 Turn(int at) => new(poses[at + 4], poses[at + 5], poses[at + 6], poses[at + 7]);
            var (a, b) = (piece * 8, last + piece * 8);
            var turned = 1 - Math.Abs(Vector4.Dot(Turn(a), Turn(b)));
            return Vector3.Distance(new(poses.AsSpan(a, 3)), new(poses.AsSpan(b, 3))) + turned * source.Size;
        });
        var (frames, loop) = Loop(source, source.Frames, apart);
        return new(true, frames, source.Answers.FrameRate, loop, source.Mesh.Vertices, source.Mesh.Indices)
        { PieceOf = pieceOf, Pivots = pivots, Poses = frames == source.Frames ? poses : poses[..(frames * first.Length * 8)] };
    }

    private static Quaternion Rotation(Source source, FinishedAnimationLayout layout, AxisMap map, int vertex, int frame)
    {
        var stored = source.Other(vertex, frame, layout.FromBelow);
        var turn = layout.WFirst ? new Quaternion(stored.Y, stored.Z, stored.W, stored.X) : new Quaternion(stored.X, stored.Y, stored.Z, stored.W);
        // Three numbers are enough for a rotation; some tools leave the fourth out.
        if (!layout.WFirst && !source.Second!.HasAlpha) turn.W = MathF.Sqrt(Math.Max(0, 1 - new Vector3(turn.X, turn.Y, turn.Z).LengthSquared()));
        var length = turn.Length();
        if (!(length > 1e-3f) || !float.IsFinite(length)) return Quaternion.Identity;
        turn = map.Turn(Quaternion.Normalize(turn));
        return layout.Backwards ? Quaternion.Conjugate(turn) : turn;
    }

    // ---- both ----

    // A loop that ends as it began has that frame only once.
    private static (int Frames, bool Loop) Loop(Source source, int frames, float apart)
    {
        var closes = frames > 2 && apart <= source.Size * 1e-3f;
        var loop = source.Answers.Loop ?? closes;
        return (loop && closes ? frames - 1 : frames, loop);
    }

    private static void Finite(float[] values)
    {
        foreach (var value in values)
            if (!float.IsFinite(value)) throw new InvalidDataException("The textures have numbers that are no places.");
    }
}
