using LiberaFx.Models.Graph;
using LiberaFx.Converter.Cpu;
using LiberaFx.Services.Samples;

namespace LiberaFx.Tests;

// #254 ribbon LOD fixtures, written by --draw-order-fixtures next to quality-lod.lfxp.
public static partial class DrawOrderTests
{
    /// <summary>
    /// #254 quality-lod-skip-cpu-trail.lfxp and quality-lod-skip-gpu-trail.lfxp: the CpuGlowTrails and GpuGlowTrails
    /// samples' Trail ribbons in red, drawn only closer than 20 m with no LOD transition. Engine tests: while no view is
    /// near, the ribbon's strip / GPU mesh part is not built (its visibility entry is off and its built count stands
    /// still); the first frame a view draws it again shows the whole trail (Trail history kept running).
    /// </summary>
    public const string QualityLodSkipCpuTrailFixture = "quality-lod-skip-cpu-trail.lfxp";
    public const string QualityLodSkipGpuTrailFixture = "quality-lod-skip-gpu-trail.lfxp";

    private static void WriteQualityLodSkipFixtures(string directory)
    {
        foreach (var (trails, file) in new[] { (ParticleSamples.Create("CpuGlowTrails"), QualityLodSkipCpuTrailFixture),
                     (LiberaFx.Tests.TwinFixtures.GpuGlowTrails(), QualityLodSkipGpuTrailFixture) })
        {
            var replaced = 0;
            var graph = LimitedRibbons(trails, ref replaced);
            Require(replaced > 0, $"{file} has a Ribbon renderer.");
            WriteFadeFixture(directory, file, graph, transition: 0);
        }
    }

    private static GraphSnapshot LimitedRibbons(GraphSnapshot graph, ref int replaced)
    {
        var nodes = new List<GraphNodeSnapshot>();
        foreach (var node in graph.Nodes)
        {
            var current = node;
            if (CpuParticleSchema.IsRibbonRenderer(node.Kind) || RibbonRendererSchema.Is(node.Kind))
            {
                current = LimitedRenderer(node.ChildGraph is null ? node with { ChildGraph = RibbonRendererCompiler.DefaultRenderGraph(node) } : node, 0, 0);
                replaced++;
            }
            else if (node.ChildGraph is { } child) current = node with { ChildGraph = LimitedRibbons(child, ref replaced) };
            nodes.Add(current);
        }
        return graph with { Nodes = nodes };
    }
}
