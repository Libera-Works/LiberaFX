using LiberaFx.Converter.Cpu;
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
    /// <summary>#393: why something at the effect's root may go on for ever.</summary>
    public enum Cause { Rate, Game, Loop, Signal, Group, Gpu, Draw, Stays }

    /// <summary>A node that keeps the effect from ending by itself, and the Graph Groups it is in.</summary>
    public sealed record GoingOn(IReadOnlyList<Guid> ParentPath, GraphNodeSnapshot Node, Cause Cause);

    /// <summary>
    /// What may go on in an effect without a Life Time: with "End automatically when idle" on it ends by itself when this is
    /// empty. That an effect waits for the game is a design of its own, so the inspector says this beside the switch, and the
    /// Problems list only has an effect that nothing but a loop of its own keeps (<see cref="Of"/>).
    /// </summary>
    public static IReadOnlyList<GoingOn> GoesOn(GraphSnapshot root)
    {
        var places = new Dictionary<Guid, (Guid[] Path, GraphNodeSnapshot Node)>();
        void Place(GraphSnapshot graph, Guid[] path)
        {
            foreach (var node in graph.Nodes)
            {
                places[node.Id] = (path, node);
                if (node.Kind == GraphNodeKind.GraphGroup && node.ChildGraph is { } child) Place(child, [.. path, node.Id]);
                if (ParticleEmission.Stage(node.ChildGraph) is { ChildGraph: { } emission } stage) Place(emission, [.. path, node.Id, stage.Id]);
            }
        }
        Place(root, []);
        var found = new List<GoingOn>();
        void Add(Guid id, Cause cause)
        {
            if (places.TryGetValue(id, out var place) && found.All(item => item.Node.Id != id)) found.Add(new(place.Path, place.Node, cause));
        }

        foreach (var item in EmissionEnds.Of(root))
            Add(item.Reason.Id, item.Reason.Id == item.ParticleId ? Cause.Rate : item.Reason.Kind.Value switch
            {
                "InputSignal" => Cause.Game,
                "LoopClock" => Cause.Loop,
                _ => Cause.Signal
            });
        var nodes = Scope(root).ToArray();
        foreach (var edge in root.Connections.Where(edge => edge.TargetPortId is "rate" or "spawnRate")) Add(edge.TargetNodeId, Cause.Rate);
        if (nodes.Any(node => (GpuParticleEditorService.IsGpu(node.Kind) || RunsOnSetting.IsOnGpu(node))) && GpuRootLifetime.InEditor(root) is { } life)
            foreach (var program in life.Unbounded) Add(program.NodeId, Cause.Gpu);
        foreach (var node in nodes.Where(node => ParticleEmission.IsContainer(node.Kind) && ParticleStaySetting.Stays(node))) Add(node.Id, Cause.Stays);
        foreach (var group in nodes.Where(node => node.Kind == GraphNodeKind.SpawnableGroup))
        {
            if (LeadsOn(root, group) && Leads(root, group.Id, group.Id)) Add(group.Id, Cause.Loop);
            else if (NeverEnds(group) || EffectNodeSchema.TryRead(group) is not null && group.ChildGraph is { } effect &&
                     effect.Nodes.All(node => node.Kind.Value != "LifeTime") && (!effect.EndWhenIdle || GoesOn(effect).Count != 0)) Add(group.Id, Cause.Group);
        }
        if (found.Count == 0 && !nodes.Any(node => node.Kind == GraphNodeKind.SpawnableGroup || ParticleEmission.IsContainer(node.Kind)))
            foreach (var node in nodes.Where(IsDrawn)) Add(node.Id, Cause.Draw);
        return found;
    }

    private static bool IsDrawn(GraphNodeSnapshot node) => DirectDrawSchema.IsNode(node.Kind) || PostProcessModules.Draws(node);

    // Whether a wire leads from one node to the other, through any number of nodes.
    private static bool Leads(GraphSnapshot graph, Guid from, Guid to)
    {
        var (seen, open) = (new HashSet<Guid>(), new Stack<Guid>([from]));
        while (open.TryPop(out var id))
            foreach (var edge in graph.Connections.Where(edge => edge.SourceNodeId == id))
                if (edge.TargetNodeId == to) return true;
                else if (seen.Add(edge.TargetNodeId)) open.Push(edge.TargetNodeId);
        return false;
    }

    public static IEnumerable<(Guid NodeId, string TextKey)> Of(GraphSnapshot root)
    {
        if (!root.AutoDestroyWhenIdle || root.Nodes.Any(node => node.Kind.Value == "LifeTime")) yield break;
        // #393: nothing from the game can come, and only a loop inside keeps the effect: its author expects an end.
        if (!Scope(root).Any(node => node.Kind.Value is "InputSignal" or "OwnerDiscontinuity") &&
            GoesOn(root) is { Count: not 0 } goesOn && goesOn.All(item => item.Cause == Cause.Loop))
        {
            var loop = goesOn[0];
            yield return (loop.ParentPath.Count == 0 ? loop.Node.Id : loop.ParentPath[0], "Root.LoopNeverEnds");
            yield break;
        }
        var nodes = Scope(root).ToArray();
        var groups = nodes.Where(node => node.Kind == GraphNodeKind.SpawnableGroup).ToArray();
        var started = StartedAtOnce(root);
        if (EmissionEnds.Of(root).Count != 0 || HasRateWire(root) ||
            nodes.Any(node => (GpuParticleEditorService.IsGpu(node.Kind) || RunsOnSetting.IsOnGpu(node))) && GpuRootLifetime.InEditor(root) is { Unbounded.Count: > 0 } ||
            groups.Any(group => started.Contains(group.Id) && NeverEnds(group) && (EmitsInside(group) || LeadsOn(root, group)))) yield break;

        foreach (var group in groups)
            if (started.Contains(group.Id) && NeverEnds(group) && !EmitsInside(group) && !LeadsOn(root, group))
                yield return (group.Id, "Root.GroupNeverEnds");

        var works = groups.Length != 0 || nodes.Any(node => ParticleEmission.IsContainer(node.Kind));
        // A drawn thing without anything that ends (Direct Draw) stays until it is stopped.
        if (!works && nodes.Any(IsDrawn)) yield break;
        var signals = root.Nodes.Where(node => node.Kind.Value == "InputSignal" && root.Connections.Any(edge => edge.SourceNodeId == node.Id)).ToArray();
        foreach (var signal in signals) yield return (signal.Id, "Root.EndsBeforeSignal");
        if (!works && signals.Length == 0 && root.Nodes.FirstOrDefault(node => node.Kind.Value is "OutputProperty" or "OutputSignal") is { } output)
            yield return (output.Id, "Root.OnlyValues");
    }

    public const string LeftEmptyKey = "Root.GroupLeftEmpty";

    /// <summary>A Spawnable Group whose instances stay for good with nothing in them, and the nodes that it is in.</summary>
    public sealed record LeftEmpty(IReadOnlyList<Guid> ParentPath, GraphNodeSnapshot Group);

    /// <summary>
    /// The groups, at every level of the effect, that nothing in the graph can end and that are empty once their particles are gone: most
    /// likely a forgotten Life Time. The runtime never ends an instance by itself. A group that goes on emitting, draws something, holds a
    /// Field or listens to a Signal is meant to stay, and nothing is said about it. An Effect node is not asked: its own file is.
    /// </summary>
    public static IReadOnlyList<LeftEmpty> StayEmpty(GraphSnapshot root)
    {
        var found = new List<LeftEmpty>();
        if (!Everything(root).Any(node => node.Kind.Value == "ForceEffect")) Visit(root, []);
        return found;

        void Visit(GraphSnapshot graph, Guid[] path)
        {
            if (ForcesItself(graph)) return; // it may take what is in it along
            foreach (var node in graph.Nodes)
            {
                if (node.ChildGraph is not { } child || node.Kind != GraphNodeKind.GraphGroup && !IsOrdinary(node)) continue;
                if (IsOrdinary(node) && IsLeftEmpty(child)) found.Add(new(path, node));
                Visit(child, [.. path, node.Id]);
            }
        }
    }

    /// <summary>Whether there is a group to ask about at all, here or deeper.</summary>
    public static bool HasGroup(GraphSnapshot graph) => Everything(graph).Any(IsOrdinary);

    private static readonly HashSet<string> Listens = ["SpawnInputSignal", "InputSignal", "LoopClock", "OwnerDestroy", "OwnerDiscontinuity"];

    private static bool IsOrdinary(GraphNodeSnapshot node) => node.Kind == GraphNodeKind.SpawnableGroup && EffectNodeSchema.TryRead(node) is null;

    private static bool IsLeftEmpty(GraphSnapshot graph)
    {
        var nodes = Scope(graph).ToArray();
        return nodes.All(node => node.Kind.Value != "LifeTime" && !Listens.Contains(node.Kind.Value) && !IsDrawn(node) && !WorldFieldTable.IsFieldKind(node.Kind.Value)) &&
            !ForcesItself(graph) && nodes.Any(node => ParticleEmission.IsContainer(node.Kind) || node.Kind == GraphNodeKind.SpawnableGroup) &&
            // A group inside that is left empty too is no reason to stay.
            GoesOn(graph).All(item => item.Cause == Cause.Group && IsOrdinary(item.Node) && IsLeftEmpty(item.Node.ChildGraph!));
    }

    // Whether an instance of this graph can end itself. A Force Current in a group inside ends only that group.
    private static bool ForcesItself(GraphSnapshot graph) => graph.Nodes.Any(node => node.Kind.Value is "ForceCurrent" or "ForceEffect" ||
        node.Kind != GraphNodeKind.SpawnableGroup && node.ChildGraph is { } child && ForcesItself(child));

    // The nodes of one scope: its own and those of its Graph Groups.
    private static IEnumerable<GraphNodeSnapshot> Scope(GraphSnapshot graph) => graph.Nodes.SelectMany(node =>
        node.Kind == GraphNodeKind.GraphGroup && node.ChildGraph is { } child ? Scope(child).Prepend(node) : [node]);

    private static bool HasRateWire(GraphSnapshot graph) => graph.Connections.Any(edge => edge.TargetPortId is "rate" or "spawnRate");

    // An ordinary Spawnable Group (an Effect node ends by the rules of its effect) that has no Life Time and no Force.
    private static bool NeverEnds(GraphNodeSnapshot group) => EffectNodeSchema.TryRead(group) is null && group.ChildGraph is { } graph &&
        graph.Nodes.All(node => node.Kind.Value != "LifeTime") && !Everything(graph).Any(node => node.Kind.Value is "ForceCurrent" or "ForceEffect");

    private static bool EmitsInside(GraphNodeSnapshot group) => group.ChildGraph is { } graph && Everything(graph).Any(node =>
        ParticleEmission.IsContainer(node.Kind) && !(ParticleEmission.TryStaticDefaults(node.ChildGraph, out var rate, out _) && rate == 0));

    // Its Destroy or an output Signal starts something, and it does not listen to its owner's end: it is waited for.
    private static bool LeadsOn(GraphSnapshot root, GraphNodeSnapshot group) =>
        group.ChildGraph?.Nodes.All(node => node.Kind.Value != "OwnerDestroy") == true && root.Connections.Any(edge => edge.SourceNodeId == group.Id);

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
