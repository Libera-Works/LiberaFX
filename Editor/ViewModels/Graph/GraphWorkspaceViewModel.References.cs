using LiberaFx.Models.Graph;
using LiberaFx.Services.CardPictures;

namespace LiberaFx.ViewModels.Graph;

public sealed partial class GraphWorkspaceViewModel
{
    /// <summary>#363: what the cards of the open graph refer to.</summary>
    internal IReadOnlyDictionary<Guid, IReadOnlyList<ReferencedResource>> ReferencedByCards()
    {
        var root = _document.CreateSnapshot();
        if (GraphAt(root, _graphPath) is not { } level) return new Dictionary<Guid, IReadOnlyList<ReferencedResource>>();
        var scope = ScopeOf(root);
        return ReferencedResources.Of(scope, level).ToDictionary(card => card.Key,
            card => (IReadOnlyList<ReferencedResource>)[.. card.Value.Select(shown => shown.WithAsset(scope.ResourceIdentities))]);
    }

    /// <summary>#363: the Point Set of this name, as the open graph sees it; null for an empty name.</summary>
    internal ReferencedResource? ReferencedPointSet(string? name)
    {
        if (name?.Trim() is not { Length: > 0 } trimmed) return null;
        var scope = ScopeOf(_document.CreateSnapshot());
        return ReferencedResources.PointSet(scope, trimmed).WithAsset(scope.ResourceIdentities);
    }

    /// <summary>#467: gives a picture of the open graph the lines of the Point Sets as they are now. Call the result away from the UI thread.</summary>
    internal Func<GraphNodeSnapshot, GraphNodeSnapshot> PictureLines() => ReferencedResources.PictureLines(ScopeOf(_document.CreateSnapshot()));

    // A placed effect has Point Sets of its own.
    private GraphSnapshot ScopeOf(GraphSnapshot root)
    {
        var (scope, level) = (root, root);
        foreach (var id in _graphPath)
        {
            if (level.Nodes.FirstOrDefault(node => node.Id == id) is not { ChildGraph: { } child } node) break;
            if (EffectNodeSchema.IsEffect(node)) scope = child;
            level = child;
        }
        return scope;
    }
}
