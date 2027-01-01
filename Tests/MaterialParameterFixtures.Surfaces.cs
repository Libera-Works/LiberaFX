using System.Text.Json;
using LiberaFx.Converter.Cpu;
using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.Sprite;

namespace LiberaFx.Tests;

// #342: only the material decides how a draw blends, on every renderer. Beside the material parameter fixtures:
//   surface-{renderer}.lfxp             the Engine Material MaterialPath: the engine tests bind an opaque, a masked, an alpha and an
//                                       additive one and each must look as the engine draws it
//   surface-{renderer}-alpha.lfxp       a Procedural Material: green 0.5 at opacity 0.5, over what is behind it,
//   surface-{renderer}-additive.lfxp    or added to it
//   surface-{renderer}-opaque.lfxp      or in place of it (#343): opacity does nothing
//   surface-{renderer}-masked.lfxp      or in place of it where the opacity is the cutoff (0.5) or more: everywhere
//   surface-{sprite}-cut.lfxp           masked with the cutoff 0.25 and an opacity that rises from 0 at U = 0 to 1 at U = 1
//   surface-{sprite}-corner.lfxp        the same with the opacity U x V: a sprite is wide at its bottom (V = 1) and narrow at its top
//   surface-{renderer}-over.lfxp        #548: Alpha with green 0.5 at opacity 1.5: green 0.75, and what is behind it times -0.5
//   surface-{renderer}-under.lfxp       the same at opacity -0.5: green -0.25, and what is behind it times 1.5
//   surface-{few}-overadd.lfxp          Additive at opacity 1.5: green 0.75 is added
//   surface-{few}-underadd.lfxp         Additive, blue 0.5 at opacity -0.5: blue 0.25 is taken away
//   surface-{few}-bright.lfxp           Alpha with green 1.6 at opacity 0.5
//   surface-{plain}-plain.lfxp          no material; the Render Graph's Color is green 0.5 with alpha 1.5, or -0.5 (-plainunder)
//   surface-{plain}-plainbright.lfxp    the same with the Color (4, 2, 1) and alpha 0.1, #223: light above 1 is not cut
//   surface-{renderer}-{alpha,additive,opaque}-nofog.lfxp   #647: with Receive Fog off
//   shadow-{model,metaball of cpu,gpu,direct}-{opaque,masked,alpha}.lfxp   #647: with Cast Shadows on the card
//   surface-{cpu,gpu}-metaball-tint.lfxp the Alpha material is green 1, the Render Graph's Color green 0.5 with alpha 0.5: as -alpha
//   surface-{cpu,gpu}-metaball-tintover.lfxp   #567: green 0.25 times a Color of 2 with alpha 1.5: as -over; -tintunder: alpha -0.5, as -under
//   sides-{renderer}-{one,two}.lfxp    -alpha with Double sided off and on: a closed shape is one layer or two
// The particles rise apart from each other and every shape is convex: no pixel is covered twice, except by the back of a
// model with a two-sided material. The Procedural Materials of models and metaballs are single-sided for that.
internal static partial class MaterialParameterFixtures
{
    public static readonly string[] Surfaces = ["cpu-sprite", "cpu-model", "cpu-metaball", "gpu-sprite", "gpu-model", "gpu-metaball", "gpu-ribbon",
        "direct-sprite", "direct-model", "direct-metaball", "direct-ribbon"];
    private static readonly string[] Few = ["cpu-sprite", "cpu-model", "gpu-model"]; // Unity draws them with three shaders

