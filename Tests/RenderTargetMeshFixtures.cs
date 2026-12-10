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
// Every renderer sits under the Distortion slot only, so nothing may reach the scene colour.
public static class RenderTargetMeshFixtures
{
    public const string EngineMaterialPath = "/Game/LiberaTests/M_SlotSprite";
    private const string Slot = "Distortion";

    public static readonly string[] Files =
        ["direct-model-distortion.lfxp", "gpu-model-distortion.lfxp", "direct-ribbon-distortion.lfxp", "cpu-engine-distortion.lfxp"];

    public static void Write(string directory)
    {
        void Save(string file, GraphSnapshot graph) => File.WriteAllBytes(Path.Combine(directory, file),
            LiberaFx.Services.Compilation.SpawnableGroupPackageBinary.Serialize(LiberaFx.Services.Compilation.SpawnableGroupPackage.Compile(graph)));
        var model = DirectDrawTests.Sample(out var modelDraw, "model");
        Save(Files[0], Replace(model, modelDraw.Id, node => Targeted(node, CpuParticleSchema.IsRenderer)));
        var gpu = GpuModelRendererTests.Sample(out var gpuNode);
        Save(Files[1], Replace(gpu, gpuNode.Id, node => Targeted(node, GpuRenderGraph.IsRenderer)));
        var ribbon = DirectDrawTests.Sample(out var ribbonDraw, "ribbon");
        Save(Files[2], Replace(ribbon, ribbonDraw.Id, node => Targeted(node, CpuParticleSchema.IsRibbonRenderer, facing: true)));
        Save(Files[3], EngineSprite());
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
