using LiberaFx.Services.Assets;
using System.Text.Json;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Gpu;

namespace LiberaFx.Tests;

// Render targets R4 (#132, docs/design/post-process.md §5): renderers that draw into a slot with their own material's
// shader. Engine fixtures written beside the sprite ones by --render-target-fixtures (RenderTargetTests.WriteFixtures):
//   direct-model-distortion.lfxp  a Direct Draw at (1, 2, 3) with a Model card (the engine cube, its default material)
//   gpu-model-distortion.lfxp     the default GPU particle drawn by a GPU Model Renderer (the engine cube)
//   direct-ribbon-distortion.lfxp a Direct Draw at (1, 2, 3) with a camera-facing Ribbon card over a Ribbon Point List
//   cpu-engine-distortion.lfxp    the default CPU particle whose sprite draws with an Engine Material (EngineMaterialPath)
//   direct-metaball-distortion.lfxp the DirectMetaball sample (one 0.65 m droplet) moved to (1, 2, 3), built-in surface
//   gpu-metaball-distortion.lfxp  a GPU particle drawn by a GPU Metaball Renderer, built-in surface
//   gpu-ribbon-distortion.lfxp    a GPU particle's trail with a Procedural Material, its UV (U, V, 0) (#341, Unreal)
//   gpu-ribbon-plain-distortion.lfxp the same trail without a material: the colour of its points (#132, Unreal)
//   direct-material-metaball-distortion.lfxp the droplet with a Procedural Material: (0.2, 0.2, 0) at alpha 0.25 (#489)
// Every renderer sits under the Distortion slot only, so nothing may reach the scene colour.
public static class RenderTargetMeshFixtures
{
    public const string EngineMaterialPath = "/Game/LiberaTests/M_SlotSprite";
    private const string Slot = "Distortion";

    public static readonly string[] Files =
        ["direct-model-distortion.lfxp", "gpu-model-distortion.lfxp", "direct-ribbon-distortion.lfxp", "cpu-engine-distortion.lfxp",
         "direct-metaball-distortion.lfxp", "gpu-metaball-distortion.lfxp", "gpu-ribbon-distortion.lfxp",
         "gpu-ribbon-plain-distortion.lfxp", "direct-material-metaball-distortion.lfxp"];

    public static void Write(string directory)
    {
        void Save(string file, GraphSnapshot graph) => File.WriteAllBytes(Path.Combine(directory, file),
            LiberaFx.Converter.Cpu.SpawnableGroupPackageBinary.Serialize(LiberaFx.Converter.Cpu.SpawnableGroupPackage.Compile(graph)));
        var model = DirectDrawTests.Sample(out var modelDraw, "model");
        Save(Files[0], Replace(model, modelDraw.Id, node => Targeted(node, CpuParticleSchema.IsRenderer)));
        var gpu = GpuModelRendererTests.Sample(out var gpuNode);
        Save(Files[1], Replace(gpu, gpuNode.Id, node => Targeted(node, GpuRenderGraph.IsRenderer)));
        var ribbon = DirectDrawTests.Sample(out var ribbonDraw, "ribbon");
        Save(Files[2], Replace(ribbon, ribbonDraw.Id, node => Targeted(node, CpuParticleSchema.IsRibbonRenderer, facing: true)));
        Save(Files[3], EngineSprite());
        // #132: Metaball cards under the slot (their surfaces draw with the built-in metaball material).
        Save(Files[4], DirectMetaball());
        var metaball = MetaballRendererTests.GpuSample(out var metaballNode);
        Save(Files[5], Replace(metaball, metaballNode.Id, node => Targeted(node, GpuRenderGraph.IsRenderer)));
        var trail = MaterialParameterFixtures.RibbonGraph("gpu", "TopologyTrail", MaterialParameterFixtures.Pixel(0));
        Save(Files[6], Replace(trail, trail.Nodes.Single(node => TopologyLayer.IsGpuParticleProducer(node.Kind)).Id, node => Targeted(node, kind => kind == RibbonRendererSchema.GpuKind)));
        var pixels = trail.Nodes.Single(node => node.Kind.Value == "ProceduralMaterial").Id;
        var plain = trail with { Nodes = [.. trail.Nodes.Where(node => node.Id != pixels)], Connections = [.. trail.Connections.Where(edge => edge.SourceNodeId != pixels)] };
        Save(Files[7], Replace(plain, plain.Nodes.Single(node => TopologyLayer.IsGpuParticleProducer(node.Kind)).Id, node => Targeted(node, kind => kind == RibbonRendererSchema.GpuKind)));
        Save(Files[8], MaterialMetaball());
        foreach (var file in Files)
            if (new FileInfo(Path.Combine(directory, file)).Length == 0) throw new InvalidOperationException($"{file} was not written.");
    }

