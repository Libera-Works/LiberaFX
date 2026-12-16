using System.Text.Json;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Compilation;

namespace LiberaFx.Tests;

// #247 the rows of the Quality and LOD table (docs/design/quality-lod.md §5): draws with their cards and Spawnable Groups
// with their rows, the parent rule at compile (a card draws only where its draw and groups draw), and an Effect node copy
// keeping its own effect's bands (rows above it count only as on or off; its inner rows are read-only).
public static partial class QualityLodTests
{
    private static GraphNodeSnapshot WithLevels(GraphNodeSnapshot node, string levels) => node with
    {
        Parameters = Set(node.Parameters, DrawLevels.RendererParameterId, levels)
    };

    private static void Rows()
    {
        QualityLevels.Presets = [];
        var root = Document(out var debris, out var chunks);
        var rows = DrawLevelsTree.Build(root);
        Require(rows.Count == 2 && rows[0] is { Kind: DrawLevelsRowKind.Draw, Node.Name: "Smoke", Children: [{ Kind: DrawLevelsRowKind.Card }] } &&
            rows[1] is { Kind: DrawLevelsRowKind.Group, Node.Name: "Debris", OwnBands: false } group &&
            group.Children is [{ Kind: DrawLevelsRowKind.Draw, Node.Name: "Chunks", Children: [{ Kind: DrawLevelsRowKind.Card }] }],
            "One table: the root's draws with their cards, then the Spawnable Group with its own draws.");

        // The draw is the parent of its cards: off on Low, near only on High; the card itself draws everywhere.
        var smoke = Particle("Smoke");
        smoke = WithLevels(smoke, "[false,true,[0],true,true]");
        var graph = new GraphSnapshot([smoke], []) { AutoDestroyWhenIdle = false, LodLevels = Levels(Tier(null, [100]), LodTierBands.None, Tier(null, [20, 60])) };
        var render = Render(graph);
        Require(render.GetProperty(DrawLevelsLowering.Property).GetProperty("entries").GetRawText() == "[[false,true,[0],true,true]]" &&
            LevelsOf(render, smoke.Id) == 0, "A card draws only where its draw draws: " + render.GetRawText());
        // Both limited: the bands both list.
        var card = DrawLevelsTree.Build(graph)[0].Children[0].Node;
        graph = DrawOrderEdits.Apply(graph, new Dictionary<Guid, IReadOnlyList<NodeParameterSnapshot>>
        {
            [card.Id] = Set(card.Parameters, DrawLevels.RendererParameterId, "[true,true,[0,1],true,false]")!
        });
        Require(Render(graph).GetProperty(DrawLevelsLowering.Property).GetProperty("entries").GetRawText() == "[[false,true,[0],true,false]]",
            "Draw and card meet per tier.");

        // A note names any row in a band its tier does not have.
        var staleDraw = WithLevels(Particle("Old"), "[[3],true,true,true,true]");
        Require(DrawLevelsLowering.Notes(new GraphSnapshot([staleDraw], []) { LodLevels = Levels(Tier(null, [10])) })
            .Single().Contains("'Old' was drawn in band 4", StringComparison.Ordinal), "A draw's removed band is noted.");

        EffectNodeCopy();
    }

    // An Effect node copy counts its own effect's bands: its "lodLevels" (derived from its file) compiles its scope, rows
    // above it count only as on or off, and its inner rows are not edited here.
    private static void EffectNodeCopy()
    {
        var inner = Particle("Inner", "[true,true,[0],true,true]");
        var copy = Node(GraphNodeKind.SpawnableGroup, new GraphSnapshot([inner], [])) with { Name = "Burst" };
        copy = EffectNodeSchema.WithLink(copy, new EffectNodeSchema.Link("Burst.lfxproj", Guid.Empty));
        copy = copy with
        {
            Parameters = [.. copy.Parameters!,
                new(DrawLevels.ScopeParameterId, "string", JsonSerializer.SerializeToElement(DrawLevels.SerializeScope(Levels(LodTierBands.None, LodTierBands.None, Tier(null, [5]))))),
                new(DrawLevels.RendererParameterId, "string", JsonSerializer.SerializeToElement("[true,false,[1],true,true]"))]
        };
        var graph = new GraphSnapshot([copy], []) { AutoDestroyWhenIdle = false, LodLevels = Levels(LodTierBands.None, LodTierBands.None, Tier(null, [20, 60])) };
        var rows = DrawLevelsTree.Build(graph);
        var burst = rows.Single();
        Require(burst is { Kind: DrawLevelsRowKind.Group, OwnBands: true, ReadOnly: false } && burst.Children is [{ ReadOnly: true }],
            "An Effect node row plays its own bands; the rows inside it are read-only.");
        DrawLevelsLowering.Lower(graph, out var table);
        var scope = table.For(copy.Id)!;
        Require(scope.Bands[2].SequenceEqual([5.0]) && DrawLevels.SerializeMembership(scope.Entries.Single()) == "[true,false,[0],true,true]",
            "The copy compiles with its effect's bands; the node's own row counts only as on (High) or off (Medium).");
        var innerCard = burst.Children[0].Children[0].Node.Id;
        Rejected(() => DrawLevelsEdits.SetMembership(graph, innerCard, 0, TierMembership.Never), "inside an Effect node", "Editing a row inside a copy");
        Rejected(() => DrawLevelsEdits.SetMembership(graph, copy.Id, 2, new TierMembership(false, [0])), "own effect's LOD", "A band list on an Effect node");
        Require(DrawLevels.Membership(DrawOrderEdits.Find(DrawLevelsEdits.SetMembership(graph, copy.Id, 0, TierMembership.Never), copy.Id)!)[0].IsNever,
            "An Effect node is switched per tier.");
    }
}
