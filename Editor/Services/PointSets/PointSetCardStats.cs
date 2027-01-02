using System.Collections.Concurrent;
using System.Text.Json;
using LiberaFx.Models.Graph;
using LiberaFx.Converter.Cpu;
using LiberaFx.Services.Procedural;

namespace LiberaFx.Services.PointSets;

// What an Attribute card shows about its points (#106): counts and a few positions for the Output card's thumbnail.
// Sample holds up to MaxSample points (x, y, z each) spread over the set, MaxFlatSample of a flat one.
public sealed record PointSetStats(int Points, int Primitives, bool Lines, float[] Sample, bool FromEngine = false, ShapeAbility Ability = ShapeAbility.Surface)
{
    /// <summary>Why a card has no points yet: a sentence for the author.</summary>
    public string? Error { get; init; }
    /// <summary>#363: a shape with a few points, such as a box, is not seen from its dots: its edges, as pairs of points of the sample.</summary>
    public IReadOnlyList<(int From, int To)> Edges { get; init; } = [];
    /// <summary>The sample is one line, from its first point to its last. Lines alone may be many that do not touch.</summary>
    public bool IsPath { get; init; }
    /// <summary>The points of a path that begin another line: a text has one line or more for each letter.</summary>
    public IReadOnlyList<int> Starts { get; init; } = [];
}

// The Attribute Graph's card flow asks for stats while it draws: a Procedural Model is evaluated (at time 0) and a
// Procedural Spline is evaluated by Core in the background, an Engine Mesh comes from the connected engine's preview, and the
// cards of BakedPointSources have their points themselves.
// Results are cached by node and parameters; Changed fires when one arrives (on a worker thread).
public static class PointSetCardStats
{
    public const int MaxSample = 256, MaxFlatSample = 1024, MaxWithEdges = 64;
    private static readonly ConcurrentDictionary<string, PointSetStats?> Cache = new(StringComparer.Ordinal);
    private static readonly ConcurrentDictionary<string, byte> Pending = new(StringComparer.Ordinal);

    public static event Action? Changed;

    static PointSetCardStats() => EngineMeshPreviews.Changed += _ => Changed?.Invoke();

    /// <summary>True when the answer is known: null then means that the points cannot be made here.</summary>
    public static bool TryGet(GraphNodeSnapshot source, out PointSetStats? stats)
    {
        var known = !PointSetTable.IsEngineMeshKind(source.Kind.Value) && (Key(source) is not { } key || Cache.ContainsKey(key));
        stats = Get(source);
        return known || stats is not null;
    }

    /// <summary>
    /// The same for a source with the cards between it and its output (<see cref="WeightedPoints.ChainOf"/>): the sample then
    /// holds the points that the Point Set Weight leaves, which is what the effect picks from.
    /// </summary>
    public static bool TryGet(GraphNodeSnapshot source, GraphSnapshot? chain, out PointSetStats? stats)
    {
        if (chain is null) return TryGet(source, out stats);
        var key = WeightedPoints.Key(chain);
        if (!Cache.TryGetValue(key, out stats)) { Make(key, () => WeightedPoints.Make(chain)); return false; }
        // Without an answer, for example because only the engine has the texture, the source is shown.
        return stats is not null || TryGet(source, out stats);
    }

    // The stats of a source node, or null while they are being computed, when the engine has not sent its mesh, or
    // for sources that only the game fills (Engine Spline, External Points, Particle and Topology Points).
    public static PointSetStats? Get(GraphNodeSnapshot source)
    {
        if (PointSetTable.IsEngineMeshKind(source.Kind.Value))
        {
            var identity = PointSetTable.EffectiveValue(source, "mesh") is { ValueKind: JsonValueKind.String } mesh ? mesh.GetString()?.Trim() ?? "" : "";
            return identity.Length > 0 && EngineMeshPreviews.TryGet(identity, out var preview)
                ? new PointSetStats(preview.PointCount, preview.TriangleCount, false, Thin(preview.Vertices, 18), FromEngine: true)
                : null;
        }
        if (Key(source) is not { } key) return null;
        if (Cache.TryGetValue(key, out var known)) return known;
        Make(key, () => BakedPointSources.Find(source.Kind.Value) is { } baked ? Baked(source, baked) : IsSpline(source) ? Curve(source, ProceduralSplineKnots.Read(source, source.Name)) : Model(source));
        return null;
    }

