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

        return SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph));
    }

    // #97: a package for one engine (EnginePackageExport); the target engine is written into the package.
    public static byte[] Compile(GraphSnapshot graph, string targetEngine) => SpawnableGroupPackageBinary.Serialize(Build(graph, targetEngine));

    // #215: the package before it is written (its soft Point Set libraries are exported beside it).
    public static SpawnableGroupPackage Build(GraphSnapshot graph, string targetEngine)
    {
        if (graph.ResourceIdentities is not null || ResourceIdentityExport.HasEmbeddedMetadata(graph))
            throw new InvalidDataException(
                "Portable resource identities require explicit resource mapping export; unresolved identities cannot be discarded.");
        return For(SpawnableGroupPackage.Compile(graph), targetEngine);
    }

    public static byte[] Compile(GraphSnapshot graph, ResourceIdentityRenderContext context, string targetEngine) =>
        SpawnableGroupPackageBinary.Serialize(Build(graph, context, targetEngine));

    public static SpawnableGroupPackage Build(GraphSnapshot graph, ResourceIdentityRenderContext context, string targetEngine)
    {
        ArgumentNullException.ThrowIfNull(context);
        return For(SpawnableGroupPackage.Compile(graph, resourceContext: context), targetEngine);
    }

    // #351: an engine with a renderer that says no and none that says yes to Vertex Animations gets no package with one: it would not start there.
    private static SpawnableGroupPackage For(SpawnableGroupPackage package, string targetEngine)
    {
        if (EngineTargets.Find(targetEngine) is { } engine &&
            engine.Renderers!.Select(renderer => renderer.Support("vertexAnimations").Is).ToArray() is var says &&
            says.Contains(EngineFeatureSupport.No) && !says.Contains(EngineFeatureSupport.Yes) && !says.Contains(EngineFeatureSupport.Limited) &&
            package.Templates.Select(template => template.RenderConfiguration).Append(package.RootRenderConfiguration)
                .Any(json => json.AsSpan().IndexOf("\"kind\":\"VertexAnimation\""u8) >= 0))
            throw new InvalidDataException($"{engine.DisplayName} does not draw a Vertex Animation yet. Take it out of the effect, or export for an engine that does.");
        return package with { TargetEngine = targetEngine };
    }

    public static byte[] Compile(GraphSnapshot graph, ResourceIdentityRenderContext context)
    {
        ArgumentNullException.ThrowIfNull(context);
        return SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph, resourceContext: context));
    }
}
