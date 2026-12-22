using LiberaFx.Services.Gpu;

namespace LiberaFx.Models.Graph;

/// <summary>
/// #369: what the Problems list says about an effect with "End automatically when idle" on that can end before the game's
/// Signal comes, or can never end. The switch means what it says; this only names what an author may not expect. No hint
/// when a Life Time or something that goes on emitting decides the end. Only the effect's own file is asked: in an Effect
/// node the rules are the same, and the effect around it cannot change them.
/// </summary>
internal static class IdleEndHints
{
    public static IEnumerable<(Guid NodeId, string TextKey)> Of(GraphSnapshot root)
    {
        if (!root.AutoDestroyWhenIdle || root.Nodes.Any(node => node.Kind.Value == "LifeTime")) yield break;
        var nodes = Scope(root).ToArray();
        var groups = nodes.Where(node => node.Kind == GraphNodeKind.SpawnableGroup).ToArray();
        var started = StartedAtOnce(root);
        if (nodes.Any(KeepsEmitting) || HasRateWire(root) ||
            nodes.Any(node => GpuParticleEditorService.IsGpu(node.Kind)) && GpuRootLifetime.Of(root) is { Unbounded.Count: > 0 } ||
            groups.Any(group => started.Contains(group.Id) && NeverEnds(group) && (EmitsInside(group) || LeadsOn(root, group)))) yield break;

        foreach (var group in groups)
            if (started.Contains(group.Id) && NeverEnds(group) && !EmitsInside(group) && !LeadsOn(root, group))
                yield return (group.Id, "Root.GroupNeverEnds");

        var works = groups.Length != 0 || nodes.Any(node => ParticleEmission.IsContainer(node.Kind));
        // A drawn thing without anything that ends (Direct Draw, Post Process Screen) stays until it is stopped.
        if (!works && nodes.Any(node => DirectDrawSchema.IsNode(node.Kind) || node.Kind.Value == "PostProcessScreen")) yield break;
        var signals = root.Nodes.Where(node => node.Kind.Value == "InputSignal" && root.Connections.Any(edge => edge.SourceNodeId == node.Id)).ToArray();
        foreach (var signal in signals) yield return (signal.Id, "Root.EndsBeforeSignal");
        if (!works && signals.Length == 0 && root.Nodes.FirstOrDefault(node => node.Kind.Value is "OutputProperty" or "OutputSignal") is { } output)
            yield return (output.Id, "Root.OnlyValues");
    }

    // The nodes of one scope: its own and those of its Graph Groups.
    private static IEnumerable<GraphNodeSnapshot> Scope(GraphSnapshot graph) => graph.Nodes.SelectMany(node =>
        node.Kind == GraphNodeKind.GraphGroup && node.ChildGraph is { } child ? Scope(child).Prepend(node) : [node]);

    private static bool KeepsEmitting(GraphNodeSnapshot node) => ParticleEmission.IsContainer(node.Kind) && !ParticleEmission.EndsWithItsEvents(node.ChildGraph);
    private static bool HasRateWire(GraphSnapshot graph) => graph.Connections.Any(edge => edge.TargetPortId is "rate" or "spawnRate");

    // An ordinary Spawnable Group (an Effect node ends by the rules of its effect) that has no Life Time and no Force.
    private static bool NeverEnds(GraphNodeSnapshot group) => EffectNodeSchema.Read(group) is null && group.ChildGraph is { } graph &&
        graph.Nodes.All(node => node.Kind.Value != "LifeTime") && !Everything(graph).Any(node => node.Kind.Value is "ForceCurrent" or "ForceEffect");

    private static bool EmitsInside(GraphNodeSnapshot group) => group.ChildGraph is { } graph && Everything(graph).Any(node =>
        ParticleEmission.IsContainer(node.Kind) && !(ParticleEmission.TryStaticDefaults(node.ChildGraph, out var rate, out _) && rate == 0));

    // Its Destroy or an output Signal starts something, and it does not listen to its owner's end: it is waited for.
    private static bool LeadsOn(GraphSnapshot root, GraphNodeSnapshot group) =>
        group.ChildGraph!.Nodes.All(node => node.Kind.Value != "OwnerDestroy") && root.Connections.Any(edge => edge.SourceNodeId == group.Id);

    private static IEnumerable<GraphNodeSnapshot> Everything(GraphSnapshot graph) =>
        graph.Nodes.SelectMany(node => node.ChildGraph is { } child ? Everything(child).Prepend(node) : [node]);

    private static HashSet<Guid> StartedAtOnce(GraphSnapshot root)
    {
        var found = root.Nodes.Where(node => node.Kind.Value == "OnStart").Select(node => node.Id).ToHashSet();
        var groups = root.Nodes.Where(node => node.Kind == GraphNodeKind.SpawnableGroup).Select(node => node.Id).ToHashSet();
        for (var added = true; added;)
            added = root.Connections.Count(edge => found.Contains(edge.SourceNodeId) && !groups.Contains(edge.SourceNodeId) && found.Add(edge.TargetNodeId)) > 0;
        return found;
    }
}
