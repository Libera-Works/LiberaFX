using System.Text.Json;
using LiberaFx.Models.Graph;
using LiberaFx.Converter.Cpu;
using LiberaFx.Converter.Gpu;

namespace LiberaFx.Services.Bake;

/// <summary>
/// #110: bakes a World Field into a Flow Map Field's texture. The effect runs headless from 0 s to Bake at time,
/// the field's push (force) is sampled on the Flow Map's world rectangle (its U and V axes, the third axis at Bake
/// plane height), and the result is written as an 8-bit RGBA PNG (RG = U, V signed-normalized by Scale, 0.5 = zero)
/// for the engine to import, plus an LFBK Flow Map with the exact values (docs/design/bake.md).
/// </summary>
public static class FlowMapBaker
{
    public const int MaxResolution = 1024;

    public sealed record Settings(string FieldName, double Time, double Height, int Resolution);
    public sealed record Result(byte[] Png, byte[] Baked, double Scale);

    public static Settings SettingsFrom(GraphNodeSnapshot node) => new(
        Text(node, "bakeField")?.Trim() ?? "",
        Number(node, "bakeTime") ?? 0,
        Number(node, "bakeHeight") ?? 0,
        (int)Math.Round(Number(node, "bakeResolution") ?? 256));

    public static Result Bake(GraphSnapshot graph, GraphNodeSnapshot flowMap, string nativeLibrary)
    {
        if (!FlowMapFieldSchema.Is(flowMap.Kind)) throw new InvalidDataException("Bake a Flow Map Field node.");
        var settings = SettingsFrom(flowMap);
        if (settings.FieldName.Length == 0) throw new InvalidDataException($"Flow Map Field '{flowMap.Name}': set Bake from World Field to the name of a World Field.");
        if (!double.IsFinite(settings.Time) || settings.Time < 0 || settings.Time > 120) throw new InvalidDataException("Bake at time must be 0 to 120 seconds.");
        if (!double.IsFinite(settings.Height) || Math.Abs(settings.Height) > 1e6) throw new InvalidDataException("Bake plane height is out of range.");
        if (settings.Resolution is < 2 or > MaxResolution) throw new InvalidDataException($"Bake resolution must be 2 to {MaxResolution}.");
        var table = WorldFieldTable.Extract(graph);
        var field = table.Find(settings.FieldName);
        if (field < 0) throw new InvalidDataException($"'{settings.FieldName}' is not a World Field of this effect.");
        var flow = FlowMapFieldSchema.Settings(flowMap);
        var (u, v) = (flow.AxisU, flow.AxisV);
        var w = 3 - u - v;
        var n = settings.Resolution;
        var positions = new double[n * n * 3];
        for (var row = 0; row < n; row++)
            for (var column = 0; column < n; column++)
            {
                // Texel centres. The shader reads uv = (p - minimum) / size with v = 0 at the image's first row,
                // so row 0 is V minimum.
                var at = (row * n + column) * 3;
                positions[at + u] = flow.MinimumU + (column + 0.5) / n * (flow.MaximumU - flow.MinimumU);
                positions[at + v] = flow.MinimumV + (row + 0.5) / n * (flow.MaximumV - flow.MinimumV);
                positions[at + w] = settings.Height;
            }
        var package = SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph));
        double[] samples;
        using (var native = new BakeHost(nativeLibrary))
        {
            var host = native.Create(package);
            try
            {
                native.RunTo(host, settings.Time);
                samples = native.Sample(host, (uint)field, positions);
            }
            finally { native.Release(host); }
        }
        var values = new float[n * n * 2];
        var peak = 0.0;
        for (var index = 0; index < n * n; index++)
        {
            values[index * 2] = (float)samples[index * BakeHost.SampleStride + u];
            values[index * 2 + 1] = (float)samples[index * BakeHost.SampleStride + v];
            peak = Math.Max(peak, Math.Max(Math.Abs(values[index * 2]), Math.Abs(values[index * 2 + 1])));
        }
        if (peak > FlowMapFieldSchema.MaximumScale)
            throw new InvalidDataException(FormattableString.Invariant($"Flow Map Field '{flowMap.Name}': '{settings.FieldName}' reaches {peak:0.#} m/s there, more than the {FlowMapFieldSchema.MaximumScale:0} m/s that Scale can be. Make the Field weaker, or bake a part of it where it is weaker."));
        var scale = peak > 1e-9 ? peak : 1;
        var rgba = new byte[n * n * 4];
        for (var index = 0; index < n * n; index++)
        {
            rgba[index * 4] = Encode(values[index * 2] / scale);
            rgba[index * 4 + 1] = Encode(values[index * 2 + 1] / scale);
            rgba[index * 4 + 2] = 128;
            rgba[index * 4 + 3] = 255;
        }
        var header = new BakeFile.Header(BakeFile.BakeKind.FlowMap, 2, [n, n, 1], 1, 0, false, [1, 1, 0, 0],
            [flow.MinimumU, flow.MinimumV, settings.Height],
            [flow.MaximumU - flow.MinimumU, flow.MaximumV - flow.MinimumV, 0], scale,
            BakeFile.SourceHash(SourceDescription(graph, flowMap)));
        return new Result(PngWriter.Rgba8(n, n, rgba), BakeFile.Write(header, values), scale);
    }

    /// <summary>The bake's source: the graph without the Flow Map's own output settings, plus its bake settings.</summary>
    public static string SourceDescription(GraphSnapshot graph, GraphNodeSnapshot flowMap) => JsonSerializer.Serialize(new
    {
        graph = Without(graph, flowMap.Id),
        settings = SettingsFrom(flowMap),
        flow = FlowMapFieldSchema.Settings(flowMap)
    });

    /// <summary>The Flow Map Field's parameters after a bake: the Scale the bake found. The Texture stays: the PNG
    /// becomes an engine texture only when the engine imports it, so the author points Texture at that asset.</summary>
    public static IReadOnlyList<NodeParameterSnapshot> BakedParameters(GraphNodeSnapshot node, double scale) =>
        (node.Parameters ?? []).Where(item => item.Id != "scale")
        .Append(new NodeParameterSnapshot("scale", "float", JsonSerializer.SerializeToElement(scale))).ToArray();

    private static byte Encode(double signed) => (byte)Math.Clamp(Math.Round((signed * 0.5 + 0.5) * 255), 0, 255);

    private static GraphSnapshot Without(GraphSnapshot graph, Guid flowMap) => graph with
    {
        Nodes = graph.Nodes.Select(node => node with
        {
            Parameters = node.Id == flowMap ? node.Parameters?.Where(item => item.Id is not ("assetPath" or "scale")).ToArray() : node.Parameters,
            ChildGraph = node.ChildGraph is { } child ? Without(child, flowMap) : null
        }).ToArray()
    };

    private static string? Text(GraphNodeSnapshot node, string id) =>
        node.Parameters?.FirstOrDefault(item => item.Id == id)?.Value is { ValueKind: JsonValueKind.String } value ? value.GetString() : null;
    private static double? Number(GraphNodeSnapshot node, string id) =>
        node.Parameters?.FirstOrDefault(item => item.Id == id)?.Value is { ValueKind: JsonValueKind.Number } value ? value.GetDouble() : null;
}
