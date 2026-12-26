using System.Globalization;
using System.Text.Json;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.Settings;

namespace LiberaFx.Models.Graph;

/// <summary>#413: where a GPU renderer has drawn since the preview began (docs/design/bounds.md §5), as an engine sends it: metres in
/// the space of the renderer's Bounds. Node: the GPU Particle; Renderer: the flow step of a sprite or model renderer, or the node id
/// of a Ribbon Renderer; Camera: measured from the camera, as its box was one at the camera; Near: the same around the camera's
/// place at each time.</summary>
public sealed record PreviewDrawnBox(Guid Node, string Renderer, bool Camera, DrawnBox Box, DrawnBox Near);

public sealed record DrawnBox(double[] Min, double[] Max)
{
    public DrawnBox With(DrawnBox other) => new([.. Min.Zip(other.Min, Math.Min)], [.. Max.Zip(other.Max, Math.Max)]);
    public bool Equals(DrawnBox? other) => other is not null && Min.SequenceEqual(other.Min) && Max.SequenceEqual(other.Max);
    public override int GetHashCode() => HashCode.Combine(Min[0], Min[1], Min[2], Max[0], Max[1], Max[2]);
}

/// <summary>A GPU renderer that drew in the preview. Path: the nodes from the asked graph to the one that holds its GPU Particle.</summary>
public sealed record MeasuredRenderer(IReadOnlyList<Guid> Path, GraphNodeSnapshot Particle, GraphNodeSnapshot Renderer, DrawnBox Box, DrawnBox Near)
{
    /// <summary>How far the drawing went past each side of the box (−X, −Y, −Z, +X, +Y, +Z); null: it stayed inside.</summary>
    public double[]? Outside { get; init; }
    /// <summary>The box is one at the camera.</summary>
    public bool Camera { get; init; }
}

/// <summary>#413: compares what the preview drew with the Bounds of its renderer, and gives the box that holds it.</summary>
public static class RendererBoxCheck
{
    /// <summary>The room that the fitted box leaves around everything seen.</summary>
    public const double Room = 0.1;
    // What the numbers of the engines may differ by.
    private const double Tolerance = 0.01;
    private const double SmallestExtent = 0.05;
    private static readonly string[] Sides = ["Bounds.Side.Left", "Bounds.Side.Down", "Bounds.Side.Back", "Bounds.Side.Right", "Bounds.Side.Up", "Bounds.Side.Front"];

    public static List<MeasuredRenderer> Measured(GraphSnapshot level, IReadOnlyList<PreviewDrawnBox> boxes)
    {
        var found = new List<MeasuredRenderer>();
        if (boxes.Count > 0) Visit(level, []);
        return found;

        void Visit(GraphSnapshot graph, Guid[] path)
        {
            foreach (var node in graph.Nodes)
            {
                if (node.ChildGraph is not { } child) continue;
                var drawn = boxes.Where(box => box.Node == node.Id).ToArray();
                if (drawn.Length == 0) Visit(child, [.. path, node.Id]);
                else found.AddRange(OfParticle(node, drawn).Select(renderer => renderer with { Path = path }));
            }
        }
    }

    /// <summary>The renderers of one GPU Particle.</summary>
    public static IEnumerable<MeasuredRenderer> OfParticle(GraphNodeSnapshot particle, IEnumerable<PreviewDrawnBox> boxes)
    {
        foreach (var drawn in boxes.Where(box => box.Node == particle.Id).GroupBy(box => box.Renderer))
        {
            var renderer = GpuRenderGraph.Renderer(particle.ChildGraph, drawn.Key) ??
                particle.ChildGraph?.Nodes.FirstOrDefault(node => RibbonRendererSchema.Is(node.Kind) && node.Id.ToString("D") == drawn.Key) ??
                (RunsOnSetting.OnGpu(particle) ? particle.ChildGraph?.Nodes.FirstOrDefault(node => CpuParticleSchema.IsRenderer(node.Kind) && node.Id.ToString("N") == drawn.Key) : null);
            if (renderer is null) continue;
            RendererBoundsPayload bounds;
            try { bounds = RendererBounds.Resolve(RunsOnSetting.OnGpu(particle) ? RendererBounds.OnGpu(renderer) : renderer, gpu: true); }
            catch (InvalidDataException) { continue; } // the compiler says what is wrong with it
            // Another mode was chosen since: the numbers belong to another space.
            var own = drawn.Where(box => box.Camera == (bounds.Mode == "camera")).ToArray();
            if (own.Length == 0) continue;
            var seen = own.Select(box => box.Box).Aggregate((a, b) => a.With(b));
            yield return new([], particle, renderer, seen, own.Select(box => box.Near).Aggregate((a, b) => a.With(b))) { Outside = Past(bounds, seen), Camera = bounds.Mode == "camera" };
        }
    }

