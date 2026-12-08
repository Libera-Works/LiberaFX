using System.Text.Json;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Sprite;

namespace LiberaFx.Services.Samples;

/// <summary>
/// Builds drawn items the way the editor shows them: a Direct Draw with one renderer card, fed by the resource
/// node on its pin (an Engine Model on the Model pin, or a sprite material on the Material pin).
/// </summary>
public static class DirectDrawAuthoring
{
    /// <summary>The resource node, the Direct Draw and the wires between them; wire a Draw Matrix to "drawMatrix".</summary>
    public sealed record Parts(GraphNodeSnapshot Source, GraphNodeSnapshot Draw, IReadOnlyList<GraphConnectionSnapshot> Connections)
    {
        public GraphNodeSnapshot[] Nodes => [Source, Draw];
    }

    public static GraphNodeSnapshot Node(string typeName, string name, double x, double y,
        IReadOnlyList<NodeParameterSnapshot>? parameters = null, GraphSnapshot? child = null)
    {
        var definition = GraphNodeDefinition.All.Single(item => item.TypeName == typeName);
        return new(Guid.NewGuid(), definition.Kind, name, x, y, definition.PortType, definition.PortCategory,
            ChildGraph: child, Parameters: parameters is { Count: > 0 } ? parameters : null);
    }

    public static NodeParameterSnapshot Value(string id, string type, object value) =>
        new(id, type, JsonSerializer.SerializeToElement(value));

    /// <summary>An Engine Model (asset, material slots, material values) drawn by a Direct Draw's Model renderer.</summary>
    public static Parts Model(string name, string assetPath, string materialSchema, double x, double y,
        params NodeParameterSnapshot[] materialValues)
    {
        var model = Node("EngineModel", name, x, y,
            [Value("assetPath", "string", assetPath), Value("materialSchema", "string", materialSchema), .. materialValues]);
        var draw = Node(DirectDrawSchema.KindName, name + " draw", x + 320, y,
            child: DirectDrawSchema.CreateModelChild(out var modelPin, out _));
        return new(model, draw, [new(model.Id, draw.Id, modelPin, "value")]);
    }

    /// <summary>A sprite: Libera's built-in sprite material with the texture, drawn by a Direct Draw's Sprite renderer.</summary>
    public static Parts Sprite(string name, string texturePath, string blend, SpriteAnimationData? animation, double x, double y,
        SpriteCompositionData? composition = null)
    {
        var child = DirectDrawSchema.CreateChild();
        child = child with
        {
            Nodes = child.Nodes.Select(node => CpuParticleSchema.Name(node.Kind) != "CpuParticleSpriteDraw" ? node
                : ParticleSpriteAuthoring.WithSpriteData(node with
                {
                    Parameters = (node.Parameters ?? []).Where(p => p.Id != "blendMode")
                        .Append(Value("blendMode", "string", blend)).ToArray()
                }, animation, composition)).ToArray()
        };
        var draw = Node(DirectDrawSchema.KindName, name, x + 320, y, child: child);
        var material = ParticleSpriteAuthoring.CreateBuiltinMaterial(texturePath, blend, x, y);
        return new(material, draw, [new(material.Id, draw.Id, DirectDrawSchema.SpriteMaterialPin(child)!, "value")]);
    }

    /// <summary>A sprite-sheet grid played left to right, top to bottom; fps 0 shows cell <paramref name="still"/>.</summary>
    public static SpriteAnimationData Grid(int width, int height, int columns, int rows, double fps, int still = 0)
    {
        width = Math.Max(width, columns);
        height = Math.Max(height, rows);
        var cellWidth = width / columns;
        var cellHeight = height / rows;
        var cells = Enumerable.Range(0, columns * rows).Select(index => new SpriteAnimationCell(Guid.NewGuid(), $"Cell {index}",
            index % columns * cellWidth, index / columns * cellHeight, cellWidth, cellHeight)).ToList();
        var frames = (fps > 0 ? cells : cells.Skip(Math.Clamp(still, 0, cells.Count - 1)).Take(1)).Select(cell => new SpriteAnimationFrame(Guid.NewGuid(), cell.Id, 1)).ToList();
        return new SpriteAnimationData
        {
            TextureWidth = width, TextureHeight = height, Cells = cells, Frames = frames,
            Fps = fps > 0 ? fps : 12, StartFrame = 0, EndFrame = frames.Count - 1, Loop = true
        };
    }

    /// <summary>Every renderer card of a Direct Draw fades out over <paramref name="duration"/> seconds in colour (r, g, b, 1 - age / duration).</summary>
    public static GraphNodeSnapshot WithFade(GraphNodeSnapshot direct, double duration, double[] rgb) => direct with
    {
        ChildGraph = direct.ChildGraph! with
        {
            Nodes = direct.ChildGraph.Nodes.Select(node => CpuParticleSchema.IsRenderer(node.Kind) && node.ChildGraph is { } render
                ? node with { ChildGraph = Fade(render, duration, rgb) } : node).ToArray()
        }
    };

    // Render Particle age → Divide → Clamp → 1 - x → Compose (r, g, b, fade) → To Color → Render Output color.
    private static GraphSnapshot Fade(GraphSnapshot render, double duration, double[] rgb)
    {
        var nodes = render.Nodes.ToList();
        var particle = nodes.Single(node => node.Kind.Value == RenderGraphSchema.ParticleKind);
        var output = nodes.Single(node => node.Kind.Value == RenderGraphSchema.OutputKind);
        Guid Add(string kind, double x, params (string Id, string Type, object Value)[] values)
        {
            var definition = GraphNodeDefinition.All.Single(item => item.Kind.Value == kind);
            var id = Guid.NewGuid();
            nodes.Add(new(id, definition.Kind, definition.Name, x, 420, definition.PortType, definition.PortCategory,
                Parameters: values.Select(value => new NodeParameterSnapshot(value.Id, value.Type,
                    JsonSerializer.SerializeToElement(value.Value))).ToArray()));
            return id;
        }
        var progress = Add("Divide", 240, ("b", "float", duration));
        var clamp = Add("Clamp", 360);
        var fade = Add("Subtract", 480, ("a", "float", 1d));
        var color = Add("ComposeVector4", 600, ("r", "float", rgb[0]), ("g", "float", rgb[1]), ("b", "float", rgb[2]));
        var toColor = Add("Vector4ToColor", 720);
        var edges = render.Connections.Where(edge => !(edge.TargetNodeId == output.Id && edge.TargetPortId == "color")).ToList();
        edges.AddRange([new(particle.Id, progress, "a", "age"), new(progress, clamp, "a"), new(clamp, fade, "b", "value"),
            new(fade, color, "a"), new(color, toColor, "a", "value"), new(toColor, output.Id, "color")]);
        return render with { Nodes = nodes, Connections = edges };
    }
}
