using System.Text;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Gpu;
using LiberaFx.Views.Gpu;

namespace LiberaFx.Tests;

// #391 engine fixtures for rows that are off at a Feature Level (docs/design/target-renderers.md §12), written by
// --draw-order-fixtures next to the quality and LOD fixtures.
public static partial class DrawOrderTests
{
    /// <summary>
    /// feature-levels-{engine}-{level}.lfxp: every renderer of the engine has that Feature Level, so the picture does not depend on
    /// the renderer that the check runs in. Around the owner: red "All"; green, 1.5 m above, off at 1; blue off at 3; and in the
    /// middle a GPU Particle, magenta by a Procedural Material that nothing else uses, off at 1. Level 1 shows red and blue, level 3
    /// red, green and magenta. feature-levels-unity.lfxp has "builtin" at 1 and "urp" at 3, for a pipeline that changes;
    /// feature-levels-unreal.lfxp has "mobile" at 1 and the others at 3, for the editor's preview of it.
    /// </summary>
    private static void WriteFeatureLevelFixtures(string directory)
    {
        var graph = ThreeSprites(1.5, "", "");
        var definition = GraphNodeDefinition.Find(GpuParticleEditorService.Kind)!;
        var gpu = RenderGraphSchema.WithDefault(new GraphNodeSnapshot(Guid.NewGuid(), definition.Kind, "Magenta", 80, 80,
            definition.PortType, definition.PortCategory));
        var child = GpuRenderGraph.Synchronize(gpu.ChildGraph, GpuParticleEditorService.ReadState(gpu), gpu.Id);
        var (pinned, pin) = GpuRenderGraph.RendererPin(gpu with
        {
            ChildGraph = child with
            {
                Nodes = [.. child.Nodes.Select(node => !GpuRenderGraph.IsRenderer(node.Kind) ? node : LimitedRenderer(node, 1, 1) is var renderer
                    ? renderer with { Parameters = Set(renderer.Parameters, DrawLevels.RendererParameterId, "string", "") } : node)]
            }
        });
        var pixels = ProceduralPixelGraph.WithRecipe(MakeFadeNode("ProceduralMaterial"), FadeRecipe() with
        {
            OutputChannels = [new() { Constant = 1 }, new() { Constant = 0 }, new() { Constant = 1 }, new() { Constant = 1 }]
        });
        graph = graph with { Nodes = [.. graph.Nodes, pixels, pinned], Connections = [.. graph.Connections, new(pixels.Id, pinned.Id, pin, "value")] };
        foreach (var (name, level) in new[] { ("High", 1), ("Near", 3), ("Magenta", 1) })
            graph = DrawLevelsEdits.SetFeatureLevelOn(graph, graph.Nodes.Single(node => node.Name == name).Id, level, false);

        var before = TargetRenderers.Current;
        try
        {
            foreach (var engine in EngineTargets.Definitions.Where(engine => engine.Renderers is { Count: > 0 }))
                foreach (var level in new[] { 1, 3 })
                {
                    TargetRenderers.Current = [.. engine.Renderers!.Select(renderer => new TargetRenderer(engine.Id + "/" + renderer.Id, level))];
                    Write($"feature-levels-{engine.Id.ToLowerInvariant()}-{level}.lfxp", engine.Id);
                }
            TargetRenderers.Current = [new("Unity/builtin", 1)];
            Write("feature-levels-unity.lfxp", "Unity");
            TargetRenderers.Current = [new("Unreal/mobile", 1)];
            Write("feature-levels-unreal.lfxp", "Unreal");
            WriteRendererChecks(directory);
        }
        finally { TargetRenderers.Current = before; }
        // needs-{name}.lfxp: one effect for each thing that a quality level can lack.
        foreach (var (name, need) in new[] { ("soft", "depthFade"), ("decal", "decals"), ("screen", "postProcess"), ("target", "renderTargets"), ("plain", "") })
            File.WriteAllBytes(Path.Combine(directory, $"needs-{name}.lfxp"), SpawnableGroupPackageBinary.Serialize(
                SpawnableGroupPackage.Compile(PackageNeedsTests.SampleWith(need)).For("Unity")));

        void Write(string file, string engine)
        {
            var package = SpawnableGroupPackage.Compile(RibbonTestGraphs.Direct(graph)).For(engine);
            var render = Encoding.UTF8.GetString(package.RootRenderConfiguration);
            Require(package.UsesFeatureLevels && render.Contains("\"featureLevels\":{", StringComparison.Ordinal) &&
                render.Contains("\"proceduralResources\":", StringComparison.Ordinal), $"{file} knows its engine's renderers.");
            File.WriteAllBytes(Path.Combine(directory, file), SpawnableGroupPackageBinary.Serialize(package));
        }
    }

    // For Unreal's import check: renderer-check-material.lfxp has a material of the test's own and is checked for Forward and Mobile,
    // -deferred only for Deferred; renderer-check-decal.lfxp has a decal.
    private static void WriteRendererChecks(string directory)
    {
        const string path = "/Game/LiberaRendererCheck/M_Shield.M_Shield";
        var material = MakeFadeNode("EngineMaterial", FadeValue("materialSchema", "string",
            RenderNodeSchema.EncodeMaterials([new LiberaFx.Services.Assets.EngineMaterial(0, path, "M_Shield", [])])));
        var draw = Node(DirectDrawSchema.Kind, CpuParticleSchema.CreateChild(DirectDrawSchema.Kind));
        var graph = new GraphSnapshot([material, draw], [new(material.Id, draw.Id, MaterialPin(draw, DrawOrder.IsRenderer), "value")]);
        TargetRenderers.Current = [new("Unreal/forward", 3), new("Unreal/mobile", 1)];
        Write("material", graph);
        TargetRenderers.Current = [new("Unreal/deferred", 3)];
        Write("material-deferred", graph);
        Write("decal", PackageNeedsTests.SampleWith("decals"));

        void Write(string name, GraphSnapshot effect)
        {
            var package = SpawnableGroupPackage.Compile(RibbonTestGraphs.Direct(effect)).For("Unreal");
            var ids = string.Join(",", TargetRenderers.Current.Select(renderer => $"\"{renderer.Id["Unreal/".Length..]}\""));
            Require(Encoding.UTF8.GetString(package.RootRenderConfiguration).Contains($"\"checkedRenderers\":[{ids}]", StringComparison.Ordinal), $"{name} knows which renderers were checked.");
            File.WriteAllBytes(Path.Combine(directory, $"renderer-check-{name}.lfxp"), SpawnableGroupPackageBinary.Serialize(package));
        }
    }
}
