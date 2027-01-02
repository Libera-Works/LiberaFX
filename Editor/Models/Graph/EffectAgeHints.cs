namespace LiberaFx.Models.Graph;

/// <summary>
/// #514: what the Problems list says about an Effect node whose effect reads the whole effect's time. That clock belongs to the effect
/// that the game plays, so for a node that starts late it does not begin at 0. No hint for a node that the graph's own On Start
/// starts at once: at the top of an effect the two clocks are the same there.
/// </summary>
internal static class EffectAgeHints
{
    public const string TextKey = "EffectNode.ReadsEffectAge";

    /// <param name="level">The graph that is shown.</param>
    /// <param name="root">Whether it is the effect's own graph. The On Start of a Spawnable Group comes later than the effect's.</param>
    public static IEnumerable<Guid> Of(GraphSnapshot level, bool root) =>
        level.Nodes.Where(node => EffectNodeSchema.TryRead(node) is not null && node.ChildGraph is { } effect && Reads(effect) && !(root && AtOnce(level, node.Id))).Select(node => node.Id);

    private static bool Reads(GraphSnapshot graph) => graph.Nodes.Any(node => node.Kind.Value == "EffectAge" ||
        node.Kind.Value == "CpuParticleEmitterInput" && graph.Connections.Any(edge => edge.SourceNodeId == node.Id && edge.SourcePortId == "time") ||
        node.ChildGraph is { } child && Reads(child));

    // Every Signal that starts the node comes from On Start, straight or through Sequence cards.
    private static bool AtOnce(GraphSnapshot level, Guid node)
    {
        var (kinds, seen) = (level.Nodes.ToDictionary(item => item.Id, item => item.Kind.Value), new HashSet<Guid>());
        bool FromStart(Guid id) => kinds[id] == "OnStart" ||
            kinds[id] == "Sequence" && (!seen.Add(id) ||
                level.Connections.Where(edge => edge.TargetNodeId == id).ToArray() is { Length: > 0 } before && before.All(edge => FromStart(edge.SourceNodeId)));
        var starts = level.Connections.Where(edge => edge.TargetNodeId == node && edge.TargetPortId == "spawn").ToArray();
        return starts.Length > 0 && starts.All(edge => FromStart(edge.SourceNodeId));
    }
}
