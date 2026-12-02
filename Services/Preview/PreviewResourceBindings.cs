using LiberaFx.Models.Graph;
using LiberaFx.Models.Resources;
using LiberaFx.Services.Compilation;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Gpu;

namespace LiberaFx.Services.Preview;

internal static class PreviewResourceBindings
{
    public static bool HasMappings(GraphSnapshot graph) =>
        graph.ResourceIdentities is { } document && (document.Uses.Count > 0 || document.ParameterUses.Count > 0) ||
        ResourceIdentityExport.HasEmbeddedMetadata(graph);

    internal static async Task<EngineProjectIdentity> ResolveGpuDiagnosticProjectAsync(
        PreviewAssetStore assets, Guid peer, CancellationToken cancellation)
    {
        if (!assets.Supports(peer, "resourceIdentity"))
            throw new InvalidDataException("A resource-identity capable Unreal peer is required.");
        using var timeout = CancellationTokenSource.CreateLinkedTokenSource(cancellation);
        timeout.CancelAfter(TimeSpan.FromSeconds(20));
        try
        {
            var state = await assets.EngineProjectAsync(peer, cancellation: timeout.Token);
            if (state.ProjectState != "Ready" || state.Project is not { Engine: "Unreal" } project)
                throw new InvalidDataException("A ready Unreal project identity is required.");
            return project;
        }
        catch (OperationCanceledException) when (!cancellation.IsCancellationRequested)
        {
            throw new InvalidDataException("Live project identity resolution timed out.");
        }
    }

    internal static async Task<ResourceIdentityResolver> ResolveCpuRibbonDiagnosticAsync(
        GraphSnapshot graph, Guid materialNodeId, PreviewAssetStore assets, Guid peer, CancellationToken cancellation,
        string engine = "Unreal")
    {
        var bindingFormat = engine switch
        {
            "Unreal" => "unreal.object-path",
            "Unity" => "unity.asset-guid-local-id.v1",
            "Godot" => "godot.res-path.v1",
            _ => throw new InvalidDataException("Unsupported CPU color diagnostic engine.")
        };
        var document = graph.ResourceIdentities
            ?? throw new InvalidDataException("A registered material mapping is required.");
        ResourceIdentityStore.Validate(document);
        if (ResourceIdentityExport.HasEmbeddedMetadata(graph) || document.ParameterUses.Count != 0 ||
            document.Uses.Count != 1 || document.Uses[0].NodeId != materialNodeId ||
            document.Uses[0].Location != "material:0" ||
            !ResourceIdentityScope.Equal(document.Uses[0].InstancePath, null) ||
            !assets.Supports(peer, "resourceIdentity"))
            throw new InvalidDataException($"The Ribbon export requires one root material mapping and a compatible {engine} peer.");
        using var timeout = CancellationTokenSource.CreateLinkedTokenSource(cancellation);
        timeout.CancelAfter(TimeSpan.FromSeconds(20));
        try
        {
            var state = await assets.EngineProjectAsync(peer, cancellation: timeout.Token);
            if (state.ProjectState != "Ready" || state.Project is not { } project || project.Engine != engine)
                throw new InvalidDataException($"A ready {engine} project identity is required.");
            var mapping = document.ResourceBindings.SingleOrDefault(item =>
                item.Project == project && item.ResourceId == document.Uses[0].ResourceId &&
                item.Kind == "material" && item.Binding.Format == bindingFormat)
                ?? throw new InvalidDataException($"The {engine} material provenance binding is not registered for this project.");
            var result = await assets.ProbeResourceAsync(peer, project, mapping.Binding, timeout.Token);
            var latest = await assets.EngineProjectAsync(peer, cancellation: timeout.Token);
            if (latest.ProjectState != "Ready" || latest.Project != project)
                throw new InvalidDataException($"The {engine} project changed during material resolution.");
            var resolver = new ResourceIdentityResolver(document, project, new LiveProbe(project,
                new() { [mapping.Binding] = result }, new()));
            RequireResolved(resolver.ResolveResource(document.Uses[0].ResourceId, "material"), "material:0");
            return resolver;
        }
        catch (OperationCanceledException) when (!cancellation.IsCancellationRequested)
        {
            throw new InvalidDataException("Live resource binding resolution timed out.");
        }
    }

