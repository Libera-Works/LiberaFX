using System.Text.Json;
using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Gpu;
using LiberaFx.ViewModels.Graph;

namespace LiberaFx.Services.Sprite;

/// <summary>
/// Sprite editor ↔ particle renderers (docs/design/sprite-materials.md). The sprite data (cells, frames,
/// composition) is stored on the Sprite renderer; the texture belongs to the renderer's material: the
/// first texture parameter of a wired Engine Material, or a new built-in sprite material
/// (builtin:default-sprite-alpha / additive, texture "Texture") when nothing is wired.
/// </summary>
public static partial class ParticleSpriteAuthoring
{
    public const string BuiltinTextureParameter = "Texture";

    public static bool Supports(GraphNodeViewModel? node) => node is not null &&
        (HoldsRenderers(node.Definition.Kind) || CpuParticleSchema.IsRenderer(node.Definition.Kind) ||
         GpuParticleEditorService.IsGpu(node.Definition.Kind));

    /// <summary>The sprite data of the edited renderer and the texture its material shows (for cutting cells).</summary>
    public static (SpriteAnimationData? Animation, SpriteCompositionData? Composition, string Path) Read(GraphNodeViewModel node)
    {
        if (GpuParticleEditorService.IsGpu(node.Definition.Kind))
        {
            var state = GpuParticleEditorService.ReadState(node);
            var render = SpriteTarget(state);
            var settings = render is null ? null : state.RendererSettings.GetValueOrDefault(render.Id);
            var gpuPort = render is null || GpuRenderGraph.Renderer(node.ChildGraph, render.Id) is not { } gpuRenderer ? null
                : MaterialPort(node.ChildGraph!, gpuRenderer.Id);
            var material = gpuPort is null ? null : node.Workspace.Connections.FirstOrDefault(c => c.Target == node && c.TargetPortId == gpuPort)?.Source;
            return (settings?.SpriteAnimation, settings?.SpriteComposition, MaterialTexture(material?.Parameters, material?.Definition.Kind));
        }
        GraphNodeSnapshot? draw;
        string path = "";
        if (HoldsRenderers(node.Definition.Kind))
        {
            draw = SpriteDraw(node.ChildGraph);
            if (draw is not null && MaterialPort(node.ChildGraph!, draw.Id) is { } port &&
                node.Workspace.Connections.FirstOrDefault(c => c.Target == node && c.TargetPortId == port)?.Source is { } material)
                path = MaterialTexture(material.Parameters, material.Definition.Kind);
        }
        else draw = new(node.Id, node.Definition.Kind, node.Name, 0, 0, node.Definition.PortType, node.Definition.PortCategory,
            Parameters: node.Parameters);
        JsonElement Value(string id) => draw?.Parameters?.FirstOrDefault(p => p.Id == id)?.Value ?? default;
        return (SpriteAnimationData.Deserialize(Value("spriteData")), SpriteCompositionData.Deserialize(Value("compositionData")), path);
    }

    /// <summary>The GPU sprite step the Sprite editor edits: the first one with sprite data, else the first sprite step.</summary>
    private static FlowStep? SpriteTarget(GpuEditorState state)
    {
        var sprites = state.Program.Flow.Where(flow => flow.Kind == FlowKind.RenderSprite &&
            (state.RendererSettings.GetValueOrDefault(flow.Id)?.Renderer ?? GpuSpriteRenderer.Sprite) == GpuSpriteRenderer.Sprite).ToArray();
        return sprites.FirstOrDefault(flow => state.RendererSettings.GetValueOrDefault(flow.Id)?.SpriteAnimation is not null ||
                state.RendererSettings.GetValueOrDefault(flow.Id)?.SpriteComposition is not null)
            ?? sprites.FirstOrDefault();
    }

    // A CPU Particle or a Direct Draw: both hold renderer cards whose Material pins are the node's pins.
    private static bool HoldsRenderers(GraphNodeKind kind) => CpuParticleSchema.IsContainer(kind) || DirectDrawSchema.IsNode(kind);

    private static bool IsSpriteDraw(GraphNodeKind kind) => CpuParticleSchema.Name(kind) == "CpuParticleSpriteDraw";

