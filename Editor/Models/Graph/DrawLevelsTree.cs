using LiberaFx.Services.Gpu;

namespace LiberaFx.Models.Graph;

// #247 the rows of the Quality and LOD table (docs/design/quality-lod.md §5): one table for the whole effect. Its top
// rows are the root's draws (a CPU Particle, GPU Particle or Direct Draw, with its renderer cards below it; a card
// without such an owner is a row of its own) and its Spawnable Groups, each with its own draws and nested groups below
// it. Every row keeps a membership (DrawLevels): a card draws where it and every row above it draw. An Effect node
// copy counts its own effect's bands, so rows above it count only as on or off at a tier, and the rows inside the copy
// are shown but not edited (the copy is rebuilt from its file).

public enum DrawLevelsRowKind
{
    Group,
    Draw,
    Card,
    /// <summary>A Fluid 2D or 3D (#391): on or off per tier only, since all views share its simulation. Off is stopped, and what shows its texture is off too.</summary>
    Fluid,
    /// <summary>A Post Process Screen (#391): on or off per tier only, for the whole effect.</summary>
    Screen
}

/// <summary>One row of the Quality and LOD table.</summary>
public sealed record DrawLevelsRow(GraphNodeSnapshot Node, DrawLevelsRowKind Kind, IReadOnlyList<DrawLevelsRow> Children)
{
    /// <summary>The card's Draw Stack entry (card rows).</summary>
    public DrawOrderEntry? Entry { get; init; }
    /// <summary>The scope a group row opens (group rows).</summary>
    public DrawOrderScope? Scope { get; init; }
    /// <summary>An Effect node copy: it counts its own effect's bands, so its row is on or off per tier only.</summary>
    public bool OwnBands { get; init; }
    /// <summary>It has no LOD bands of this effect: on or off per tier.</summary>
    public bool TiersOnly => OwnBands || Kind is DrawLevelsRowKind.Screen or DrawLevelsRowKind.Fluid;
    /// <summary>A row inside an Effect node copy: shown, not edited.</summary>
    public bool ReadOnly { get; init; }

    public IReadOnlyList<TierMembership> Membership => DrawLevels.Membership(Node);
    /// <summary>The Feature Levels the row itself is off at, as a mask (#391).</summary>
    public int OffAt => DrawLevels.OffAt(Node);
}

/// <summary>A row with the rows above it (outermost first).</summary>
public sealed record DrawLevelsPlace(DrawLevelsRow Row, IReadOnlyList<DrawLevelsRow> Ancestors)
{
    /// <summary>Every row above it draws at this tier, so the row's own check counts (and can be edited).</summary>
    public bool ParentsOn(int tier) => Ancestors.All(ancestor => !ancestor.Membership[tier].IsNever);

    /// <summary>The Feature Levels a row above it is off at.</summary>
    public int OffAbove => Ancestors.Aggregate(0, (mask, ancestor) => mask | ancestor.OffAt);

    /// <summary>The Feature Levels it does not play at: its own and those of every row above it, Effect node copies included.</summary>
    public int EffectiveOffAt => OffAbove | Row.OffAt;

    /// <summary>The nearest Effect node copy at or above the row (whose bands the row counts), or null for the effect's.</summary>
    public DrawLevelsRow? BandSource => Row.OwnBands ? Row : Ancestors.LastOrDefault(ancestor => ancestor.OwnBands);
}

public static class DrawLevelsTree
{
    /// <summary>The table's top rows.</summary>
    public static IReadOnlyList<DrawLevelsRow> Build(GraphSnapshot root) => Build(root, DrawOrder.Build(root));

    public static IReadOnlyList<DrawLevelsRow> Build(GraphSnapshot root, IReadOnlyList<DrawOrderScope> scopes) =>
        Rows(root, scopes, scopes[0], readOnly: false);

    /// <summary>Every row, depth first, with the rows above it.</summary>
    public static IEnumerable<DrawLevelsPlace> Walk(IReadOnlyList<DrawLevelsRow> rows)
    {
        var stack = new List<DrawLevelsRow>();
        IEnumerable<DrawLevelsPlace> Visit(IReadOnlyList<DrawLevelsRow> level)
        {
            foreach (var row in level)
            {
                yield return new DrawLevelsPlace(row, stack.ToArray());
                stack.Add(row);
                foreach (var place in Visit(row.Children)) yield return place;
                stack.RemoveAt(stack.Count - 1);
            }
        }
        return Visit(rows);
    }

    public static DrawLevelsPlace? Find(IReadOnlyList<DrawLevelsRow> rows, Guid nodeId) =>
        Walk(rows).FirstOrDefault(place => place.Row.Node.Id == nodeId);

