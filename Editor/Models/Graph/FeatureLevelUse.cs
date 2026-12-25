using System.Runtime.CompilerServices;
using LiberaFx.Services.Gpu;

namespace LiberaFx.Models.Graph;

/// <summary>
/// #391 (docs/design/target-renderers.md §12): the Feature Levels at which a node of a graph is not needed. A row of the Quality and LOD
/// table is off at its own levels. A node beside the rows, such as a Procedural Texture, is off where everything that uses it is off;
/// one that nothing uses is never off. All masks have bit l - 1 for level l.
/// </summary>
public static class FeatureLevelUse
{
    private const int EveryLevel = 7;
    // For a graph where a row, or a card inside one, is off at some level: the answers so far. Null for the others, which are nearly all.
    private static readonly ConditionalWeakTable<GraphSnapshot, StrongBox<Dictionary<Guid, int>?>> Known = [];

    /// <summary>The levels <paramref name="node"/> is off at by itself or through its users; what is around <paramref name="level"/> is not asked.</summary>
    public static int OffAt(GraphNodeSnapshot node, GraphSnapshot level)
    {
        if (Known.GetValue(level, static graph => new(graph.Nodes.Any(IsOffSomewhere) ? [] : null)).Value is not { } answers) return 0;
        lock (answers) return Of(node, level, answers);
    }

    /// <summary>
    /// The rows that keep a node beside them at a level, directly or through other nodes, although other rows are off there: the names to
    /// show for it. Empty for a row, and where no row is off.
    /// </summary>
    public static IReadOnlyList<GraphNodeSnapshot> StillUsedBy(GraphNodeSnapshot node, GraphSnapshot level, int featureLevel)
    {
        if (IsRow(node) || !level.Nodes.Any(IsOffSomewhere)) return [];
        var rows = new List<(GraphNodeSnapshot User, string? Pin)>();
        var (seen, next) = (new HashSet<Guid> { node.Id }, new Queue<GraphNodeSnapshot>([node]));
        while (next.TryDequeue(out var shared))
            foreach (var use in Users(shared, level))
                if (IsRow(use.User)) rows.Add(use);
                else if (seen.Add(use.User.Id)) next.Enqueue(use.User);
        var off = rows.ToLookup(use => (Through(use.User, use.Pin, level, []) & DrawLevels.LevelBit(featureLevel)) != 0, use => use.User);
        return off[true].Any() ? [.. off[false].DistinctBy(user => user.Id)] : [];
    }

    private static bool IsRow(GraphNodeSnapshot node) => node.Kind == GraphNodeKind.SpawnableGroup || RendererInputs.IsHolder(node.Kind) || RendererInputs.IsCard(node.Kind) ||
        node.Kind.Value == DrawLevelsTree.ScreenKindName || GpuParticleEditorService.IsFluid(node.Kind);

    private static bool IsOffSomewhere(GraphNodeSnapshot node) => IsRow(node) && (Own(node) != 0 || node.ChildGraph?.Nodes.Any(IsOffSomewhere) == true);

    // A value that cannot be read is told by the table and the export.
    internal static int Own(GraphNodeSnapshot node)
    {
        try { return DrawLevels.OffAt(node); }
        catch (InvalidDataException) { return 0; }
    }

    private static int Of(GraphNodeSnapshot node, GraphSnapshot level, Dictionary<Guid, int> answers)
    {
        if (answers.TryGetValue(node.Id, out var known)) return known;
        answers[node.Id] = 0; // a circle of wires needs its nodes
        return answers[node.Id] = IsRow(node) ? Own(node) : Shared(node, level, answers);
    }

    private static int Shared(GraphNodeSnapshot node, GraphSnapshot level, Dictionary<Guid, int> answers)
    {
        var mask = -1;
        foreach (var (user, pin) in Users(node, level))
        {
            mask &= Through(user, pin, level, answers);
            if (mask == 0) return 0;
        }
        return mask == -1 ? 0 : mask & EveryLevel;
    }

    // A pin of a row leads to an input node inside it, and that to the cards that use it.
    private static int Through(GraphNodeSnapshot user, string? pin, GraphSnapshot level, Dictionary<Guid, int> answers)
    {
        if (!IsRow(user) || user.ChildGraph is not { } child || pin is null) return Of(user, level, answers);
        var input = child.Nodes.FirstOrDefault(node => pin == CpuParticleSchema.PortId(node.Id) || pin == SpawnableGroupSchema.PortId(node.Id));
        return Own(user) | (input is null ? 0 : OffAt(input, child));
    }

    private static IEnumerable<(GraphNodeSnapshot User, string? Pin)> Users(GraphNodeSnapshot node, GraphSnapshot level)
    {
        foreach (var edge in level.Connections)
            if (edge.SourceNodeId == node.Id && level.Nodes.FirstOrDefault(other => other.Id == edge.TargetNodeId) is { } user) yield return (user, edge.TargetPortId);
        foreach (var usage in Reroutes.Usages(level, node)) yield return (usage, null);
    }
}
