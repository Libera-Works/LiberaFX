using System.Collections.Frozen;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Gpu;

namespace LiberaFx.ViewModels.Graph;

/// <summary>
/// #391: the nodes that are drawn at none of the checked quality levels (docs/design/target-renderers.md §15), by the rows of the Quality and LOD
/// table. A row that is off takes everything inside with it. An owner whose row is on is drawn while one draw inside it is.
/// </summary>
public static class QualityFade
{
    /// <summary><paramref name="levels"/>: the checked tier slots as bits (QualityViewState.Mask); 0 fades nothing.</summary>
    public static IReadOnlySet<Guid> Of(GraphSnapshot root, int levels)
    {
        // Most effects switch nothing off, and this runs after every edit: they need no table.
        if (levels == 0 || !HasChoice(root)) return FrozenSet<Guid>.Empty;
        Dictionary<Guid, int> off;
        try { off = DrawLevelsTree.Walk(DrawLevelsTree.Build(root)).GroupBy(place => place.Row.Node.Id).ToDictionary(places => places.Key, places => Off(places.First())); }
        catch (InvalidDataException) { return FrozenSet<Guid>.Empty; } // A row that cannot be read: the converter reports it.
        var faded = new HashSet<Guid>();
        if (off.Values.All(tiers => tiers == 0)) return faded;
        Visit(root, 0);
        return faded;

        // The tiers at which something in the graph is drawn; null when nothing in it draws.
        int? Visit(GraphSnapshot graph, int offAbove)
        {
            int? drawn = null;
            foreach (var node in graph.Nodes)
            {
                var offHere = offAbove | off.GetValueOrDefault(node.Id);
                var inside = node.ChildGraph is { } child ? Visit(child, offHere) : null;
                // A fluid, a debug draw and a Post Process Screen in a place where it cannot play have no row: they are drawn wherever their owners are.
                if (inside is null && (off.ContainsKey(node.Id) || Draws(node.Kind))) inside = ~offHere;
                if ((offHere & levels) == levels || inside is { } tiers && (tiers & levels) == 0) faded.Add(node.Id);
                if (inside is { } more) drawn = (drawn ?? 0) | more;
            }
            return drawn;
        }
    }

    private static bool HasChoice(GraphSnapshot graph) => graph.Nodes.Any(node =>
        !string.IsNullOrWhiteSpace(DrawOrder.Text(node.Parameters, DrawLevels.RendererParameterId)) || node.ChildGraph is { } child && HasChoice(child));

    private static int Off(DrawLevelsPlace place)
    {
        var membership = DrawLevelsTree.Effective(place);
        return Enumerable.Range(0, membership.Count).Where(tier => membership[tier].IsNever).Aggregate(0, (tiers, tier) => tiers | 1 << tier);
    }

    private static bool Draws(GraphNodeKind kind) =>
        PreviewVisibilityFilter.IsToggleable(kind) || GpuParticleEditorService.IsFluid(kind) || kind.Value == PostProcessLowering.KindName;
}
