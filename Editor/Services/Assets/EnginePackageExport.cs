using LiberaFx.Models.Graph;
using LiberaFx.Models.Resources;
using LiberaFx.Converter.Cpu;

namespace LiberaFx.Services.Assets;

// #97 (docs/design/engine-resources.md, "Export"): saving writes one package per target engine,
// Name.<fileSuffix>.lfxp. The binary format is the same for every engine; only the asset references differ, taken
// from the assets recorded for that engine when they were picked (no engine connection needed). Each package names
// its engine, and an engine refuses a package made for another.
public static class EnginePackageExport
{
    public sealed record EnginePackage(EngineDefinition Engine, string FileName, byte[] Bytes)
    {
        // #215/#244: the soft Point Set libraries the package names, in slot order: each its own .lfxpts file next to
        // the package (Library.Output.<engine>.lfxpts), or inside the .lfxbundle (BundleName).
        public IReadOnlyList<LibraryFile> Libraries { get; init; } = [];

        /// <summary>Its scopes that need more than half of the graphics memory of an effect.</summary>
        public IReadOnlyList<Native.GpuScopeMemory> LargeScopes { get; init; } = [];

        // #244: the effect and its soft libraries as one .lfxbundle (Name.<engine>.lfxbundle).
        public string BundleFileName => Path.GetFileNameWithoutExtension(FileName) + EffectBundle.FileExtension;
        public byte[] BundleBytes() => EffectBundle.Write(this);
    }

    public sealed record LibraryFile(string FileName, byte[] Bytes, string BundleName);

    // #215/#244 (shared-libraries.md §5.3): one .lfxpts file per soft Point Set library output of a package, slot order.
    public static IReadOnlyList<LibraryFile> SoftLibraries(SpawnableGroupPackage package, EngineDefinition engine) =>
        package.PointSetLibraries.Where(item => item.Soft).Select(item => new LibraryFile(
            PointSets.PointSetLibrary.SafeFileName(item.Name, "PointSetLibrary") + "." +
                PointSets.PointSetLibrary.SafeFileName(item.Output, "Points") + "." + engine.FileSuffix + PointSets.PointSetLibrary.ContainerExtension,
            PointSets.PointSetLibrary.WriteContainer(item),
            PointSets.PointSetLibrary.EngineFileName(item.Id, item.Name, item.Output))).ToArray();

    public static string FileName(string baseName, EngineDefinition engine) =>
        baseName + "." + engine.FileSuffix + EffectBinary.FileExtension;

    // A saved file name with any engine suffix removed: "Fire.unity.lfxp" → "Fire".
    public static string BaseName(string fileName)
    {
        var name = Path.GetFileNameWithoutExtension(fileName);
        foreach (var engine in EngineTargets.Definitions)
            if (name.EndsWith("." + engine.FileSuffix, StringComparison.OrdinalIgnoreCase))
                return name[..^(engine.FileSuffix.Length + 1)];
        return name;
    }

    // connectedProject: the project a connected engine reports, preferred when the document holds assets for
    // more than one project of that engine.
    public static IReadOnlyList<EnginePackage> Compile(GraphSnapshot graph, string baseName,
        Func<string, EngineProjectIdentity?>? connectedProject = null)
    {
        ArgumentNullException.ThrowIfNull(graph);
        ArgumentException.ThrowIfNullOrWhiteSpace(baseName);
        return EngineTargets.Effective(graph).Select(id =>
        {
            var engine = EngineTargets.Require(id);
            SpawnableGroupPackage package;
            try { package = BuildFor(graph, engine, connectedProject?.Invoke(id)); }
            catch (InvalidDataException error) when (error.InnerException is Native.GpuMemoryException)
            {
                var large = (Native.GpuMemoryException)error.InnerException;
                throw new Native.GpuMemoryException(large.Scope with { Effect = baseName }, large.Detail);
            }
            var bytes = SpawnableGroupPackageBinary.Serialize(package);
            Native.PackageLoadCheck.Require(bytes, baseName, engine.DisplayName);
            return new EnginePackage(engine, FileName(baseName, engine), bytes)
            {
                Libraries = SoftLibraries(package, engine),
                LargeScopes = Native.GpuMemoryCheck.Require(bytes, package, baseName)
            };
        }).ToArray();
    }

    public static byte[] CompileFor(GraphSnapshot graph, EngineDefinition engine, EngineProjectIdentity? preferred = null) =>
        SpawnableGroupPackageBinary.Serialize(BuildFor(graph, engine, preferred));

