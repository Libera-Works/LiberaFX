using System.Collections.Concurrent;
using System.Text.Json;
using LiberaFx.Models.Graph;
using LiberaFx.Converter.Cpu;
using LiberaFx.Services.Procedural;

namespace LiberaFx.Services.PointSets;

// What an Attribute card shows about its points (#106): counts and a few positions for the Output card's thumbnail.
// Sample holds up to MaxSample points (x, y, z each) spread over the set.
public sealed record PointSetStats(int Points, int Primitives, bool Lines, float[] Sample, bool FromEngine = false, ShapeAbility Ability = ShapeAbility.Surface)
{
    /// <summary>Why a card has no points yet: a sentence for the author.</summary>
    public string? Error { get; init; }
}

// The Attribute Graph's card flow asks for stats while it draws: a Procedural Model is evaluated (at time 0) and a
// Procedural Spline is evaluated by Core in the background, an Engine Mesh comes from the connected engine's preview, and the
// cards of BakedPointSources have their points themselves.
// Results are cached by node and parameters; Changed fires when one arrives (on a worker thread).
public static class PointSetCardStats
{
    public const int MaxSample = 256;
    private static readonly ConcurrentDictionary<string, PointSetStats?> Cache = new(StringComparer.Ordinal);
    private static readonly ConcurrentDictionary<string, byte> Pending = new(StringComparer.Ordinal);

    public static event Action? Changed;

    static PointSetCardStats() => EngineMeshPreviews.Changed += _ => Changed?.Invoke();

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
        var procedural = ProceduralResourceSchema.Name(source.Kind) == "ProceduralModel";
        var spline = source.Kind.Value == PointSetTable.ProceduralSplineKind;
        var baked = BakedPointSources.Find(source.Kind.Value);
        if (!procedural && !spline && baked is null) return null;
        // The points of a file are megabytes of text; the settings beside them name the file they came from.
        var key = source.Id.ToString("N") + JsonSerializer.Serialize(source.Parameters?.Where(parameter => parameter.Type != NodeParameter.BakedDataType)) + (procedural ? JsonSerializer.Serialize(source.ChildGraph) : "");
        if (Cache.TryGetValue(key, out var known)) return known;
        if (Pending.TryAdd(key, 0))
            _ = Task.Run(() =>
            {
                PointSetStats? stats = null;
                try { stats = baked is not null ? Baked(source, baked) : spline ? Curve(source, ProceduralSplineKnots.Read(source, source.Name)) : Model(source); }
                catch (Exception exception) when (exception is InvalidDataException or ArgumentException or InvalidOperationException or
                    DllNotFoundException or EntryPointNotFoundException or OperationCanceledException) { }
                if (Cache.Count > 512) Cache.Clear();
                Cache[key] = stats;
                Pending.TryRemove(key, out _);
                Changed?.Invoke();
            });
        return null;
    }

    private static PointSetStats Model(GraphNodeSnapshot source)
    {
        using var cancellation = new CancellationTokenSource(TimeSpan.FromSeconds(20));
        var frame = ProceduralMeshPreview.Render(source, 0, cancellation.Token);
        return new PointSetStats(frame.Vertices.Length / 18, frame.Indices.Length / 3, false, Thin(frame.Vertices, 18), Ability: ShapeAbilities.Of(frame.Positions, frame.Indices));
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
        var points = new List<float>();
        for (var segment = 0; segment < table.SegmentCount; segment++)
            for (var step = 0; step <= CurvePreviewTable.Steps; step += 4)
            {
                var sample = table.Sample(segment, step);
                points.AddRange([sample[0], sample[1], sample[2]]);
            }
        return new PointSetStats(table.KnotCount, table.SegmentCount, true, Thin([.. points], 3), Ability: ShapeAbility.Lines);
    }

    // Up to MaxSample positions taken evenly from vertices of `stride` floats (position first).
    private static float[] Thin(float[] vertices, int stride)
    {
        var count = vertices.Length / stride;
        var take = Math.Min(count, MaxSample);
        var sample = new float[take * 3];
        for (var i = 0; i < take; i++)
        {
            var point = take == count ? i : (int)((long)i * count / take);
            for (var lane = 0; lane < 3; lane++) sample[i * 3 + lane] = vertices[point * stride + lane];
        }
        return sample;
    }
}