    private static void Make(string key, Func<PointSetStats?> make)
    {
        if (Pending.TryAdd(key, 0))
            _ = Task.Run(() =>
            {
                PointSetStats? stats = null;
                try { stats = make(); }
                catch (Exception exception) when (exception is InvalidDataException or ArgumentException or InvalidOperationException or
                    DllNotFoundException or EntryPointNotFoundException or OperationCanceledException) { }
                if (Cache.Count > 512) Cache.Clear();
                Cache[key] = stats;
                Pending.TryRemove(key, out _);
                Changed?.Invoke();
            });
    }

    private static bool IsSpline(GraphNodeSnapshot source) => source.Kind.Value == PointSetTable.ProceduralSplineKind;

    // Null for a source that has no points before the effect runs. The points of a file are megabytes of text; the settings beside
    // them name the file they came from.
    private static string? Key(GraphNodeSnapshot source)
    {
        var procedural = ProceduralResourceSchema.Name(source.Kind) == "ProceduralModel";
        return procedural || IsSpline(source) || BakedPointSources.Find(source.Kind.Value) is not null
            ? source.Id.ToString("N") + JsonSerializer.Serialize(source.Parameters?.Where(parameter => parameter.Type != NodeParameter.BakedDataType)) +
                (source.ChildGraph is null ? "" : JsonSerializer.Serialize(source.ChildGraph)) : null;
    }

    private static PointSetStats Model(GraphNodeSnapshot source)
    {
        using var cancellation = new CancellationTokenSource(TimeSpan.FromSeconds(20));
        var frame = ProceduralMeshPreview.Render(source, 0, cancellation.Token);
        return new PointSetStats(frame.Vertices.Length / 18, frame.Indices.Length / 3, false, Thin(frame.Vertices, 18), Ability: ShapeAbilities.Of(frame.Positions, frame.Indices))
        {
            Edges = frame.Vertices.Length / 18 <= MaxWithEdges ? EdgesOf(frame.Positions, frame.Indices) : []
        };
    }

    // The sides of the faces, without those inside a flat face. Faces have points of their own, so points count by their place.
    internal static IReadOnlyList<(int From, int To)> EdgesOf(float[] positions, int[] indices)
    {
        System.Numerics.Vector3 At(int point) => new(positions[point * 3], positions[point * 3 + 1], positions[point * 3 + 2]);
        var places = new Dictionary<System.Numerics.Vector3, int>();
        var place = Enumerable.Range(0, positions.Length / 3).Select(point => places.TryAdd(At(point), point) ? point : places[At(point)]).ToArray();
        var sides = new Dictionary<(int, int), List<System.Numerics.Vector3>>();
        for (var face = 0; face + 2 < indices.Length; face += 3)
        {
            int[] corners = [place[indices[face]], place[indices[face + 1]], place[indices[face + 2]]];
            var normal = System.Numerics.Vector3.Cross(At(corners[1]) - At(corners[0]), At(corners[2]) - At(corners[0]));
            if (normal.LengthSquared() == 0) continue;
            for (var corner = 0; corner < 3; corner++)
            {
                var (one, other) = (corners[corner], corners[(corner + 1) % 3]);
                var side = one < other ? (one, other) : (other, one);
                if (!sides.TryGetValue(side, out var normals)) sides[side] = normals = [];
                normals.Add(System.Numerics.Vector3.Normalize(normal));
            }
        }
        return [.. sides.Where(side => side.Value.Count == 1 || side.Value.Any(normal => System.Numerics.Vector3.Dot(normal, side.Value[0]) < .999f)).Select(side => side.Key)];
    }

    private static PointSetStats Baked(GraphNodeSnapshot source, IBakedPointSource card)
    {
        try
        {
            if (card.Curve(source, source.Name) is { } curve) return Curve(source, curve);
            var data = Bake.BakeFile.Read(card.Points(source, source.Name).Bytes);
            var lines = data.PointPrimitive == Bake.BakeFile.Primitive.Lines;
            return new PointSetStats(data.Values.Length / Bake.BakeFile.PointChannels, data.Indices.Length / (lines ? 2 : 3), lines,
                Thin(data.Values, Bake.BakeFile.PointChannels), Ability: card.Ability(source));
        }
        catch (InvalidDataException exception) { return new PointSetStats(0, 0, false, []) { Error = exception.Message }; }
    }