    private static double[]? Past(RendererBoundsPayload bounds, DrawnBox seen)
    {
        var past = new double[6];
        for (var axis = 0; axis < 3; axis++)
        {
            var half = bounds.Extent![axis] + bounds.Padding;
            past[axis] = Math.Max(0, bounds.Center![axis] - half - seen.Min[axis]);
            past[axis + 3] = Math.Max(0, seen.Max[axis] - bounds.Center[axis] - half);
        }
        return past.Any(value => value > Tolerance) ? past : null;
    }

    /// <summary>What the card and Problems say; empty when everything stayed inside.</summary>
    public static string Describe(MeasuredRenderer measured)
    {
        if (measured.Outside is not { } outside) return string.Empty;
        var text = LocalizationService.Shared;
        var sides = Enumerable.Range(0, 6).Where(side => outside[side] > Tolerance).OrderByDescending(side => outside[side])
            .Select(side => text.Get(Sides[side], outside[side].ToString(outside[side] < 10 ? "0.##" : "0.#", CultureInfo.InvariantCulture)));
        var message = text.Get("Bounds.Outside", string.Join(text.Get("Bounds.SideSeparator"), sides));
        return FollowsCamera(measured) ? message + " " + text.Get("Bounds.FollowsCamera") : message;
    }

    // Drawn all around a camera that moved: no fixed box holds that for long.
    private static bool FollowsCamera(MeasuredRenderer measured)
    {
        if (measured.Camera) return false;
        double Size(DrawnBox box) => Enumerable.Range(0, 3).Max(axis => box.Max[axis] - box.Min[axis]);
        return Enumerable.Range(0, 3).All(axis => measured.Near.Min[axis] <= 0 && measured.Near.Max[axis] >= 0) && Size(measured.Near) * 1.5 < Size(measured.Box);
    }

    /// <summary>The renderer's parameters with the centre and half size that hold everything seen, plus <see cref="Room"/>.</summary>
    public static NodeParameterSnapshot[] Fitted(MeasuredRenderer measured)
    {
        var center = new double[3];
        var extent = new double[3];
        for (var axis = 0; axis < 3; axis++)
        {
            var (min, max) = (measured.Box.Min[axis], measured.Box.Max[axis]);
            center[axis] = Math.Round((min + max) / 2, 2);
            var half = Math.Max(max - center[axis], center[axis] - min);
            extent[axis] = Math.Max(SmallestExtent, Math.Ceiling(Math.Round(half * (1 + Room) * 100, 4)) / 100);
        }
        NodeParameterSnapshot Vector(string id, double[] value) => new(id, "vector3", JsonSerializer.SerializeToElement(value));
        // An automatic box (#562, a card that runs on the GPU) becomes a fixed one.
        NodeParameterSnapshot[] mode = !measured.Camera && LiberaFx.Converter.Cpu.RunsOnLowering.RendererKind(CpuParticleSchema.Name(measured.Renderer.Kind)) is not null
            ? [new(RendererBounds.ModeParameterId, "string", JsonSerializer.SerializeToElement(RendererBounds.Fixed))] : [];
        return [.. (measured.Renderer.Parameters ?? []).Where(p => p.Id is not (RendererBounds.CenterParameterId or RendererBounds.ExtentParameterId) && (mode.Length == 0 || p.Id != RendererBounds.ModeParameterId)), .. mode,
            Vector(RendererBounds.CenterParameterId, center), Vector(RendererBounds.ExtentParameterId, extent)];
    }
}