    private static void WriteSurfaces(string directory)
    {
        // #511: a CPU ribbon with the Engine Material, to see that the picture lies on a GPU ribbon the same way.
        File.WriteAllBytes(Path.Combine(directory, "surface-cpu-ribbon.lfxp"), SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(Surface("cpu-ribbon", ""))));
        WriteSides(directory);
        // #647 named-{renderer}-{has,lacks}.lfxp: the Engine Material is set through a parameter Color, which the one of the engine tests has, or Missing.
        foreach (var renderer in new[] { "direct-ribbon", "direct-model", "gpu-ribbon", "gpu-model" })
            foreach (var (name, parameter) in new[] { ("has", "Color"), ("lacks", "Missing") })
            {
                var graph = Surface(renderer, "");
                var old = graph.Nodes.Single(node => node.Kind == Definition("EngineMaterial").Kind);
                var schema = RenderNodeSchema.EncodeMaterials([new EngineMaterial(0, MaterialPath, "M_Parameters",
                    [new EngineMaterialParameter(parameter, "vector", JsonSerializer.SerializeToElement(new[] { 0d, 1, 0, 1 }))])]);
                File.WriteAllBytes(Path.Combine(directory, $"named-{renderer}-{name}.lfxp"), SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph with
                    { Nodes = [.. graph.Nodes.Select(node => node != old ? node : Node("EngineMaterial", Parameter("materialSchema", "string", schema)) with { Id = old.Id })] })));
            }
        foreach (var renderer in new[] { "direct-sprite", "direct-ribbon" })
            foreach (var (name, alpha) in new[] { ("plain", 1.5), ("plainunder", -0.5) })
                File.WriteAllBytes(Path.Combine(directory, $"surface-{renderer}-{name}.lfxp"),
                    SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(Colored(Surface(renderer, ""), [0, 0.5f, 0], material: null, alpha))));
        foreach (var renderer in new[] { "direct-sprite", "direct-ribbon" })
            File.WriteAllBytes(Path.Combine(directory, $"surface-{renderer}-plainbright.lfxp"), SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(
                Colored(Surface(renderer, ""), [4, 2, 1], material: null, 0.1))));
        foreach (var renderer in new[] { "cpu-metaball", "gpu-metaball" })
            foreach (var (name, shown, tint, alpha) in new[] { ("tint", 1f, 0.5f, 0.5), ("tintover", 0.25f, 2f, 1.5), ("tintunder", 0.25f, 2f, -0.5) })
            {
                var graph = Surface(renderer, "alpha", [0, shown, 0, 1]);
                bool Card(GraphNodeKind kind) => CpuParticleSchema.IsRenderer(kind) || GpuRenderGraph.IsRenderer(kind);
                File.WriteAllBytes(Path.Combine(directory, $"surface-{renderer}-{name}.lfxp"), SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph with
                {
                    Nodes = [.. graph.Nodes.Select(node => node.ChildGraph is { } child && child.Nodes.Any(item => Card(item.Kind)) ? Changed(node, Card, card => Painted(card, [0, tint, 0], alpha)) : node)]
                })));
            }
        foreach (var renderer in Surfaces)
            foreach (var blend in new[] { "", "alpha", "additive", "opaque", "masked", "cut", "corner", "over", "under", "overadd", "underadd", "bright" })
            {
                if (blend is "cut" or "corner" && !renderer.EndsWith("sprite", StringComparison.Ordinal) || blend is "overadd" or "underadd" or "bright" && !Few.Contains(renderer)) continue;
                File.WriteAllBytes(Path.Combine(directory, $"surface-{renderer}{(blend.Length == 0 ? "" : "-" + blend)}.lfxp"),
                    SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(Surface(renderer, blend))));
            }
    }

    private static void WriteSides(string directory)
    {
        foreach (var renderer in new[] { "cpu-model", "gpu-model", "direct-model", "cpu-metaball", "gpu-metaball", "direct-metaball" })
            foreach (var blend in new[] { "opaque", "masked", "alpha" })
                File.WriteAllBytes(Path.Combine(directory, $"shadow-{renderer}-{blend}.lfxp"),
                    SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(WithShadows(Surface(renderer, blend)))));
        foreach (var renderer in new[] { "cpu-sprite", "cpu-model", "cpu-metaball", "gpu-sprite", "gpu-model", "gpu-metaball", "direct-ribbon" })
            foreach (var blend in new[] { "alpha", "additive", "opaque" })
                File.WriteAllBytes(Path.Combine(directory, $"surface-{renderer}-{blend}-nofog.lfxp"),
                    SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(Surface(renderer, blend, receivesFog: false))));
        foreach (var renderer in Surfaces)
            foreach (var two in new[] { false, true })
                File.WriteAllBytes(Path.Combine(directory, $"sides-{renderer}-{(two ? "two" : "one")}.lfxp"),
                    SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(Surface(renderer, "alpha", doubleSided: two))));
    }

    /// <summary>The graph with Cast Shadows on at every renderer card.</summary>
    internal static GraphSnapshot WithShadows(GraphSnapshot graph)
    {
        static bool Card(GraphNodeKind kind) => CpuParticleSchema.IsRenderer(kind) || GpuRenderGraph.IsRenderer(kind);
        return graph with
        {
            Nodes = [.. graph.Nodes.Select(node => node.ChildGraph is { } child && child.Nodes.Any(item => Card(item.Kind)) ? Changed(node, Card, card => card with
            {
                Parameters = [.. (card.Parameters ?? []).Where(parameter => parameter.Id != CastShadows.Parameter), Parameter(CastShadows.Parameter, "bool", true)]
            }) : node)]
        };
    }

    /// <summary>One effect whose card has an Engine Material, or with a blend a Procedural Material that blends so.</summary>
    /// <param name="light">What the Procedural Material shows, with its opacity; null: green 0.5 at opacity 0.5.</param>
    internal static GraphSnapshot Surface(string renderer, string blend, float[]? light = null, bool? doubleSided = null, bool receivesFog = true)
    {
        var model = renderer.EndsWith("model", StringComparison.Ordinal);
        var metaball = renderer.EndsWith("metaball", StringComparison.Ordinal);
        var material = Node("EngineMaterial", Parameter("materialSchema", "string",
            RenderNodeSchema.EncodeMaterials([new EngineMaterial(0, MaterialPath, "M_Parameters", [])])));
        if (blend.Length > 0)
        {
            var color = ProceduralResourceSchema.CreatePixel(1, 0);
            (light ?? blend switch
            {
                "over" or "overadd" => [0, 0.5f, 0, 1.5f], "under" => [0, 0.5f, 0, -0.5f], "underadd" => [0, 0, 0.5f, -0.5f], "bright" => [0, 1.6f, 0, 0.5f],
                _ => new[] { 0, 0.5f, 0, 0.5f }
            }).CopyTo(color.Values, 0);
            var named = blend switch { "over" or "under" or "bright" => "alpha", "overadd" or "underadd" => "additive", _ => blend };
            var recipe = new ProceduralRecipe { Operations = [color], OutputRegister = 1, Blend = named, DoubleSided = doubleSided ?? (!model && !metaball), ReceivesFog = receivesFog };
            if (blend == "cut")
            {
                color.Values[3] = 1;
                recipe = recipe with { Blend = "masked", Cutoff = 0.25f, OutputRegister = 4, Operations = [color, ProceduralResourceSchema.CreatePixel(0, 0),
                    ProceduralResourceSchema.CreatePixel(4, 2), ProceduralResourceSchema.CreatePixel(29, 1) with { InputB = 3 }] };
            }
            if (blend == "corner")
            {
                color.Values[3] = 1;
                var v = ProceduralResourceSchema.CreatePixel(28, 2);
                v.Values[0] = 1;
                recipe = recipe with { Blend = "masked", Cutoff = 0.25f, OutputRegister = 5, Operations = [color, ProceduralResourceSchema.CreatePixel(0, 0), v,
                    ProceduralResourceSchema.CreatePixel(18, 2) with { InputB = 3 }, ProceduralResourceSchema.CreatePixel(29, 1) with { InputB = 4 }] };
            }
            material = ProceduralPixelGraph.WithRecipe(Node("ProceduralMaterial"), recipe);
        }
        var owner = Node("OwnerMatrix");
        var nodes = new List<GraphNodeSnapshot> { owner, material };
        var edges = new List<GraphConnectionSnapshot>();
        GraphNodeSnapshot system;
        string materialPin;
        string? modelPin;
        if (renderer == "direct-ribbon")
        {
            (system, materialPin) = DirectRibbon(nodes, edges);
            modelPin = null;
        }
        else if (renderer.StartsWith("direct", StringComparison.Ordinal))
        {
            modelPin = null;
            var child = model ? DirectDrawSchema.CreateModelChild(out modelPin, out _) : DirectDrawSchema.CreateChild();
            if (metaball)
            {
                var kind = Definition("CpuParticleMetaballRenderer").Kind;
                child = child with { Nodes = [.. child.Nodes.Select(node => CpuParticleSchema.IsRenderer(node.Kind) ? RenderGraphSchema.WithDefault(node with { Kind = kind, ChildGraph = null }) : node)] };
            }
            materialPin = CpuParticleSchema.PortId(child.Nodes.Single(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleInputMaterial").Id);
            system = Node("DirectDraw") with { ChildGraph = child };
        }
        else if (renderer is "gpu-ribbon" or "cpu-ribbon")
        {
            // Short trails behind the particles.
            (system, materialPin, var layer) = ParticleRibbon(renderer == "gpu-ribbon", Node("TopologyTrail", Parameter("points", "int", 16), Parameter("maxAge", "float", 0.5)), 0);
            modelPin = null;
            nodes.Add(layer);
        }
        else
            (system, materialPin, modelPin) = renderer.StartsWith("gpu", StringComparison.Ordinal) ? Gpu(model, "", metaball: metaball) : Cpu(model, "", metaball: metaball);
        // The particles are black; a Procedural Material is multiplied by the colour after the Render Graph.
        if (renderer.StartsWith("cpu", StringComparison.Ordinal) && renderer != "cpu-ribbon") system = Changed(system, CpuParticleSchema.IsRenderer, White);
        else if (renderer.StartsWith("gpu", StringComparison.Ordinal) && renderer != "gpu-ribbon") system = Changed(system, GpuRenderGraph.IsRenderer, White);
        nodes.Add(system);
        edges.Add(new(owner.Id, system.Id, "drawMatrix", "value"));
        edges.Add(new(material.Id, system.Id, materialPin, "value"));
        if (modelPin is not null)
        {
            var shape = blend.Length > 0 ? ProceduralGraph.WithRecipe(Node("ProceduralModel"), new() { Shape = 15, SegmentsU = 2, SegmentsV = 2 }) // a box
                : Node("EngineModel", Parameter("assetPath", "string", DirectDrawTests.Cube));
            nodes.Add(shape);
            edges.Add(new(shape.Id, system.Id, modelPin, "value"));
        }
        return new GraphSnapshot(nodes, edges) { AutoDestroyWhenIdle = false };
    }
}