    // The default CPU particle: its sprite renderer under the slot, an Engine Material on the renderer's Material pin.
    private static GraphSnapshot EngineSprite()
    {
        var particle = GraphNodeDefinition.All.Single(item => item.Namespace == "LiberaFx" && item.TypeName == "CpuParticle");
        var system = new GraphNodeSnapshot(Guid.NewGuid(), particle.Kind, "Engine Material particles", 400, 80, particle.PortType,
            particle.PortCategory, ChildGraph: CpuParticleSchema.CreateChild(particle.Kind));
        system = Targeted(system, CpuParticleSchema.IsRenderer);
        var input = system.ChildGraph!.Nodes.First(node => CpuParticleSchema.IsRendererInput(node.Kind));
        var definition = GraphNodeDefinition.All.Single(item => item.Namespace == "LiberaFx" && item.TypeName == "EngineMaterial");
        var material = new GraphNodeSnapshot(Guid.NewGuid(), definition.Kind, definition.Name, 0, 300, definition.PortType,
            definition.PortCategory, Parameters: [new("materialSchema", "string", JsonSerializer.SerializeToElement(
                RenderNodeSchema.EncodeMaterials([new(0, EngineMaterialPath, "M_SlotSprite", [])])))]);
        return new([material, system], [new(material.Id, system.Id, CpuParticleSchema.PortId(input.Id), "value")]) { AutoDestroyWhenIdle = false };
    }

    // The DirectMetaball sample with its Direct Draw at (1, 2, 3) (as the other Direct fixtures) and its card under the slot.
    private static GraphSnapshot DirectMetaball()
    {
        var sample = BundledSamples.Open("DirectMetaball");
        var draw = sample.Nodes.Single(node => node.Kind == DirectDrawSchema.Kind);
        var definition = GraphNodeDefinition.All.Single(item => item.Namespace == "LiberaFx" && item.TypeName == "MatrixCompose");
        // Translation (1, 2, 3) in each row's w: the Draw Matrix maps column vectors.
        var matrix = new GraphNodeSnapshot(Guid.NewGuid(), definition.Kind, "Draw at (1, 2, 3)", 80, 80, definition.PortType,
            definition.PortCategory, Parameters:
            [new("row0", "vector4", JsonSerializer.SerializeToElement(new double[] { 1, 0, 0, 1 })),
                new("row1", "vector4", JsonSerializer.SerializeToElement(new double[] { 0, 1, 0, 2 })),
                new("row2", "vector4", JsonSerializer.SerializeToElement(new double[] { 0, 0, 1, 3 }))]);
        var graph = sample with
        {
            Nodes = [matrix, .. sample.Nodes],
            Connections = [.. sample.Connections.Where(edge => edge.TargetNodeId != draw.Id || edge.TargetPortId != "drawMatrix"),
                new(matrix.Id, draw.Id, "drawMatrix", "value")]
        };
        return Replace(graph, draw.Id, node => Targeted(node, CpuParticleSchema.IsRenderer));
    }

    // #489: a slot that adds takes the material's values as they are, whatever its alpha.
    private static GraphSnapshot MaterialMetaball()
    {
        static GraphNodeSnapshot Make(string type)
        {
            var definition = GraphNodeDefinition.All.Single(item => item.Namespace == "LiberaFx" && item.TypeName == type);
            return new(Guid.NewGuid(), definition.Kind, definition.Name, 0, 300, definition.PortType, definition.PortCategory);
        }
        var colour = ProceduralResourceSchema.CreatePixel(1, 0);
        (colour.Values[0], colour.Values[1], colour.Values[2], colour.Values[3]) = (.2f, .2f, 0, .25f);
        var material = ProceduralPixelGraph.WithRecipe(Make("ProceduralMaterial"), new ProceduralRecipe { Blend = "alpha", DoubleSided = false, OutputRegister = 1, Operations = [colour] });
        var input = Make("CpuParticleInputMaterial");
        var graph = DirectMetaball();
        var draw = graph.Nodes.Single(node => node.Kind == DirectDrawSchema.Kind);
        var renderer = draw.ChildGraph!.Nodes.Single(node => CpuParticleSchema.IsRenderer(node.Kind));
        graph = Replace(graph, draw.Id, node => node with { ChildGraph = node.ChildGraph! with
        {
            Nodes = [.. node.ChildGraph.Nodes, input], Connections = [.. node.ChildGraph.Connections, new(input.Id, renderer.Id, "material", "value")]
        } });
        return graph with { Nodes = [.. graph.Nodes, material], Connections = [.. graph.Connections, new(material.Id, draw.Id, CpuParticleSchema.PortId(input.Id), "value")] };
    }

    private static GraphSnapshot Replace(GraphSnapshot graph, Guid id, Func<GraphNodeSnapshot, GraphNodeSnapshot> change) => graph with
    {
        Nodes = graph.Nodes.Select(node => node.Id == id ? change(node) : node).ToArray(),
        AutoDestroyWhenIdle = false
    };

    // The renderers of owner's child graph under the slot (facing: a ribbon faces the camera, seen from the test views).
    private static GraphNodeSnapshot Targeted(GraphNodeSnapshot owner, Func<GraphNodeKind, bool> renderer, bool facing = false) => owner with
    {
        ChildGraph = owner.ChildGraph! with
        {
            Nodes = owner.ChildGraph.Nodes.Select(node => !renderer(node.Kind) ? node : node with
            {
                Parameters = [.. (node.Parameters ?? []).Where(p => p.Id != RenderTargets.ParameterId && (!facing || p.Id != "cameraFacing")),
                    new(RenderTargets.ParameterId, "string", JsonSerializer.SerializeToElement(Slot)),
                    .. facing ? [new NodeParameterSnapshot("cameraFacing", "bool", JsonSerializer.SerializeToElement(true))] : Array.Empty<NodeParameterSnapshot>()]
            }).ToArray()
        }
    };
}
