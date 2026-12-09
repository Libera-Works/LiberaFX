using LiberaFx.Models.Graph;
using LiberaFx.Models.Resources;

namespace LiberaFx.Services.Assets;

// #97 (docs/design/engine-resources.md): a resource slot (a node's assetPath, material:<slot>, texture:<parameter>
// or mesh) holds one asset per engine project. Picking an engine's asset records it here, on the slot's resource:
// created on the first pick, reused for the other engines' picks.
public static class EngineResourceBindings
{
    public sealed record Assigned(string Engine, EngineProjectIdentity Project, string Value);

    // The reference an engine asset is recorded with: the engine's own (asset_details resourceBinding) for engines
    // that supply it, else the asset's path.
    public static OpaqueBinding BindingFor(EngineAsset asset)
    {
        ArgumentNullException.ThrowIfNull(asset);
        var engine = EngineTargets.Require(asset.Engine);
        if (engine.EngineSuppliesBinding)
            return asset.ResourceBinding ?? throw new InvalidDataException(
                $"{engine.DisplayName} did not send a reference for '{asset.Path}'; update the {engine.DisplayName} plugin.");
        if (engine.PathPrefix is { } prefix && !asset.Path.StartsWith(prefix, StringComparison.Ordinal))
            throw new InvalidDataException($"A {engine.DisplayName} asset path must start with '{prefix}'.");
        return new OpaqueBinding(engine.BindingFormat, asset.Path);
    }

    public static ResourceIdentityDocument Record(ResourceIdentityDocument? document, Guid nodeId, IReadOnlyList<Guid> scope,
        string location, string kind, string name, EngineProjectIdentity project, OpaqueBinding binding)
    {
        document ??= new ResourceIdentityDocument(1, [], [], [], [], []);
        var normalized = ResourceIdentityScope.Normalize(scope);
        var use = Use(document, nodeId, normalized, location);
        var resource = use is null ? null : document.Resources.SingleOrDefault(item => item.Id == use.ResourceId);
        var resources = document.Resources.ToList();
        var uses = document.Uses.ToList();
        if (resource is null || resource.Kind != kind)
        {
            resource = new ResourceDefinition(Guid.NewGuid(), kind, string.IsNullOrWhiteSpace(name) ? kind : name.Trim());
            resources.Add(resource);
            if (use is not null) uses.Remove(use);
            uses.Add(new ResourceUse(nodeId, location, resource.Id, normalized.Count == 0 ? null : normalized));
        }
        var bindings = document.ResourceBindings.Where(item => !(item.Project == project && item.ResourceId == resource.Id)).ToList();
        bindings.Add(new ProjectResourceBinding(project, resource.Id, kind, binding));
        var result = document with { Resources = resources.ToArray(), ResourceBindings = bindings.ToArray(), Uses = uses.ToArray() };
        ResourceIdentityStore.Validate(result);
        return result;
    }

    // What each engine has for a slot (one entry per engine project with a binding).
    public static IReadOnlyList<Assigned> For(ResourceIdentityDocument? document, Guid nodeId, IReadOnlyList<Guid> scope, string location)
    {
        if (document is null || Use(document, nodeId, ResourceIdentityScope.Normalize(scope), location) is not { } use) return [];
        return document.ResourceBindings.Where(item => item.ResourceId == use.ResourceId)
            .Select(item => new Assigned(item.Project.Engine, item.Project, item.Binding.Value)).ToArray();
    }

    private static ResourceUse? Use(ResourceIdentityDocument document, Guid nodeId, IReadOnlyList<Guid> scope, string location) =>
        document.Uses.SingleOrDefault(item => item.NodeId == nodeId && item.Location == location &&
            ResourceIdentityScope.Equal(item.InstancePath, scope));
}
