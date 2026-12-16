using LiberaFx.Models.Graph;
using LiberaFx.Services.Compilation;
using LiberaFx.Services.Gpu;
using LiberaFx.Views.Gpu;
using LiberaFx.Services.Samples;

namespace LiberaFx.Tests;

// #258 ribbon LOD Fade fixtures (quality-lod.md §8.2.8), written by --draw-order-fixtures next to quality-lod-fade.lfxp.
public static partial class DrawOrderTests
{
    /// <summary>
    /// #258 quality-lod-fade-ribbon.lfxp: the Direct Draw's camera-facing list ribbon (DirectDrawTests.Sample "ribbon") whose
    /// Ribbon renderer reads LOD Fade: colour (1, −direction, 0), width 1 m, drawn only closer than 20 m with a 10 s LOD
    /// transition. Red while no window runs, yellow while it fades out (as quality-lod-fade.lfxp). Engine two-view tests.
    /// </summary>
    public const string QualityLodFadeRibbonFixture = "quality-lod-fade-ribbon.lfxp";

    /// <summary>#258 quality-lod-fade-chain-ribbon.lfxp: the same LOD Fade colour on the CpuRibbonFaceCamera sample (a CPU
    /// Particle drawn as a Chain ribbon: a particle topology). Native adapter test.</summary>
    public const string QualityLodFadeChainRibbonFixture = "quality-lod-fade-chain-ribbon.lfxp";

    /// <summary>
    /// #258 quality-lod-fade-gpu-ribbon.lfxp: the GpuGlowTrails sample's GPU ribbons with the same LOD Fade colour.
    /// </summary>
    public const string QualityLodFadeGpuRibbonFixture = "quality-lod-fade-gpu-ribbon.lfxp";

    /// <summary>
    /// #258 quality-lod-fade-gpu-decal.lfxp: the GpuDecalSplats sample's GPU Decal Renderer with the same LOD Fade colour
    /// (its own decal size): Godot projects one decal set per group of cameras (read back per group).
    /// </summary>
    public const string QualityLodFadeGpuDecalFixture = "quality-lod-fade-gpu-decal.lfxp";

    private static void WriteQualityLodFadeGpuDecalFixture(string directory)
    {
        var graph = ParticleSamples.Create(ParticleSamples.GpuDecalSplats);
        var replaced = 0;
        graph = graph with
        {
            Nodes = [.. graph.Nodes.Select(node =>
            {
                if (node.Kind.Value != "GpuParticle") return node;
                var gpu = node with { ChildGraph = GpuRenderGraph.Synchronize(node.ChildGraph, GpuParticleEditorService.ReadState(node)!, node.Id) };
                return gpu with
                {
                    ChildGraph = gpu.ChildGraph! with
                    {
                        Nodes = gpu.ChildGraph.Nodes.Select(child =>
                        {
                            if (!GpuRenderGraph.IsRenderer(child.Kind)) return child;
                            replaced++;
                            return FadeColorRenderer(child, setSize: false);
                        }).ToArray()
                    }
                };
            })]
        };
        Require(replaced == 1, $"{QualityLodFadeGpuDecalFixture} has one GPU Decal Renderer.");
        WriteFadeFixture(directory, QualityLodFadeGpuDecalFixture, graph);
    }

    /// <summary>
    /// #254/#258 quality-lod-skip-cpu-trail.lfxp and quality-lod-skip-gpu-trail.lfxp: the CpuGlowTrails and GpuGlowTrails
    /// samples' Trail ribbons in red, drawn only closer than 20 m with no LOD transition. Engine tests: while no view is
    /// near, the ribbon's strip / GPU mesh part is not built (its visibility entry is off and its built count stands
    /// still); the first frame a view draws it again shows the whole trail (Trail history kept running).
    /// </summary>
    public const string QualityLodSkipCpuTrailFixture = "quality-lod-skip-cpu-trail.lfxp";
    public const string QualityLodSkipGpuTrailFixture = "quality-lod-skip-gpu-trail.lfxp";

    private static void WriteQualityLodSkipFixtures(string directory)
    {
        foreach (var (sample, file) in new[] { ("CpuGlowTrails", QualityLodSkipCpuTrailFixture), ("GpuGlowTrails", QualityLodSkipGpuTrailFixture) })
        {
            var replaced = 0;
            var graph = FadeRibbons(ParticleSamples.Create(sample), ref replaced);
            Require(replaced > 0, $"{file} has a Ribbon renderer.");
            WriteFadeFixture(directory, file, graph, transition: 0);
        }
    }

    private static GraphSnapshot FadeRibbons(GraphSnapshot graph, ref int replaced)
    {
        var nodes = new List<GraphNodeSnapshot>();
        foreach (var node in graph.Nodes)
        {
            var current = node;
            if (CpuParticleSchema.IsRibbonRenderer(node.Kind) || RibbonRendererSchema.Is(node.Kind))
            {
                current = FadeColorRenderer(node.ChildGraph is null ? node with { ChildGraph = RibbonRendererCompiler.DefaultRenderGraph(node) } : node);
                replaced++;
            }
            else if (node.ChildGraph is { } child) current = node with { ChildGraph = FadeRibbons(child, ref replaced) };
            nodes.Add(current);
        }
        return graph with { Nodes = nodes };
    }

    private static void WriteQualityLodFadeRibbonFixtures(string directory)
    {
        var direct = DirectDrawTests.Sample(out _, "ribbon");
        direct = direct with { Nodes = direct.Nodes.Select(node => node.ChildGraph is null ? node : node with
        {
            ChildGraph = node.ChildGraph with
            {
                Nodes = node.ChildGraph.Nodes.Select(child => !RibbonRendererSchema.Is(child.Kind) ? child : child with
                {
                    Parameters = [.. (child.Parameters ?? []).Where(p => p.Id != "cameraFacing"),
                        new("cameraFacing", "bool", System.Text.Json.JsonSerializer.SerializeToElement(true))]
                }).ToArray()
            }
        }).ToArray() };
        foreach (var (graph0, file) in new[] { (direct, QualityLodFadeRibbonFixture),
                     (ParticleSamples.Create("CpuRibbonFaceCamera"), QualityLodFadeChainRibbonFixture),
                     (ParticleSamples.Create("GpuGlowTrails"), QualityLodFadeGpuRibbonFixture) })
        {
            var replaced = 0;
            var graph = FadeRibbons(graph0, ref replaced);
            Require(replaced > 0, $"{file} has a Ribbon renderer.");
            WriteFadeFixture(directory, file, graph);
        }
    }
}
