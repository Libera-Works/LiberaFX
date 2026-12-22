using System.Collections.Concurrent;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Procedural;

namespace LiberaFx.Services.PointSets;

/// <summary>What a Procedural Model can do, from its faces at time 0 as Core makes them (<see cref="EmitShapes.Measure"/>).</summary>
internal static class ShapeMeasure
{
    private static readonly ConcurrentDictionary<string, ShapeFaces> Known = new(StringComparer.Ordinal);

    /// <summary>Null when this machine cannot run Core, or when the model cannot be built; the compiler reports the latter.</summary>
    public static ShapeFaces? Of(GraphNodeSnapshot model)
    {
        try
        {
            var key = ProceduralMeshPreview.Key(model);
            if (Known.TryGetValue(key, out var known)) return known;
            using var limit = new CancellationTokenSource(TimeSpan.FromSeconds(20));
            var frame = ProceduralMeshPreview.Render(model, 0, limit.Token);
            if (Known.Count > 512) Known.Clear();
            return Known[key] = ShapeAbilities.Faces(frame.Positions, frame.Indices, frame.Pivot);
        }
        catch (Exception exception) when (exception is InvalidDataException or ArgumentException or InvalidOperationException or
            DllNotFoundException or EntryPointNotFoundException or FileNotFoundException or OperationCanceledException) { return null; }
    }
}
