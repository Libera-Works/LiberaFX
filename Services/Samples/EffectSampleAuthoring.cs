using System.Text.Json;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Project;
using LiberaFx.Services.Sprite;
using LiberaFx.ViewModels.Graph;

namespace LiberaFx.Services.Samples;

/// <summary>
/// One-click samples from an engine asset, added as one undoable edit next to the existing graph:
/// color-box (an Engine Model whose colour material value follows a sine of Time), sprite (a still cell),
/// sprite-animation (the atlas playing) and hitmark (the atlas once over the duration, fading out).
/// Every sample is a Direct Draw.
/// </summary>
public static class EffectSampleAuthoring
{
    public static GraphSnapshot Create(GraphWorkspaceViewModel graph, EngineAsset asset, AssetMetadata metadata,
        string style, double duration = 0.5)
    {
        if (style is not ("color-box" or "sprite" or "sprite-animation" or "hitmark") ||
            !double.IsFinite(duration) || duration is < 0.05 or > 30)
            throw new ArgumentException("Choose color-box, sprite, sprite-animation or hitmark and a valid duration.");
        if (asset.AssetClass != (style == "color-box" ? "model" : "texture"))
            throw new ArgumentException("The sample requires the corresponding model or texture asset.");
        var x0 = graph.Nodes.Count == 0 ? 20 : graph.Nodes.Select(existing => GraphFlowLayout.Bounds(existing).Right + 120).Max();
        var nodes = new List<GraphNodeSnapshot>();
        var connections = new List<GraphConnectionSnapshot>();
        Guid Add(string kind, string key, double x, params (string Id, string Type, object Value)[] values)
        {
            var node = DirectDrawAuthoring.Node(kind, $"Sample {style}: {key}", x0 + x, 30,
                values.Select(value => DirectDrawAuthoring.Value(value.Id, value.Type, value.Value)).ToArray());
            nodes.Add(node);
            return node.Id;
        }

        DirectDrawAuthoring.Parts parts;
        if (style == "color-box")
        {
            var schema = RenderNodeSchema.Encode(asset);
            var material = RenderNodeSchema.Describe(schema).Where(parameter => parameter.Kind == "vector")
                .OrderByDescending(parameter => parameter.Name.Contains("color", StringComparison.OrdinalIgnoreCase) ||
                    parameter.Name.Contains("tint", StringComparison.OrdinalIgnoreCase)).FirstOrDefault()
                ?? throw new InvalidOperationException("This model has no exposed vector material parameter for the color sample.");
            var time = Add("Time", "time", 0);
            var speed = Add("Multiply", "speed", 280, ("b", "float", 3.0));
            var wave = Add("Sin", "wave", 560);
            var amplitude = Add("Multiply", "amplitude", 840, ("b", "float", 0.5));
            var bias = Add("Add", "bias", 1120, ("b", "float", 0.5));
            var color = Add("ComposeVector4", "color", 1400, ("g", "float", 0.2), ("b", "float", 0.85), ("a", "float", 1.0));
            parts = DirectDrawAuthoring.Model("Sample: time-driven material color", asset.Path, schema, x0 + 1680, 30);
            connections.AddRange([new(time, speed, "a"), new(speed, wave, "a"), new(wave, amplitude, "a", "value"),
                new(amplitude, bias, "a"), new(bias, color, "r"), new(color, parts.Source.Id, material.Id, "value")]);
        }
        else
        {
            EngineAssetPath.Validate(asset.Path);
            var cells = metadata.AtlasColumns * metadata.AtlasRows;
            var fps = style switch { "sprite" => 0, "hitmark" => cells / duration, _ => metadata.FramesPerSecond };
            var animation = DirectDrawAuthoring.Grid(asset.Width, asset.Height, metadata.AtlasColumns, metadata.AtlasRows, fps);
            if (style == "hitmark") animation = animation with { Loop = false };
            parts = DirectDrawAuthoring.Sprite($"Sample: {style}", asset.Path, style == "hitmark" ? SpriteMaterial.DefaultAdditive : SpriteMaterial.DefaultAlpha,
                animation, x0, 30);
            if (style == "hitmark")
                parts = parts with { Draw = DirectDrawAuthoring.WithFade(parts.Draw, duration, [2, 1.4, 0.6]) };
        }
        nodes.AddRange(parts.Nodes);
        connections.AddRange(parts.Connections);
        RenderNodeAuthoring.AddToGraph(graph, nodes, connections);
        return graph.CreateSnapshot();
    }
}
