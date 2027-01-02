using LiberaFx.Models.Graph;

namespace LiberaFx.Services.CardPictures;

/// <summary>#363: the row of a card with the pictures of what it refers to: when it is open at first, and how much room it takes.</summary>
public static class PictureRow
{
    public const double Width = 96, PointsHeight = 64, ResultHeight = 96, NameHeight = 18, Gap = 6, Bottom = 8;
    /// <summary>The button in the header that folds the row.</summary>
    public const double Button = 30;

    /// <summary>The height of a picture. An asset of the engine without one is only a line, but a layout leaves the room for the picture that may come (#481).</summary>
    public static double Height(ReferencedKind kind) => kind == ReferencedKind.Procedural ? ResultHeight : PointsHeight;

    /// <summary>A picture with the name below it; the card's own has none.</summary>
    public static double WholeHeight(ReferencedKind kind, bool isOwn) => Height(kind) + (isOwn ? 0 : NameHeight);

    /// <summary>
    /// Open on the card that makes a result or holds an asset of the engine, and on one that names a Point Set, because the name is all one sees there. Folded on a card
    /// with only wires: what they come from is mostly beside it.
    /// </summary>
    public static bool IsOpenAtFirst(GraphNodeSnapshot node, IReadOnlyList<ReferencedResource> shown) =>
        shown.Any(item => item.Source?.Id == node.Id) || ReferencedResources.PointSetNames(node).Count > 0;

    /// <summary>Which cards fold together: those that make a result, and otherwise the cards of one kind.</summary>
    public static string FoldsWith(GraphNodeKind kind) => ReferencedResources.MakesResult(kind) ? "ProceduralResult" : kind.Value;

    /// <summary>The cards of a graph that have the row, with its height as it is at first: 0 when it is folded. For a layout made without the view.</summary>
    public static IReadOnlyDictionary<Guid, double> AtFirst(GraphSnapshot level)
    {
        var nodes = level.Nodes.ToLookup(node => node.Id);
        return ReferencedResources.OfLevel(level, name => new(ReferencedKind.Points, name)).ToDictionary(card => card.Key, card =>
        {
            var node = nodes[card.Key].First();
            return IsOpenAtFirst(node, card.Value) ? card.Value.Max(item => WholeHeight(item.Kind, item.Source?.Id == node.Id)) + Gap + Bottom : 0;
        });
    }
}
