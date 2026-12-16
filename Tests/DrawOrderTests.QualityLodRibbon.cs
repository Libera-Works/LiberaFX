using LiberaFx.Models.Graph;
using LiberaFx.Services.Compilation;
using LiberaFx.Services.Samples;

namespace LiberaFx.Tests;

// #258 ribbon LOD Fade fixtures (quality-lod.md §8.2.8), written by --draw-order-fixtures next to quality-lod-fade.lfxp.
public static partial class DrawOrderTests
{
    /// <summary>
    /// #258 quality-lod-fade-ribbon.lfxp: the CpuRibbonFaceCamera sample (a CPU Particle drawn as a Chain ribbon) whose
    /// Ribbon renderer reads LOD Fade: colour (1, −direction, 0), width 1 m, drawn only closer than 20 m with a 10 s LOD
    /// transition. Red while no window runs, yellow while it fades out (as quality-lod-fade.lfxp).
    /// </summary>
    public const string QualityLodFadeRibbonFixture = "quality-lod-fade-ribbon.lfxp";

    /// <summary>
    /// #258 quality-lod-fade-gpu-ribbon.lfxp: the GpuGlowTrails sample's GPU ribbons with the same LOD Fade colour.
    /// </summary>
    public const string QualityLodFadeGpuRibbonFixture = "quality-lod-fade-gpu-ribbon.lfxp";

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
        foreach (var (sample, file) in new[] { ("CpuRibbonFaceCamera", QualityLodFadeRibbonFixture), ("GpuGlowTrails", QualityLodFadeGpuRibbonFixture) })
        {
            var replaced = 0;
            var graph = FadeRibbons(ParticleSamples.Create(sample), ref replaced);
            Require(replaced > 0, $"{file}: {sample} has a Ribbon renderer.");
            WriteFadeFixture(directory, file, graph);
        }
    }
}