    public static SpawnableGroupPackage BuildFor(GraphSnapshot graph, EngineDefinition engine, EngineProjectIdentity? preferred = null)
    {
        var document = ResourceIdentityExport.MergeEmbedded(graph, graph.ResourceIdentities ?? Empty);
        if (document.Uses.Count == 0 && document.ParameterUses.Count == 0)
            return EffectBinary.Build(graph with { ResourceIdentities = null }, engine.Id);
        var projects = document.ResourceBindings.Select(item => item.Project).Where(item => item.Engine == engine.Id).Distinct().ToArray();
        var project = projects.Length switch
        {
            0 => throw new InvalidDataException(
                $"{engine.DisplayName}: no assets are set for this engine. Pick them in the inspector, or turn {engine.DisplayName} off in Target engines."),
            1 => projects[0],
            _ => preferred is { } item && projects.Contains(item) ? item : throw new InvalidDataException(
                $"{engine.DisplayName}: assets are set for several {engine.DisplayName} projects; connect the one to export for.")
        };
        var (wiredGraph, wiredDocument) = EngineTextureWiring.Apply(graph, document);
        graph = wiredGraph;
        document = wiredDocument!;
        ResourceIdentityExport.ValidateScopedResourceNodes(graph, document, allowEffectResourceNodes: true);
        var resolver = new ResourceIdentityResolver(document, project, new StoredProbe(document, project));
        var nodes = ResourceIdentityExport.ScopedNodes(graph);
        foreach (var use in document.Uses)
        {
            var kind = document.Resources.Single(item => item.Id == use.ResourceId).Kind;
            if (resolver.ResolveResource(use.ResourceId, kind).Status != ResourceResolutionStatus.Resolved)
                throw new InvalidDataException($"{engine.DisplayName}: no asset is set for {Describe(nodes, use.InstancePath, use.NodeId)} " +
                    $"({use.Location}). Pick it in the inspector while {engine.DisplayName} is connected.");
        }
        foreach (var use in document.ParameterUses)
        {
            var parameter = document.Resources.Single(item => item.Id == use.ResourceId).Parameters!.Single(item => item.Id == use.ParameterId);
            if (resolver.ResolveParameter(use.ResourceId, use.ParameterId, parameter.Kind).Status != ResourceResolutionStatus.Resolved)
                throw new InvalidDataException($"{engine.DisplayName}: material parameter {use.PinId} of " +
                    $"{Describe(nodes, use.InstancePath, use.NodeId)} has no {engine.DisplayName} binding.");
        }
        return EffectBinary.Build(graph, new ResourceIdentityRenderContext(resolver, graph: graph), engine.Id);
    }

    // Live preview on one engine: the assets recorded for it (any project of that engine, the connected one first);
    // a slot with nothing recorded for the engine keeps its graph value, so previews work while assets are set.
    public static ResourceIdentityRenderContext PreviewContext(GraphSnapshot graph, string engine, EngineProjectIdentity? connected)
    {
        var document = ResourceIdentityExport.MergeEmbedded(graph, graph.ResourceIdentities ?? Empty);
        var projects = document.ResourceBindings.Select(item => item.Project).Where(item => item.Engine == engine).Distinct().ToArray();
        var project = connected is { } item && item.Engine == engine && projects.Contains(item) ? item
            : projects.Length > 0 ? projects[0] : new EngineProjectIdentity(engine, NoProject);
        (graph, var wired) = EngineTextureWiring.Apply(graph, document);
        document = wired!;
        var probe = new StoredProbe(document, project);
        var full = new ResourceIdentityResolver(document, project, probe);
        var uses = document.Uses.Where(use => full.ResolveResource(use.ResourceId,
            document.Resources.Single(resource => resource.Id == use.ResourceId).Kind).Status == ResourceResolutionStatus.Resolved).ToArray();
        // A parameter goes with its material: when that has nothing recorded for the engine, neither has the parameter. Every other one
        // stays, also one that does not resolve or names another material than its slot, so that the compiler reports it.
        bool Of(ResourceUse item, ParameterUse use) => item.NodeId == use.NodeId && ResourceIdentityScope.Equal(item.InstancePath, use.InstancePath);
        var parameterUses = document.ParameterUses.Where(use =>
            uses.Any(item => Of(item, use) && item.Location.StartsWith("material:", StringComparison.Ordinal)) &&
            (uses.Any(item => Of(item, use) && item.ResourceId == use.ResourceId) ||
             !document.Uses.Any(item => Of(item, use) && item.ResourceId == use.ResourceId))).ToArray();
        var kept = document with { Uses = uses, ParameterUses = parameterUses };
        return new ResourceIdentityRenderContext(new ResourceIdentityResolver(kept, project, new StoredProbe(kept, project)), graph: graph);
    }

    private static readonly ResourceIdentityDocument Empty = new(1, [], [], [], [], []);
    // Stands in for an engine with nothing recorded: no binding names it, so every slot keeps its value.
    private static readonly Guid NoProject = Guid.Parse("4c696265-7261-4000-8000-000000000097");

    private static string Describe(Dictionary<(string Scope, Guid NodeId), GraphNodeSnapshot> nodes, IReadOnlyList<Guid>? path, Guid id) =>
        nodes.TryGetValue((ResourceIdentityScope.Key(path), id), out var node) ? $"'{node.Name}'" : id.ToString("D");

    // Bindings were checked against the engine when they were picked; the export trusts the recorded kinds.
    internal sealed class StoredProbe(ResourceIdentityDocument document, EngineProjectIdentity project) : IResourceBindingProbe
    {
        public bool IsOnline(EngineProjectIdentity selected) => selected == project;

        public ResourceProbeResult QueryResource(EngineProjectIdentity selected, OpaqueBinding binding) =>
            document.ResourceBindings.FirstOrDefault(item => item.Project == selected && item.Binding == binding) is { } found
                ? new(ResourceResolutionStatus.Resolved, found.Kind) : new(ResourceResolutionStatus.Missing);

        // #145: a parameter is the material's: another material with a same-named parameter must not answer.
        public ResourceProbeResult QueryParameter(EngineProjectIdentity selected, OpaqueBinding material, OpaqueBinding binding) =>
            document.ParameterBindings.FirstOrDefault(item => item.Project == selected && item.Binding == binding &&
                document.ResourceBindings.Any(resource => resource.Project == selected &&
                    resource.ResourceId == item.ResourceId && resource.Binding == material)) is { } found
                ? new(ResourceResolutionStatus.Resolved, found.Kind) : new(ResourceResolutionStatus.Missing);
    }
}
