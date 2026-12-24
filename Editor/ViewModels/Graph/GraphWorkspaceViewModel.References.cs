using LiberaFx.Models.Graph;
using LiberaFx.Services.CardPictures;

namespace LiberaFx.ViewModels.Graph;

public sealed partial class GraphWorkspaceViewModel
{
    /// <summary>#363: what the cards of the open graph refer to.</summary>
    internal IReadOnlyDictionary<Guid, IReadOnlyList<ReferencedResource>> ReferencedByCards()
    {
        var root = _document.CreateSnapshot();
        return GraphAt(root, _graphPath) is { } level ? ReferencedResources.Of(ScopeOf(root), level) : new Dictionary<Guid, IReadOnlyList<ReferencedResource>>();
    }

    /// <summary>#363: the Point Set of this name, as the open graph sees it; null for an empty name.</summary>
    internal ReferencedResource? ReferencedPointSet(string? name) =>
        name?.Trim() is { Length: > 0 } trimmed ? ReferencedResources.PointSet(ScopeOf(_document.CreateSnapshot()), trimmed) : null;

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
