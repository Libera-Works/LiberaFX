using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;

namespace LiberaFx.Services.Compilation;

public static class EffectBinary
{
    public const string FileExtension = ".lfxp";

    public static byte[] Compile(GraphSnapshot graph)
    {
        if (graph.ResourceIdentities is not null || ResourceIdentityExport.HasEmbeddedMetadata(graph))
        {
            throw new InvalidDataException(
                "Portable resource identities require explicit resource mapping export; unresolved identities cannot be discarded.");
        }

        return SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph));
    }

    public static byte[] Compile(GraphSnapshot graph, ResourceIdentityRenderContext context)
    {
        ArgumentNullException.ThrowIfNull(context);
        var drafts = ParticleTopology.DescribeDrafts(graph);
        if (drafts.Count > 0 &&
            drafts.All(d => d.Backend == ParticleTopologyBackend.CPU &&
                            d.Settings.Version != ParticleTopology.CurrentVersion) &&
            CpuRibbonAuthoring.EffectExportAvailable &&
            !CpuRibbonAuthoring.ContainsGpu(graph))
        {
            var selection = CpuRibbonAuthoring.Collect(graph);
            return CpuRibbonPackage.CompileEffectDelivery(selection.Projected, context.Resolver, selection.Entries).Package;
        }
        return SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph, resourceContext: context));
    }
}
