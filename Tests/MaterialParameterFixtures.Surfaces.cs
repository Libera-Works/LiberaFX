using System.Text.Json;
using LiberaFx.Converter.Cpu;
using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Gpu;

namespace LiberaFx.Tests;

// #342: only the material decides how a draw blends, on every renderer. Beside the material parameter fixtures:
//   surface-{renderer}.lfxp             the Engine Material MaterialPath: the engine tests bind an opaque, a masked, an alpha and an
//                                       additive one and each must look as the engine draws it
//   surface-{renderer}-alpha.lfxp       a Procedural Material: green 0.5 at opacity 0.5, over what is behind it,
//   surface-{renderer}-additive.lfxp    or added to it
//   surface-{renderer}-opaque.lfxp      or in place of it (#343): opacity does nothing
//   surface-{renderer}-masked.lfxp      or in place of it where the opacity is the cutoff (0.5) or more: everywhere
//   surface-{sprite}-cut.lfxp           masked with the cutoff 0.25 and an opacity that rises from 0 at U = 0 to 1 at U = 1
// The particles rise apart from each other and every shape is convex: no pixel is covered twice, except by the back of a
// model with a two-sided material. The Procedural Materials of models and metaballs are single-sided for that.
internal static partial class MaterialParameterFixtures
{
    public static readonly string[] Surfaces = ["cpu-sprite", "cpu-model", "cpu-metaball", "gpu-sprite", "gpu-model", "gpu-metaball", "gpu-ribbon",
        "direct-sprite", "direct-model", "direct-metaball", "direct-ribbon"];

    private static void WriteSurfaces(string directory)
    {
        foreach (var renderer in Surfaces)
            foreach (var blend in new[] { "", "alpha", "additive", "opaque", "masked", "cut" })
            {
                if (blend == "cut" && !renderer.EndsWith("sprite", StringComparison.Ordinal)) continue;
                File.WriteAllBytes(Path.Combine(directory, $"surface-{renderer}{(blend.Length == 0 ? "" : "-" + blend)}.lfxp"),
                    SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(Surface(renderer, blend))));
            }
    }

    /// <summary>One effect whose card has an Engine Material, or with a blend a Procedural Material that blends so.</summary>
    internal static GraphSnapshot Surface(string renderer, string blend)
    {
        var model = renderer.EndsWith("model", StringComparison.Ordinal);
        var metaball = renderer.EndsWith("metaball", StringComparison.Ordinal);
        var material = Node("EngineMaterial", Parameter("materialSchema", "string",
            RenderNodeSchema.EncodeMaterials([new EngineMaterial(0, MaterialPath, "M_Parameters", [])])));
        if (blend.Length > 0)
        {
            var color = ProceduralResourceSchema.CreatePixel(1, 0);
            new[] { 0, 0.5f, 0, 0.5f }.CopyTo(color.Values, 0);
            var recipe = new ProceduralRecipe { Operations = [color], OutputRegister = 1, Blend = blend, DoubleSided = !model && !metaball };
            if (blend == "cut")
            {
                color.Values[3] = 1;
                recipe = recipe with { Blend = "masked", Cutoff = 0.25f, OutputRegister = 4, Operations = [color, ProceduralResourceSchema.CreatePixel(0, 0),
                    ProceduralResourceSchema.CreatePixel(4, 2), ProceduralResourceSchema.CreatePixel(29, 1) with { InputB = 3 }] };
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
            system = Node("DirectDraw") with { ChildGraph = DirectDrawSchema.CreateRibbonChild("", out var card) };
            system = Changed(system, RibbonRendererSchema.Is, node => node with { Parameters = [Parameter("width", "float", 0.8)] });
            materialPin = RendererInputs.OuterPin(system.ChildGraph!, card, RendererInputs.MaterialPort)!;
            modelPin = null;
            var line = Node("RibbonPointList"); // (0, 0, 0) to (1, 0, 0)
            nodes.Add(line);
            edges.Add(new(line.Id, system.Id, CpuParticleSchema.PortId(card), null));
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
        else if (renderer == "gpu-ribbon")
        {
            // Short trails behind the particles; the Sprite card, which a GPU particle keeps, draws at size zero: nothing.
            (system, _, modelPin) = Gpu(false, "");
            system = Changed(system, GpuRenderGraph.IsRenderer, node => Constant(node, "size", Node("FloatX2", Parameter("value", "vector2", new double[] { 0, 0 }))));
            system = system with { Parameters = [.. system.Parameters!, Parameter(TopologyLayer.ProducerParameter, "string", "Surface")] };
            var card = Node(RibbonRendererSchema.GpuKindName, Parameter(TopologyLayer.DrawParameter, "string", "Trails"), Parameter("width", "float", 1.0),
                Parameter(RendererBounds.ModeParameterId, "string", RendererBounds.Fixed));
            card = White(card);
            var (inputs, wires) = RendererInputs.Create(card);
            system = system with { ChildGraph = system.ChildGraph! with { Nodes = [.. system.ChildGraph.Nodes, card, .. inputs], Connections = [.. system.ChildGraph.Connections, .. wires] } };
            materialPin = RendererInputs.OuterPin(system.ChildGraph, card.Id, RendererInputs.MaterialPort)!;
            var source = Node("TopologySource", Parameter(TopologyLayer.SourceParameter, "string", "Surface"));
            var rule = Node("TopologyTrail", Parameter("points", "int", 16), Parameter("maxAge", "float", 0.5));
            var output = Node("TopologyOutput", Parameter(TopologyLayer.OutputParameter, "string", "Trails"));
            var layer = GraphNodeDefinition.Find(GraphLayers.TopologyKind)!;
            nodes.Add(new GraphNodeSnapshot(Guid.NewGuid(), layer.Kind, layer.Name, 0, 0, layer.PortType, layer.PortCategory,
                ChildGraph: new GraphSnapshot([source, rule, output], [new(source.Id, rule.Id, TopologyLayer.DrawPort), new(rule.Id, output.Id, TopologyLayer.DrawPort)])));
        }
        else
            (system, materialPin, modelPin) = renderer.StartsWith("gpu", StringComparison.Ordinal) ? Gpu(model, "", metaball: metaball) : Cpu(model, "", metaball: metaball);
        // The particles are black; a Procedural Material is multiplied by the colour after the Render Graph.
        if (renderer.StartsWith("cpu", StringComparison.Ordinal)) system = Changed(system, CpuParticleSchema.IsRenderer, White);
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