    private static GraphNodeSnapshot? SpriteDraw(GraphSnapshot? child) =>
        child?.Nodes.FirstOrDefault(n => IsSpriteDraw(n.Kind) && n.Parameters?.Any(p => p.Id is "spriteData" or "compositionData" &&
            p.Value.ValueKind is JsonValueKind.Object or JsonValueKind.String && p.Value.ToString() is not ("" or "{}")) == true)
        ?? child?.Nodes.FirstOrDefault(n => IsSpriteDraw(n.Kind));

    // The container's outer pin feeding a renderer's material: the Input Material node wired to it.
    private static string? MaterialPort(GraphSnapshot child, Guid drawId) =>
        RendererInputs.OuterPin(child, drawId, RendererInputs.MaterialPort);

    private static string MaterialTexture(IReadOnlyList<NodeParameterSnapshot>? parameters, GraphNodeKind? kind)
    {
        if (kind is not { } materialKind || GraphNodeDefinition.Find(materialKind) is not { TypeName: "EngineMaterial" } definition) return "";
        var texture = RenderNodeSchema.Read(definition, parameters).FirstOrDefault(p => p.Kind == "texture");
        if (texture is null) return "";
        var value = parameters?.FirstOrDefault(p => p.Id == texture.Id)?.Value ?? texture.Value;
        return value.ValueKind == JsonValueKind.String ? value.GetString() ?? "" : "";
    }

    public static GraphNodeViewModel Apply(GraphWorkspaceViewModel graph, GraphNodeViewModel target, EngineAsset asset,
        SpriteAnimationData? animation, SpriteCompositionData? composition)
    {
        if (!graph.Nodes.Contains(target) || !Supports(target)) throw new InvalidOperationException("Select a CPU Particle, GPU Particle or Direct Draw in the active graph.");
        if (!string.Equals(asset.AssetClass, "texture", StringComparison.OrdinalIgnoreCase)) throw new ArgumentException("Select a texture.");
        EngineAssetPath.Validate(asset.Path);
        _ = ParticleSpriteAnimation.Compile(animation, composition) ?? throw new InvalidDataException("Create a sprite animation first.");
        var before = graph.CreateSnapshot();
        var nodes = before.Nodes.ToList();
        var connections = before.Connections.ToList();
        var index = nodes.FindIndex(n => n.Id == target.Id);
        var node = nodes[index];
        string? materialPort;
        string blend;
        if (GpuParticleEditorService.IsGpu(node.Kind))
        {
            var state = GpuParticleEditorService.ReadState(node);
            if (state.IsFluid) throw new InvalidOperationException("Select GPU Particle, not a fluid.");
            var flow = SpriteTarget(state) ?? throw new InvalidDataException("The GPU program has no sprite renderer.");
            var renderers = new Dictionary<string, GpuRendererSettings>(state.RendererSettings);
            var settings = renderers.GetValueOrDefault(flow.Id) ?? new GpuRendererSettings();
            renderers[flow.Id] = settings with { SpriteAnimation = animation, SpriteComposition = composition };
            blend = settings.Material == SpriteMaterial.DefaultAdditive ? "Additive" : "Alpha";
            nodes[index] = node with { Parameters = Replace(node.Parameters, new(GpuParticleEditorService.ParameterId, "gpuState",
                JsonSerializer.SerializeToElement(state with { RendererSettings = renderers }, GpuParticleEditorService.Json))) };
            materialPort = GpuRenderGraph.Renderer(node.ChildGraph, flow.Id) is { } gpuRenderer ? MaterialPort(node.ChildGraph!, gpuRenderer.Id) : null;
        }
        else if (HoldsRenderers(node.Kind))
        {
            var draw = SpriteDraw(node.ChildGraph) ?? throw new InvalidDataException("The CPU Particle or Direct Draw has no Sprite renderer.");
            blend = Blend(draw);
            materialPort = MaterialPort(node.ChildGraph!, draw.Id);
            nodes[index] = node with { ChildGraph = node.ChildGraph! with { Nodes = node.ChildGraph.Nodes
                .Select(n => n.Id == draw.Id ? WithSpriteData(n, animation, composition) : n).ToArray() } };
        }
        else
        {
            // A renderer edited inside its particle: the texture is set on the particle's material from the parent graph.
            if (!IsSpriteDraw(node.Kind)) throw new InvalidOperationException("Select a Sprite renderer.");
            nodes[index] = WithSpriteData(node, animation, composition);
            graph.History.Execute(new ReplaceGraphSnapshotCommand(graph, before, before with { Nodes = nodes }, "Edit particle sprite"));
            return graph.GetNode(target.Id);
        }
        if (materialPort is null) throw new InvalidDataException("The Sprite renderer has no material input.");
        var edge = connections.FirstOrDefault(c => c.TargetNodeId == node.Id && c.TargetPortId == materialPort);
        var source = edge is null ? null : nodes.FirstOrDefault(n => n.Id == edge.SourceNodeId);
        if (source is null)
        {
            var material = CreateBuiltinMaterial(asset.Path, blend, node.X - 320, node.Y + 40);
            nodes.Add(material);
            connections.Add(new(material.Id, node.Id, materialPort, "value"));
        }
        else
        {
            var definition = GraphNodeDefinition.Find(source.Kind);
            // A Procedural Material keeps its own textures and reads the flipbook with its Sprite Flipbook
            // operations (sprite-materials.md): only the sprite data changes.
            if (ProceduralResourceSchema.Name(source.Kind) == "ProceduralMaterial")
            {
                graph.History.Execute(new ReplaceGraphSnapshotCommand(graph, before,
                    before with { Nodes = nodes, Connections = connections }, "Edit particle sprite"));
                return graph.GetNode(target.Id);
            }
            if (definition?.TypeName != "EngineMaterial")
                throw new InvalidOperationException("The particle's material is neither an Engine Material nor a Procedural Material.");
            var texture = RenderNodeSchema.Read(definition, source.Parameters).FirstOrDefault(p => p.Kind == "texture")
                ?? throw new InvalidOperationException("The particle's Engine Material has no texture parameter for the sprite.");
            var sourceIndex = nodes.IndexOf(source);
            nodes[sourceIndex] = source with { Parameters = Replace(source.Parameters,
                new(texture.Id, "string", JsonSerializer.SerializeToElement(asset.Path))) };
        }
        graph.History.Execute(new ReplaceGraphSnapshotCommand(graph, before,
            before with { Nodes = nodes, Connections = connections }, "Edit particle sprite"));
        return graph.GetNode(target.Id);
    }