    internal static async Task<ResourceIdentityResolver> ResolveCpuRibbonChildMaterialAsync(
        GraphSnapshot graph, IReadOnlyList<Guid> instancePath, Guid materialNodeId,
        PreviewAssetStore assets, Guid peer, CancellationToken cancellation)
    {
        var document = graph.ResourceIdentities
            ?? throw new InvalidDataException("A registered Spawnable material mapping is required.");
        ResourceIdentityStore.Validate(document);
        if (instancePath.Count == 0 || instancePath.Any(id => id == Guid.Empty) || materialNodeId == Guid.Empty ||
            ResourceIdentityExport.HasEmbeddedMetadata(graph) || document.ParameterUses.Count != 0 ||
            document.Uses.Count != 1 || document.Uses[0].NodeId != materialNodeId ||
            document.Uses[0].Location != "material:0" ||
            !ResourceIdentityScope.Equal(document.Uses[0].InstancePath, instancePath) ||
            !assets.Supports(peer, "resourceIdentity"))
            throw new InvalidDataException("The Spawnable Ribbon requires one material:0 mapping in its template scope, without parameter overrides, and a resource-identity Unreal peer.");
        using var timeout = CancellationTokenSource.CreateLinkedTokenSource(cancellation);
        timeout.CancelAfter(TimeSpan.FromSeconds(20));
        try
        {
            var state = await assets.EngineProjectAsync(peer, cancellation: timeout.Token);
            if (state.ProjectState != "Ready" || state.Project is not { Engine: "Unreal" } project)
                throw new InvalidDataException("A ready Unreal project identity is required.");
            var use = document.Uses[0];
            var mapping = document.ResourceBindings.SingleOrDefault(item =>
                item.Project == project && item.ResourceId == use.ResourceId &&
                item.Kind == "material" && item.Binding.Format == "unreal.object-path")
                ?? throw new InvalidDataException("The Spawnable material binding is not registered for this Unreal project.");
            var result = await assets.ProbeResourceAsync(peer, project, mapping.Binding, timeout.Token);
            var latest = await assets.EngineProjectAsync(peer, cancellation: timeout.Token);
            if (latest.ProjectState != "Ready" || latest.Project != project)
                throw new InvalidDataException("The Unreal project changed during material resolution.");
            var resolver = new ResourceIdentityResolver(document, project, new LiveProbe(project,
                new() { [mapping.Binding] = result }, new()));
            RequireResolved(resolver.ResolveResource(use.ResourceId, "material"), "material:0");
            return resolver;
        }
        catch (OperationCanceledException) when (!cancellation.IsCancellationRequested)
        {
            throw new InvalidDataException("Live resource binding resolution timed out.");
        }
    }

    internal static async Task<ResourceIdentityRenderContext> ResolveGpuSpawnableRibbonAsync(
        GraphSnapshot graph, PreviewAssetStore assets, Guid peer, CancellationToken cancellation)
        => await ResolveUnrealRibbonEffectAsync(graph, assets, peer, cancellation);

    internal static async Task<ResourceIdentityRenderContext> ResolveUnrealRibbonEffectAsync(
        GraphSnapshot graph, PreviewAssetStore assets, Guid peer, CancellationToken cancellation)
    {
        var context = await ResolveAsync(graph, assets, peer, cancellation,
            allowEffectResourceNodes: true, autoInitializeUnregistered: true);
        var project = context.Resolver.Project;
        if (project.Engine != "Unreal")
            throw new InvalidDataException("Experimental Ribbon effect export requires an Unreal peer.");
        using var timeout = CancellationTokenSource.CreateLinkedTokenSource(cancellation);
        timeout.CancelAfter(TimeSpan.FromSeconds(20));
        try
        {
            var latest = await assets.EngineProjectAsync(peer, cancellation: timeout.Token);
            if (latest.ProjectState != "Ready" || latest.Project != project)
                throw new InvalidDataException("The Unreal project changed during resource resolution.");
            return context;
        }
        catch (OperationCanceledException) when (!cancellation.IsCancellationRequested)
        {
            throw new InvalidDataException("Live project identity resolution timed out.");
        }
    }

