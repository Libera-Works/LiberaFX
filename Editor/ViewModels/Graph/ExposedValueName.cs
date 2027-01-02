using LiberaFx.Models.Graph;
using LiberaFx.Services.Settings;

namespace LiberaFx.ViewModels.Graph;

/// <summary>
/// What an exposed value of a group is called, in the Inspector and in the list that sets the exposed values. The heading is the node, or
/// the kind, that stands once above its values. It is empty where it tells nothing apart.
/// </summary>
internal sealed record ExposedValueName(GroupExposedItem Item, string Name, string? DescriptionKey, string Heading)
{
    public override string ToString() => Heading.Length == 0 ? Name : $"{Name} — {Heading}";

    /// <summary>The exposed values in their order; those with one heading are together, those without one come first.</summary>
    public static IReadOnlyList<ExposedValueName> Of(GraphWorkspaceViewModel graph, GraphNodeViewModel group)
    {
        if (group.ChildGraph is not { ExposedItems: { Count: > 0 } items } inside) return [];
        var texts = group.GroupAsset is { } asset ? graph.GroupAssets?.Metadata(asset.Id)?.Parameters : null;
        var headings = items.Where(HasRow).Select(item => item.Category).Distinct().ToArray();
        // One kind for all ("Settings") says nothing. One node for all is told, if the group is not called like it.
        var shown = headings.Length > 1 || headings is [var only] && only != group.Name && inside.Nodes.Any(node => node.Name == only);
        return [.. items.OrderBy(item => item.Order).Select(item =>
        {
            var text = texts?.FirstOrDefault(parameter => parameter.ItemId == item.Id);
            return new ExposedValueName(item, LocalizationService.Shared.GetOrDefault(text?.NameKey, item.Name), text?.DescriptionKey, shown && HasRow(item) ? item.Category : "");
        }).GroupBy(name => name.Heading).OrderBy(names => names.Key.Length > 0).SelectMany(names => names)];

        // A curve is in the curve editor, by its own name.
        static bool HasRow(GroupExposedItem item) => item.Editor == "parameter";
    }
}