    /// <summary>An Engine Material node using Libera's built-in sprite material with the given texture.</summary>
    public static GraphNodeSnapshot CreateBuiltinMaterial(string texturePath, string blend, double x, double y)
    {
        var definition = GraphNodeDefinition.All.Single(d => d.TypeName == "EngineMaterial");
        var schema = RenderNodeSchema.EncodeMaterials([new EngineMaterial(0, SpriteMaterial.Default(blend), "Libera Sprite",
            [new EngineMaterialParameter(BuiltinTextureParameter, "texture", JsonSerializer.SerializeToElement(texturePath))])]);
        var texture = RenderNodeSchema.Describe(schema).Single();
        return new(Guid.NewGuid(), definition.Kind, "Sprite material", x, y, definition.PortType, definition.PortCategory,
            Parameters: [new("materialSchema", "string", JsonSerializer.SerializeToElement(schema)),
                new(texture.Id, "string", JsonSerializer.SerializeToElement(texturePath))]);
    }

    private static string Blend(GraphNodeSnapshot draw) =>
        draw.Parameters?.FirstOrDefault(p => p.Id == "blendMode")?.Value is { ValueKind: JsonValueKind.String } value &&
        value.GetString() == "Additive" ? "Additive" : "Alpha";

    public static GraphNodeSnapshot WithSpriteData(GraphNodeSnapshot draw, SpriteAnimationData? animation, SpriteCompositionData? composition) =>
        draw with
        {
            Parameters = (draw.Parameters ?? []).Where(p => p.Id is not ("spriteData" or "compositionData"))
                .Concat([new NodeParameterSnapshot("spriteData", "spriteData", JsonSerializer.SerializeToElement(animation)),
                    new NodeParameterSnapshot("compositionData", "string", JsonSerializer.SerializeToElement(composition?.Serialize() ?? ""))])
                .ToArray()
        };

    private static IReadOnlyList<NodeParameterSnapshot> Replace(IReadOnlyList<NodeParameterSnapshot>? parameters, NodeParameterSnapshot value) =>
        (parameters ?? []).Where(p => p.Id != value.Id).Append(value).ToArray();
}