    internal static async Task<ResourceIdentityResolver> ResolveSharedCpuRibbonAsync(
        GraphSnapshot graph, Guid ribbonMaterialNodeId, Guid? spriteMaterialNodeId,
        PreviewAssetStore assets, Guid peer, CancellationToken cancellation,
        IReadOnlyList<Guid>? instancePath = null)
    {
        var document = ValidateSharedCpuRibbonMappings(graph, ribbonMaterialNodeId, spriteMaterialNodeId, instancePath);
        if (!assets.Supports(peer, "resourceIdentity"))
            throw new InvalidDataException("A resource-identity capable Unreal peer is required.");

        using var timeout = CancellationTokenSource.CreateLinkedTokenSource(cancellation);
        timeout.CancelAfter(TimeSpan.FromSeconds(20));
        try
        {
            var state = await assets.EngineProjectAsync(peer, cancellation: timeout.Token);
            if (state.ProjectState != "Ready" || state.Project is not { Engine: "Unreal" } project)
                throw new InvalidDataException("A ready Unreal project identity is required.");
            var probes = new Dictionary<OpaqueBinding, ResourceProbeResult>();
            foreach (var use in document.Uses)
            {
                var mapping = document.ResourceBindings.SingleOrDefault(item =>
                    item.Project == project && item.ResourceId == use.ResourceId &&
                    item.Kind == "material" && item.Binding.Format == "unreal.object-path")
                    ?? throw new InvalidDataException("Each Unreal material provenance binding must be registered for this project.");
                if (!probes.ContainsKey(mapping.Binding))
                    probes.Add(mapping.Binding, await assets.ProbeResourceAsync(peer, project, mapping.Binding, timeout.Token));
            }
            var latest = await assets.EngineProjectAsync(peer, cancellation: timeout.Token);
            if (latest.ProjectState != "Ready" || latest.Project != project)
                throw new InvalidDataException("The Unreal project changed during material resolution.");
            var resolver = new ResourceIdentityResolver(document, project, new LiveProbe(project, probes, new()));
            foreach (var use in document.Uses)
                RequireResolved(resolver.ResolveResource(use.ResourceId, "material"), "material:0");
            return resolver;
        }
        catch (OperationCanceledException) when (!cancellation.IsCancellationRequested)
        {
            throw new InvalidDataException("Live resource binding resolution timed out.");
        }
    }

    internal static ResourceIdentityDocument ValidateSharedCpuRibbonMappings(
        GraphSnapshot graph, Guid ribbonMaterialNodeId, Guid? spriteMaterialNodeId,
        IReadOnlyList<Guid>? instancePath = null)
    {
        var document = graph.ResourceIdentities
            ?? throw new InvalidDataException("A registered material mapping is required.");
        ResourceIdentityStore.Validate(document);
        Guid[] materialIds = spriteMaterialNodeId is { } spriteId
            ? [ribbonMaterialNodeId, spriteId] : [ribbonMaterialNodeId];
        if (instancePath is not null && (instancePath.Count == 0 || instancePath.Any(id => id == Guid.Empty)) ||
            materialIds.Any(id => id == Guid.Empty) || materialIds.Distinct().Count() != materialIds.Length ||
            ResourceIdentityExport.HasEmbeddedMetadata(graph) || document.ParameterUses.Count != 0 ||
            document.Uses.Count != materialIds.Length ||
            document.Uses.Any(use => !materialIds.Contains(use.NodeId) || use.Location != "material:0" ||
                !ResourceIdentityScope.Equal(use.InstancePath, instancePath)) ||
            materialIds.Any(id => document.Uses.Count(use => use.NodeId == id) != 1))
            throw new InvalidDataException("Ribbon and Sprite require separate material mappings in the full execution scope without parameter overrides.");
        return document;
    }

