using LiberaFx.Models.Graph;
using LiberaFx.Models.Resources;
using LiberaFx.Services.Assets;

namespace LiberaFx.Services.CardPictures;

/// <summary>#481: which asset of which engine a card shows. Only the editor asks.</summary>
internal static class EngineAssetUses
{
    extension(EngineAssetUse asset)
    {
        /// <summary>How <paramref name="engine"/> calls the asset; null when it has none. Without a project any project of the engine will do.</summary>
        public string? In(string engine, EngineProjectIdentity? project)
        {
            foreach (var (owner, name) in asset.Assigned)
                if (owner.Engine == engine && (project is null || owner == project)) return name;
            return EngineTargets.Find(engine) is { } definition && MissingAssets.IsEnginePath(asset.Path) && EngineAssetPresence.MayHold(definition, asset.Path) ? asset.Path : null;
        }
    }

    /// <summary>A picture of a card with the asset that it stands for; <paramref name="identities"/> are those of the document.</summary>
    public static ReferencedResource WithAsset(this ReferencedResource resource, ResourceIdentityDocument? identities)
    {
        if (resource is not { Kind: ReferencedKind.Engine, Source: { } node } || ReferencedResources.EngineAsset(node) is not var (location, path)) return resource;
        // A group may stand in an effect several times, each with assets of its own: only an answer without doubt is taken.
        Guid[] assets = [.. (identities?.Uses ?? []).Where(use => use.NodeId == node.Id && use.Location == location).Select(use => use.ResourceId).Distinct()];
        return resource with { Asset = new(path, assets is not [var id] ? [] : [.. identities!.ResourceBindings.Where(item => item.ResourceId == id).Select(item => (item.Project, item.Binding.Value))]) };
    }
}
