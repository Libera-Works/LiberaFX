using System.Text.Json;
using LiberaFx.Converter.Cpu;
using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Gpu;

namespace LiberaFx.Tests;

// #421: one linear light, (1, 0.36, 0.03), through every draw. On an 8-bit screen it is (255, 162, 48) in every renderer of an engine.
//   light-{renderer}.lfxp                         a Procedural Material of that light, opacity 1, alpha
//   light-direct-sprite-{additive,opaque,masked}.lfxp   the same with the other blends
//   light-direct-sprite-bright.lfxp               four times that light
//   light-direct-{sprite,ribbon,metaball}-default.lfxp  no material: the light is the Render Graph's Color. The metaball is lit
//   light-direct-sprite-texture.lfxp              an Engine Texture on a Procedural Material (#647): LightTexture, and half of white as Color
//   light-direct-sprite-texture-{stop,small,normal,normal-up}.lfxp   the same (#423) with T_Light, T_Small and T_Normal: the first two stop at their edge, the others are a normal map, with green down or up
internal static partial class MaterialParameterFixtures
{
    private static readonly float[] Light = [1, 0.36f, 0.03f];
    private const string LightTexture = "/Game/LiberaTests/T_Light";
    private static readonly string[] LightRenderers = ["direct-sprite", "direct-model", "direct-ribbon", "direct-metaball",
        "gpu-sprite", "gpu-model", "gpu-ribbon", "gpu-metaball"];

    private static void WriteLight(string directory)
    {
        void Save(string name, GraphSnapshot graph) => File.WriteAllBytes(Path.Combine(directory, $"light-{name}.lfxp"),
            SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph)));
        foreach (var renderer in LightRenderers) Save(renderer, Surface(renderer, "alpha", [.. Light, 1]));
        foreach (var blend in new[] { "additive", "opaque", "masked" }) Save("direct-sprite-" + blend, Surface("direct-sprite", blend, [.. Light, 1]));
        Save("direct-sprite-bright", Surface("direct-sprite", "opaque", [.. Light.Select(value => value * 4), 1]));
        foreach (var renderer in new[] { "direct-sprite", "direct-ribbon", "direct-metaball" })
            Save(renderer + "-default", Colored(Surface(renderer, ""), Light, material: null));
        var picture = LiberaFx.Services.Sprite.ParticleSpriteAuthoring.Picture(LightTexture, "alpha", 0, 0);
        GraphNodeSnapshot Chosen(string asset, string choice, string value) => picture.Texture with
            { Parameters = [Parameter(EngineTextureWiring.Location, "string", "/Game/LiberaTests/" + asset), Parameter(choice, "string", value)] };
        var textured = Colored(Surface("direct-sprite", ""), [0.5f, 0.5f, 0.5f], picture.Material);
        var shown = textured.Nodes.Single(node => node.Kind == picture.Material.Kind);
        foreach (var (name, texture) in new[] { ("", picture.Texture), ("-stop", Chosen("T_Light", EngineTextureWiring.Edge, EngineTextureWiring.Stop)),
            ("-small", Chosen("T_Small", EngineTextureWiring.Edge, EngineTextureWiring.Stop)), ("-normal", Chosen("T_Normal", EngineTextureWiring.ReadAs, EngineTextureWiring.NormalMap)),
            ("-normal-up", Chosen("T_Normal", EngineTextureWiring.ReadAs, EngineTextureWiring.NormalMapGreenUp)) })
            Save("direct-sprite-texture" + name, textured with { Nodes = [.. textured.Nodes, texture], Connections = [.. textured.Connections, picture.Wire with { TargetNodeId = shown.Id }] });
    }

    // The Direct Draw with this Color from its Render Graph, and with the material in place of its own; null: with none.
    private static GraphSnapshot Colored(GraphSnapshot graph, float[] color, GraphNodeSnapshot? material, double alpha = 1)
    {
        var old = graph.Nodes.Single(node => node.Kind == Definition("EngineMaterial").Kind);
        return graph with
        {
            Nodes = [.. graph.Nodes.Where(node => node.Id != old.Id || material is not null).Select(node => node.Id == old.Id ? material! with { Id = old.Id }
                : node.Kind != Definition("DirectDraw").Kind ? node
                : Changed(node, kind => CpuParticleSchema.IsRenderer(kind) || RibbonRendererSchema.Is(kind), card => Painted(card, color, alpha)))],
            Connections = [.. graph.Connections.Where(edge => edge.SourceNodeId != old.Id || material is not null)]
        };
    }

    // The renderer card with a constant colour in its Render Graph.
    private static GraphNodeSnapshot Painted(GraphNodeSnapshot card, float[] color, double alpha)
    {
        if (alpha is >= 0 and <= 1) return Constant(card, "color", Node("Color", Parameter("value", "color", new double[] { color[0], color[1], color[2], alpha })));
        // A Color node takes no alpha outside 0 to 1; a calculated colour can have one (#548).
        var (lanes, made) = (Node("FloatX4", Parameter("value", "vector4", new double[] { color[0], color[1], color[2], alpha })), Node("Vector4ToColor"));
        card = Constant(card, "color", made);
        return card with { ChildGraph = card.ChildGraph! with
        {
            Nodes = [.. card.ChildGraph.Nodes, lanes], Connections = [.. card.ChildGraph.Connections, new(lanes.Id, made.Id, "a")]
        } };
    }
}
