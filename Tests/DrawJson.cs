using System.Text.Json;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Compilation;
using LiberaFx.Services.Sprite;
using LiberaFx.ViewModels.Graph;

/// <summary>Test helpers: the CPU draw descriptors a graph compiles to (Direct Draws are lowered first).</summary>
internal static class DrawJson
{
    public static JsonElement[] Draws(GraphSnapshot graph, IRenderResourceBindingContext? resources = null) =>
        CpuParticleCompilation.Draws(DirectDrawSchema.Lower(graph), resources).Select(draw => JsonSerializer.SerializeToElement(draw)).ToArray();

    /// <summary>The root program of a graph with Direct Draws or CPU Particles (they need the package path).</summary>
    public static VfxProgram Program(GraphSnapshot graph)
    {
        var lowered = CpuParticleCompilation.LowerEmitters(RibbonRendererCompiler.BindDrawMatrices(DirectDrawSchema.Lower(graph)));
        var cpu = CpuParticleCompilation.Lower(lowered, null, null);
        return VfxProgram.CompileForPackage(cpu.Graph, cpu.SignalTypes);
    }

    /// <summary>Adds a Direct Draw (Model card) drawing the given Engine Model or Procedural Model node.</summary>
    public static GraphSnapshot WithDirectDraw(GraphSnapshot graph, Guid modelId)
    {
        var direct = LiberaFx.Services.Samples.DirectDrawAuthoring.Node(DirectDrawSchema.KindName, "Draw", 400, 0,
            child: DirectDrawSchema.CreateModelChild(out var modelPin, out _));
        return graph with { Nodes = [.. graph.Nodes, direct], Connections = [.. graph.Connections, new(modelId, direct.Id, modelPin, "value")] };
    }

    /// <summary>The model payload (materials, inputs, textures) of the only model renderer.</summary>
    public static JsonElement Model(GraphSnapshot graph) =>
        Draws(graph).Single(draw => draw.TryGetProperty("kind", out var kind) && kind.GetString() == "model").GetProperty("model");

    /// <summary>The sprite data on the first Sprite renderer of a Direct Draw or CPU Particle node.</summary>
    public static SpriteAnimationData? SpriteData(GraphNodeSnapshot holder)
    {
        var sprite = holder.ChildGraph!.Nodes.First(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleSpriteDraw");
        return SpriteAnimationData.Deserialize(sprite.Parameters?.FirstOrDefault(p => p.Id == "spriteData")?.Value ?? default);
    }

    /// <summary>The Direct Draw a node made by RenderNodeAuthoring.CreateModel (an Engine Model) feeds.</summary>
    public static GraphNodeViewModel DirectDrawOf(GraphWorkspaceViewModel graph, GraphNodeViewModel model) =>
        graph.Connections.Single(connection => connection.Source.Id == model.Id && DirectDrawSchema.IsNode(connection.Target.Definition.Kind)).Target;

    public static GraphNodeKind EngineModelKind =>
        GraphNodeDefinition.All.Single(definition => definition.TypeName == "EngineModel").Kind;

    /// <summary>
    /// An Engine Model drawn by a Direct Draw placed by a Transform (what an old Model Draw with position / rotation /
    /// scale pins was). Wire positions into Placement's "position".
    /// </summary>
    public static (GraphNodeViewModel Model, GraphNodeViewModel Draw, GraphNodeViewModel Placement) PlacedModel(
        GraphWorkspaceViewModel graph, string assetPath, string platform = "Unreal")
    {
        var model = LiberaFx.Services.Samples.RenderNodeAuthoring.CreateModel(graph,
            new LiberaFx.Services.Assets.EngineAsset(assetPath, "Fixture model", "model", platform));
        var draw = DirectDrawOf(graph, model);
        var placement = graph.CreateNode(new GraphNodeKind("Transform"));
        if (!graph.TryConnectNodes(placement, draw, out _, "drawMatrix", "value"))
            throw new InvalidOperationException("Could not place the fixture Direct Draw.");
        return (graph.GetNode(model.Id), graph.GetNode(draw.Id), graph.GetNode(placement.Id));
    }
}