    public static async Task<ResourceIdentityRenderContext> ResolveAsync(GraphSnapshot graph,
        PreviewAssetStore assets, Guid peer, CancellationToken cancellation, bool allowEffectResourceNodes = false,
        bool autoInitializeUnregistered = false)
    {
        var document = ResourceIdentityExport.MergeEmbedded(graph, graph.ResourceIdentities ??
            new ResourceIdentityDocument(1, [], [], [], [], []));
        if (!assets.Supports(peer, "resourceIdentity"))
            throw new InvalidDataException("This preview peer cannot resolve project-scoped resource bindings.");
        ValidateScopedResourceNodes(graph, document, allowEffectResourceNodes);
        using var requestTimeout = CancellationTokenSource.CreateLinkedTokenSource(cancellation);
        requestTimeout.CancelAfter(TimeSpan.FromSeconds(20));
        var token = requestTimeout.Token;
        try
        {
            var state = await assets.EngineProjectAsync(peer, cancellation: token);
            if (autoInitializeUnregistered && string.Equals(state.ProjectState, "Unregistered", StringComparison.Ordinal))
                state = await assets.EngineProjectAsync(peer, "initialize", token);
            if (state.ProjectState != "Ready" || state.Project is not { } project)
                throw new InvalidDataException("Preview project identity is not ready: " + state.ProjectState);
            var resources = new Dictionary<OpaqueBinding, ResourceProbeResult>();
            var parameters = new Dictionary<(OpaqueBinding, OpaqueBinding), ResourceProbeResult>();
            var resourceBindings = document.ResourceBindings.Where(item => item.Project == project)
                .ToDictionary(item => item.ResourceId);
            var parameterBindings = document.ParameterBindings.Where(item => item.Project == project)
                .ToDictionary(item => (item.ResourceId, item.ParameterId));
            foreach (var id in document.Uses.Select(use => use.ResourceId)
                         .Concat(document.ParameterUses.Select(use => use.ResourceId)).Distinct())
            {
                if (resourceBindings.TryGetValue(id, out var item) && !resources.ContainsKey(item.Binding))
                    resources.Add(item.Binding, await assets.ProbeResourceAsync(peer, project, item.Binding, token));
            }
            foreach (var id in document.ParameterUses.Select(use => (use.ResourceId, use.ParameterId)).Distinct())
            {
                if (resourceBindings.TryGetValue(id.ResourceId, out var material) &&
                    resources.TryGetValue(material.Binding, out var result) &&
                    result is { Status: ResourceResolutionStatus.Resolved, ActualKind: "material" } &&
                    parameterBindings.TryGetValue(id, out var entry) &&
                    !parameters.ContainsKey((material.Binding, entry.Binding)))
                    parameters.Add((material.Binding, entry.Binding),
                        await assets.ProbeParameterAsync(peer, project, material.Binding, entry.Binding, token));
            }
            var resolver = new ResourceIdentityResolver(document, project, new LiveProbe(project, resources, parameters));
            foreach (var use in document.Uses)
                RequireResolved(resolver.ResolveResource(use.ResourceId,
                    document.Resources.Single(item => item.Id == use.ResourceId).Kind), use.Location);
            foreach (var use in document.ParameterUses)
                RequireResolved(resolver.ResolveParameter(use.ResourceId, use.ParameterId,
                    document.Resources.Single(item => item.Id == use.ResourceId).Parameters!
                        .Single(item => item.Id == use.ParameterId).Kind), use.PinId);
            return new ResourceIdentityRenderContext(resolver, graph: graph);
        }
        catch (OperationCanceledException) when (!cancellation.IsCancellationRequested)
        {
            throw new InvalidDataException("Live resource binding resolution timed out.");
        }
    }

    internal static void ValidateScopedResourceNodes(GraphSnapshot graph, ResourceIdentityDocument document,
        bool allowEffectResourceNodes)
    {
        var nodes = ResourceIdentityExport.ScopedNodes(graph);
        foreach (var binding in document.Uses.Select(use => (use.InstancePath, use.NodeId))
                     .Concat(document.ParameterUses.Select(use => (use.InstancePath, use.NodeId))))
        {
            if (!nodes.TryGetValue((ResourceIdentityScope.Key(binding.InstancePath), binding.NodeId), out var node) ||
                !RenderProgramBindings.IsRenderNode(node.Kind) &&
                !(allowEffectResourceNodes && (GraphNodeDefinition.Find(node.Kind)?.TypeName == "EngineMaterial" ||
                    GpuParticleEditorService.IsGpu(node.Kind) || CpuParticleSchema.Name(node.Kind) == "CpuParticleSpriteDraw")))
                throw new InvalidDataException($"Live resource mapping refers to a missing or unsupported render node {binding.NodeId}.");
        }
    }

    private static void RequireResolved(ResourceResolution result, string location)
    {
        if (result.Status != ResourceResolutionStatus.Resolved)
            throw new InvalidDataException($"Live resource binding '{location}': {result.Status}. {result.Detail}");
    }

    private sealed class LiveProbe(EngineProjectIdentity project,
        Dictionary<OpaqueBinding, ResourceProbeResult> resources,
        Dictionary<(OpaqueBinding, OpaqueBinding), ResourceProbeResult> parameters) : IResourceBindingProbe
    {
        public bool IsOnline(EngineProjectIdentity selected) => project == selected;

        public ResourceProbeResult QueryResource(EngineProjectIdentity selected, OpaqueBinding binding) =>
            IsOnline(selected) && resources.TryGetValue(binding, out var result)
                ? result : new(ResourceResolutionStatus.QueryFailure);

        public ResourceProbeResult QueryParameter(EngineProjectIdentity selected, OpaqueBinding material, OpaqueBinding binding) =>
            IsOnline(selected) && parameters.TryGetValue((material, binding), out var result)
                ? result : new(ResourceResolutionStatus.QueryFailure);
    }
}
