using System.Text.Json;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.Preview;
using LiberaFx.Services.Samples;
using LiberaFx.ViewModels.Graph;
using LiberaFx.Views.Gpu;

namespace LiberaFx.Tests;

// #391 engine fixtures for parts that are off in a renderer that could not play them, written by --draw-order-fixtures next to the
// other Feature Level fixtures.
public static partial class DrawOrderTests
{
    /// <summary>
    /// decal-off-{cpu,gpu}-{1,3}.lfxp: one Direct Decal, or a row of GPU decals, alone in its effect; off on Low and at Feature
    /// Level 1. The number is the Feature Level of every renderer of Unity.
    /// decal-off-{cpu,gpu}-low.lfxp: the same for every engine, off on Low only.
    /// decal-off-{cpu,gpu}-never-{engine}.lfxp: Feature Level 1 in every renderer of that engine, where the decal is off on every tier.
    /// fluid-off-unreal-{2d,3d,texture,nested}.lfxp: everything that runs on the GPU is off at Feature Level 1, which every renderer of
    /// Unreal has. A Fluid 2D and a Fluid 3D beside three sprites that stay on; a Fluid 2D whose texture a ribbon shows that stays on; and
    /// fluids that a GPU particle of a group inside reads.
    /// </summary>
    private static void WriteLevelsOffFixtures(string directory)
    {
        var before = TargetRenderers.Current;
        try
        {
            foreach (var (name, graph) in new[] { ("cpu", DecalFixtures.GroundGlow()), ("gpu", WithRendererCards(GpuDecalRowFixture.Create())) })
            {
                var row = DrawLevelsTree.Walk(DrawLevelsTree.Build(graph)).First().Row.Node.Id;
                foreach (var level in new[] { 1, 3 })
                    Write($"decal-off-{name}-{level}.lfxp", "Unity", level, DrawLevelsEdits.SetTierOn(graph, row, 0, false), [row]);
                File.WriteAllBytes(Path.Combine(directory, $"decal-off-{name}-low.lfxp"), SpawnableGroupPackageBinary.Serialize(
                    SpawnableGroupPackage.Compile(RibbonTestGraphs.Direct(DrawLevelsEdits.SetTierOn(graph, row, 0, false)))));
                foreach (var engine in new[] { "Godot", "Unity", "Unreal" }) // Tests/Engines/decal_off.py
                    Write($"decal-off-{name}-never-{engine.ToLowerInvariant()}.lfxp", engine, 1, graph, [row]);
            }
            foreach (var (name, sample) in new[] { ("2d", "FluidFire"), ("3d", "Fluid3DFire") })
            {
                var fluid = ParticleSamples.Create(sample);
                var sprites = ThreeSprites(1.5, "", "");
                WriteGpuOff(name, fluid with { Nodes = [.. fluid.Nodes, .. sprites.Nodes], Connections = [.. fluid.Connections, .. sprites.Connections] });
            }
            WriteGpuOff("texture", FluidOnRibbon());
            WriteGpuOff("nested", LocalFieldTests.Nested(out _));
        }
        finally { TargetRenderers.Current = before; }

        void WriteGpuOff(string name, GraphSnapshot graph) => Write($"fluid-off-unreal-{name}.lfxp", "Unreal", 1, graph,
            [.. DrawLevelsTree.Walk(DrawLevelsTree.Build(graph)).Where(place => place.Row.Kind == DrawLevelsRowKind.Fluid ||
                place.Row.Node.Kind == GpuParticleEditorService.Kind).Select(place => place.Row.Node.Id)]);

        void Write(string file, string engine, int level, GraphSnapshot graph, Guid[] off)
        {
            Require(off.Length > 0, $"{file} has something to switch off.");
            foreach (var row in off) graph = DrawLevelsEdits.SetFeatureLevelOn(graph, row, 1, false);
            TargetRenderers.Current = [.. EngineTargets.Definitions.Single(item => item.Id == engine).Renderers!
                .Select(renderer => new TargetRenderer(engine + "/" + renderer.Id, level))];
            var package = SpawnableGroupPackage.Compile(RibbonTestGraphs.Direct(graph)).For(engine);
            Require(package.UsesFeatureLevels, $"{file} knows its engine's renderers.");
            File.WriteAllBytes(Path.Combine(directory, file), SpawnableGroupPackageBinary.Serialize(package));
        }
    }

    // The GPU Particles as the editor opens them, with a card for each renderer.
    private static GraphSnapshot WithRendererCards(GraphSnapshot graph) => graph with
    {
        Nodes = [.. graph.Nodes.Select(node => node.Kind != GpuParticleEditorService.Kind ? node
            : node with { ChildGraph = GpuRenderGraph.Synchronize(node.ChildGraph, GpuParticleEditorService.ReadState(node), node.Id) })]
    };

    // A ribbon of two points, a metre wide, with the colours of a Fluid 2D.
    private static GraphSnapshot FluidOnRibbon()
    {
        var graph = new GraphWorkspaceViewModel(new());
        var (local, fluid) = LocalFieldTestGraphs.AddFluid(graph);
        var draw = graph.CreateDirectRibbonNode([FadeValue("assetPath", "string", "/Game/LiberaTests/UnusedTexture.UnusedTexture")], out var card);
        var points = graph.CreateNode(new("RibbonPointList"));
        graph.SetParameter(points, "pointData", JsonSerializer.SerializeToElement(
            "[{\"position\":[-1,0,0],\"width\":1,\"color\":[1,1,1,1]},{\"position\":[1,0,0],\"width\":1,\"color\":[1,1,1,1]}]"));
        Require(graph.TryConnectNodes(points, draw, out var error, targetPortId: RibbonRendererSchema.PointsPin(card)), error ?? "The ribbon needs points.");
        GpuParticleEditorService.Apply(local, fluid.Id, [new() { Action = "fluid-consumer-bind", GeneratedConsumer = new(card, "assetPath", "ColorOutput") }],
            requireValid: true);
        return graph.CreateSnapshot() with { AutoDestroyWhenIdle = false };
    }
}