    /// <summary>
    /// Where a card draws: its membership met with every row above it. Rows at or above the Effect node copy whose bands
    /// the card counts only say on or off (their band lists count other bands).
    /// </summary>
    public static IReadOnlyList<TierMembership> Effective(DrawLevelsPlace place)
    {
        var source = place.BandSource;
        var outside = source is null ? -1 : place.Row == source ? place.Ancestors.Count : IndexOf(place.Ancestors, source);
        var result = place.Row.TiersOnly ? DrawLevels.TiersOnly(place.Row.Membership) : place.Row.Membership;
        for (var index = 0; index < place.Ancestors.Count; index++)
        {
            var membership = index <= outside ? DrawLevels.TiersOnly(place.Ancestors[index].Membership) : place.Ancestors[index].Membership;
            result = result.Select((tier, slot) => DrawLevels.Intersect(membership[slot], tier)).ToArray();
        }
        return result;
    }

    private static int IndexOf(IReadOnlyList<DrawLevelsRow> rows, DrawLevelsRow row)
    {
        for (var index = 0; index < rows.Count; index++)
            if (ReferenceEquals(rows[index], row)) return index;
        return -1;
    }

    private static IReadOnlyList<DrawLevelsRow> Rows(GraphSnapshot root, IReadOnlyList<DrawOrderScope> scopes, DrawOrderScope scope, bool readOnly)
    {
        var rows = new List<DrawLevelsRow>();
        var draws = new Dictionary<Guid, List<DrawOrderEntry>>();
        var order = new List<(GraphNodeSnapshot? Owner, DrawOrderEntry Entry)>();
        // Draw Stack order: a draw sits where its first card is.
        foreach (var entry in scope.Entries.OrderBy(entry => entry.Sequence))
        {
            if (entry.Owner is not { } owner) { order.Add((null, entry)); continue; }
            if (!draws.TryGetValue(owner.Id, out var cards))
            {
                draws[owner.Id] = cards = [];
                order.Add((owner, entry));
            }
            cards.Add(entry);
        }
        foreach (var (owner, entry) in order)
        {
            if (owner is null)
            {
                rows.Add(new DrawLevelsRow(entry.Renderer, DrawLevelsRowKind.Card, []) { Entry = entry, ReadOnly = readOnly });
                continue;
            }
            var cards = draws[owner.Id].Select(card =>
                new DrawLevelsRow(card.Renderer, DrawLevelsRowKind.Card, []) { Entry = card, ReadOnly = readOnly }).ToArray();
            rows.Add(new DrawLevelsRow(owner, DrawLevelsRowKind.Draw, cards) { ReadOnly = readOnly });
        }
        foreach (var child in scopes.Where(item => item.GroupId is not null && item != scope && Parent(scopes, item) == scope))
        {
            if (DrawOrderEdits.Find(root, child.GroupId!.Value) is not { } node) continue;
            var copy = EffectNodeSchema.IsEffect(node);
            rows.Add(new DrawLevelsRow(node, DrawLevelsRowKind.Group, Rows(root, scopes, child, readOnly || copy))
            {
                Scope = child, OwnBands = copy, ReadOnly = readOnly
            });
        }
        var graph = scope.GroupId is { } group ? DrawOrderEdits.Find(root, group)?.ChildGraph : root;
        if (graph is not null)
            rows.AddRange(Fluids(graph).Select(node => new DrawLevelsRow(node, DrawLevelsRowKind.Fluid, []) { ReadOnly = readOnly }));
        // Over everything that is drawn; the compiler takes them at the top of the effect only.
        if (scope.GroupId is null)
            rows.AddRange(root.Nodes.Where(node => node.Kind.Value == ScreenKindName).Select(node => new DrawLevelsRow(node, DrawLevelsRowKind.Screen, []) { ReadOnly = readOnly }));
        return rows;
    }

    public const string ScreenKindName = "PostProcessScreen";

    // They are in the scope's Local Field graph; the compiler has moved them out into the scope.
    private static IEnumerable<GraphNodeSnapshot> Fluids(GraphSnapshot scope) =>
        (GraphLayers.LocalField(scope)?.ChildGraph?.Nodes ?? []).Concat(scope.Nodes).Where(node => GpuParticleEditorService.IsFluid(node.Kind));

    // The scope holding a Spawnable Group's node: the innermost other scope whose graph path starts its own.
    private static DrawOrderScope Parent(IReadOnlyList<DrawOrderScope> scopes, DrawOrderScope scope) =>
        DrawOrder.ScopeOfPath(scopes.Where(item => item != scope).ToArray(), scope.GraphPath.Take(scope.GraphPath.Count - 1).ToArray());
}
