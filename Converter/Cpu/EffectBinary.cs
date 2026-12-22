using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;

namespace LiberaFx.Converter.Cpu;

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

        return SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackageBinary.RequireGlobalsReadable(SpawnableGroupPackage.Compile(graph)));
    }

    // #97: a package for one engine (EnginePackageExport); the target engine is written into the package.
    public static byte[] Compile(GraphSnapshot graph, string targetEngine) => SpawnableGroupPackageBinary.Serialize(Build(graph, targetEngine));

    // #215: the package before it is written (its soft Point Set libraries are exported beside it).
    public static SpawnableGroupPackage Build(GraphSnapshot graph, string targetEngine)
    {
        if (graph.ResourceIdentities is not null || ResourceIdentityExport.HasEmbeddedMetadata(graph))
            throw new InvalidDataException(
                "Portable resource identities require explicit resource mapping export; unresolved identities cannot be discarded.");
        return SpawnableGroupPackageBinary.RequireGlobalsReadable(SpawnableGroupPackage.Compile(graph)) with { TargetEngine = targetEngine };
    }

    public static byte[] Compile(GraphSnapshot graph, ResourceIdentityRenderContext context, string targetEngine) =>
        SpawnableGroupPackageBinary.Serialize(Build(graph, context, targetEngine));

    public static SpawnableGroupPackage Build(GraphSnapshot graph, ResourceIdentityRenderContext context, string targetEngine)
    {
        ArgumentNullException.ThrowIfNull(context);
        return SpawnableGroupPackageBinary.RequireGlobalsReadable(SpawnableGroupPackage.Compile(graph, resourceContext: context)) with { TargetEngine = targetEngine };
    }

    public static byte[] Compile(GraphSnapshot graph, ResourceIdentityRenderContext context)
    {
        ArgumentNullException.ThrowIfNull(context);
        return SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackageBinary.RequireGlobalsReadable(SpawnableGroupPackage.Compile(graph, resourceContext: context)));
    }
}
