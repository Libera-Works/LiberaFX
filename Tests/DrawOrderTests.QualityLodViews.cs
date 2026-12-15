using LiberaFx.Models.Graph;
using LiberaFx.Services.Compilation;
using LiberaFx.Services.Samples;

namespace LiberaFx.Tests;

// #146/#185 engine fixtures for quality and LOD on the renderers that are not plain sprites (docs/design/quality-lod.md
// §7): ribbons, decals and Render Texture slot layers follow the same band rule in every engine.
public static partial class DrawOrderTests
{
    /// <summary>
    /// quality-lod-views.lfxp: the DecalSoftVisualCheck fixture with its Decal (red tint, effect (−2.5, 0, 0)) and its
    /// HDR ribbon ring (effect (−1.5, 0.5, 10)) drawing only on High and above in band 0 (closer than 20 m to the
    /// owner); the green Marker box draws everywhere. Top-down cameras 5 m and 30 m above show decal and ring only from
    /// 5 m.
    /// </summary>
    public const string QualityLodViewsFixture = "quality-lod-views.lfxp";

    /// <summary>
    /// quality-lod-slot-*.lfxp: the #132 slot fixtures (Direct ribbon, Direct model, GPU model under the Distortion slot)
    /// with every renderer limited to band 0 on High: a slot is not per camera, so they draw into it while any camera is
    /// closer than 20 m and not at all when every camera is farther.
    /// </summary>
    public static readonly string[] QualityLodSlotFixtures =
        ["quality-lod-slot-direct-ribbon.lfxp", "quality-lod-slot-direct-model.lfxp", "quality-lod-slot-gpu-model.lfxp"];

    private const string NearOnly = "[false,false,[0],[0],[0]]";

    private static ScopeLodLevels NearBands()
    {
        var near = new LodTierBands(null, [20]);
        return new(DrawLevels.DefaultHysteresis, [LodTierBands.None, LodTierBands.None, near, near, near]);
    }

    // Every renderer card at any depth below the nodes chosen gets the near-only levels.
    private static GraphSnapshot LimitNear(GraphSnapshot graph, Func<GraphNodeSnapshot, bool> chosen)
    {
        static GraphNodeSnapshot Limit(GraphNodeSnapshot node)
        {
            if (DrawOrder.IsRenderer(node.Kind))
                node = node with
                {
                    Parameters = [.. (node.Parameters ?? []).Where(p => p.Id != DrawLevels.RendererParameterId),
                        new(DrawLevels.RendererParameterId, "string", System.Text.Json.JsonSerializer.SerializeToElement(NearOnly))]
                };
            return node.ChildGraph is null ? node : node with
            {
                ChildGraph = node.ChildGraph with { Nodes = node.ChildGraph.Nodes.Select(Limit).ToArray() }
            };
        }
        return graph with
        {
            Nodes = graph.Nodes.Select(node => chosen(node) ? Limit(node) : node).ToArray(),
            LodLevels = NearBands()
        };
    }

    private static void WriteQualityLodViewFixtures(string directory)
    {
        void Save(string file, GraphSnapshot graph)
        {
            var package = SpawnableGroupPackage.Compile(graph);
            using var render = System.Text.Json.JsonDocument.Parse(package.RootRenderConfiguration);
            Require(render.RootElement.GetProperty(DrawLevelsLowering.Property).GetProperty("entries").GetArrayLength() >= 1,
                $"{file} has a LOD entry.");
            File.WriteAllBytes(Path.Combine(directory, file), SpawnableGroupPackageBinary.Serialize(package));
        }
        var visual = ParticleSamples.DecalSoftVisualCheck();
        Save(QualityLodViewsFixture, LimitNear(visual, node => node.Name is "Decal" or ParticleSamples.VisualCheckHdrRibbonName));
        var slots = RenderTargetLayerFixtures.Graphs();
        foreach (var file in QualityLodSlotFixtures)
            Save(file, LimitNear(slots.Single(item => item.File == file["quality-lod-".Length..]).Graph, _ => true));
    }
}