    private static PointSetStats Curve(GraphNodeSnapshot source, ProceduralCurve curve)
    {
        var table = CurvePreviewTable.Evaluate(source.Name, curve);
        // Every fourth step of a segment, fewer in a long curve; a text of thousands of segments is shown as dots.
        var stride = new[] { 4, 8, 16 }.FirstOrDefault(every => table.SegmentCount * (CurvePreviewTable.Steps / every + 1) <= MaxFlatSample, CurvePreviewTable.Steps);
        var count = table.SegmentCount * (CurvePreviewTable.Steps / stride + 1);
        var points = new List<float>();
        for (var segment = 0; segment < table.SegmentCount; segment++)
            for (var step = 0; step <= CurvePreviewTable.Steps; step += stride)
            {
                var sample = table.Sample(segment, step);
                points.AddRange([sample[0], sample[1], sample[2]]);
            }
        // A set of several curves (the letters of a text): each begins anew.
        var (starts, next) = (new List<int>(), 0);
        foreach (var (knots, closed) in curve.Strips ?? [])
        {
            if (next > 0 && knots > 0) starts.Add(next);
            next += Math.Max(closed ? knots : knots - 1, 0) * (CurvePreviewTable.Steps / stride + 1);
        }
        var path = count <= MaxFlatSample;
        return new PointSetStats(table.KnotCount, table.SegmentCount, true, path ? [.. points] : Thin([.. points], 3), Ability: ShapeAbility.Lines)
        {
            IsPath = path, Starts = path ? starts : []
        };
    }

    // Some positions of vertices of `stride` floats (position first).
    private static float[] Thin(float[] vertices, int stride) => Take(vertices, stride, Choose(vertices.Length / stride, Limit(vertices, stride)));

    internal static float[] Take(float[] vertices, int stride, IEnumerable<int> points) =>
        [.. points.SelectMany(point => new[] { vertices[point * stride], vertices[point * stride + 1], vertices[point * stride + 2] })];

    /// <summary>Dots of a flat shape do not hide each other, so it may have more of them.</summary>
    internal static int Limit(float[] vertices, int stride) => Enumerable.Range(0, 3).Any(axis => IsFlat(vertices, stride, axis)) ? MaxFlatSample : MaxSample;

    /// <summary>All points lie in one plane across this axis.</summary>
    internal static bool IsFlat(float[] vertices, int stride, int axis)
    {
        Span<float> low = [float.MaxValue, float.MaxValue, float.MaxValue], high = [float.MinValue, float.MinValue, float.MinValue];
        for (var at = 0; at + 2 < vertices.Length; at += stride)
            for (var lane = 0; lane < 3; lane++) (low[lane], high[lane]) = (Math.Min(low[lane], vertices[at + lane]), Math.Max(high[lane], vertices[at + lane]));
        return high[axis] - low[axis] <= 1e-4f * Math.Max(high[0] - low[0], Math.Max(high[1] - low[1], high[2] - low[2]));
    }

    /// <summary>
    /// At most <paramref name="limit"/> points, the same ones each time. Every n-th point would draw stripes, because the points of a
    /// model stand in rows. With weights a heavy point is taken more often, and one without weight never.
    /// </summary>
    internal static int[] Choose(int count, int limit, Func<int, float>? weight = null)
    {
        var points = Enumerable.Range(0, count).Where(point => weight is null || weight(point) > 0).ToArray();
        return points.Length <= limit ? points
            : [.. points.OrderBy(point => -Math.Log(Chance((uint)point)) / (weight?.Invoke(point) ?? 1)).ThenBy(point => point).Take(limit).Order()];
    }

    // A fixed number above 0 and at most 1 for each index, without a pattern.
    private static double Chance(uint index)
    {
        var mixed = (index + 1) * 0x9E3779B9u;
        mixed = (mixed ^ mixed >> 16) * 0x85EBCA6Bu;
        mixed = (mixed ^ mixed >> 13) * 0xC2B2AE35u;
        return ((mixed ^ mixed >> 16) + 1d) / 4294967296d;
    }
}
