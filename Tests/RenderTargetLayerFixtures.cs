using System.Text.Json;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Compilation;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.Settings;
using LiberaFx.Views.Graph;

namespace LiberaFx.Tests;

// #132 (docs/design/post-process.md §5 R4): renderers other than Procedural / default-material sprites under the
// Distortion slot, for the engines' slot checks (Godot draws them through a layer view per camera and slot). The
// model and engine material paths are bound by the engine test (a cube mesh, an unshaded material).
public static class RenderTargetLayerFixtures
{
    private const string Slot = "Distortion";
    public const string EngineMaterialPath = "/Game/Materials/M_SlotLayer";

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }

    private static GraphNodeSnapshot Targeted(GraphNodeSnapshot node) => node with
    {
        Parameters = [.. (node.Parameters ?? []).Where(p => p.Id != RenderTargets.ParameterId),
            new(RenderTargets.ParameterId, "string", JsonSerializer.SerializeToElement(Slot))]
    };

    private static GraphSnapshot TargetChild(GraphSnapshot graph, Guid owner, Func<GraphNodeSnapshot, bool> renderer) => graph with
    {
        Nodes = graph.Nodes.Select(node => node.Id != owner || node.ChildGraph is null ? node : node with
        {
            ChildGraph = node.ChildGraph with
            {
                Nodes = node.ChildGraph.Nodes.Select(child => renderer(child) ? Targeted(child) : child).ToArray()
            }
        }).ToArray()
    };

    private static bool CpuRenderer(GraphNodeSnapshot node) =>
        CpuParticleSchema.IsRenderer(node.Kind) || CpuParticleSchema.IsRibbonRenderer(node.Kind);

    /// <summary>
    /// Writes slot-direct-model.lfxp (Direct Model Renderer, cube at (1, 2, 3)), slot-direct-ribbon.lfxp (Direct
    /// Ribbon Renderer), slot-gpu-model.lfxp (GPU Model Renderer, cube), slot-engine-material.lfxp (CPU Sprite
    /// Renderer with the Engine Material /Game/Materials/M_SlotLayer), every renderer under the Distortion slot.
    /// Metaball cards under the slot are in RenderTargetMeshFixtures (direct- and gpu-metaball-distortion.lfxp).
    /// </summary>
    public static void Write(string directory)
    {
        foreach (var (file, graph) in Graphs())
        {
            var path = Path.Combine(directory, file);
            File.WriteAllBytes(path, SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph)));
            Require(new FileInfo(path).Length > 0, $"{file} was written.");
        }
    }

    /// <summary>The fixtures <see cref="Write"/> compiles, by file name (#146/#185 limits them by LOD too).</summary>
    public static IReadOnlyList<(string File, GraphSnapshot Graph)> Graphs()
    {
        var graphs = new List<(string, GraphSnapshot)>();
        void Save(string file, GraphSnapshot graph) => graphs.Add((file, graph));
        var model = DirectDrawTests.Sample(out var modelDraw, "model");
        Save("slot-direct-model.lfxp", TargetChild(model, modelDraw.Id, CpuRenderer) with { AutoDestroyWhenIdle = false });
        var ribbon = DirectDrawTests.Sample(out var ribbonDraw, "ribbon");
        // Camera-facing, so a camera on the z axis sees the strip.
        ribbon = TargetChild(ribbon, ribbonDraw.Id, CpuRenderer);
        ribbon = ribbon with
        {
            Nodes = ribbon.Nodes.Select(node => node.Id != ribbonDraw.Id ? node : node with
            {
                ChildGraph = node.ChildGraph! with
                {
                    Nodes = node.ChildGraph.Nodes.Select(child => !CpuParticleSchema.IsRibbonRenderer(child.Kind) ? child : child with
                    {
                        Parameters = [.. (child.Parameters ?? []).Where(p => p.Id != "cameraFacing"),
                            new("cameraFacing", "bool", JsonSerializer.SerializeToElement(true))]
                    }).ToArray()
                }
            }).ToArray()
        };
        Save("slot-direct-ribbon.lfxp", ribbon with { AutoDestroyWhenIdle = false });
        var gpu = GpuModelRendererTests.Sample(out var gpuNode);
        Save("slot-gpu-model.lfxp", TargetChild(gpu, gpuNode.Id, node => GpuRenderGraph.IsRenderer(node.Kind)));
        Save("slot-engine-material.lfxp", EngineMaterialSample());
        return graphs;
    }

    // The default CPU particle with its sprite renderer under the slot and an Engine Material on its Material pin.
    private static GraphSnapshot EngineMaterialSample()
    {
        var particle = GraphNodeDefinition.All.Single(item => item.Namespace == "LiberaFx" && item.TypeName == "CpuParticle");
        var child = CpuParticleSchema.CreateChild(particle.Kind);
        child = child with { Nodes = child.Nodes.Select(node => CpuRenderer(node) ? Targeted(node) : node).ToArray() };
        var system = new GraphNodeSnapshot(Guid.NewGuid(), particle.Kind, "Slot layer particles", 400, 80, particle.PortType,
            particle.PortCategory, ChildGraph: child);
        var input = child.Nodes.First(node => CpuParticleSchema.IsRendererInput(node.Kind));
        var materialDefinition = GraphNodeDefinition.All.Single(item => item.Namespace == "LiberaFx" && item.TypeName == "EngineMaterial");
        var material = new GraphNodeSnapshot(Guid.NewGuid(), materialDefinition.Kind, materialDefinition.Name, 0, 300,
            materialDefinition.PortType, materialDefinition.PortCategory, Parameters:
            [new("materialSchema", "string", JsonSerializer.SerializeToElement(
                RenderNodeSchema.EncodeMaterials([new(0, EngineMaterialPath, "M_SlotLayer", [])])))]);
        return new([material, system], [new(material.Id, system.Id, CpuParticleSchema.PortId(input.Id), "value")])
        {
            AutoDestroyWhenIdle = false
        };
    }
}
