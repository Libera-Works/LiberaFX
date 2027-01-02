using System.Text.Json;
using System.Text.Json.Serialization;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Models.Project;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Preview;
using LiberaFx.Tests;
using LiberaFx.ViewModels.Graph;

// #369: the switch "End automatically when idle" alone says whether an effect waits for a Signal of the game. Off: after 1 s
// the effect is still there and the Signal does its work. On: it ends as soon as nothing is left to do. In both cases an
// Effect node does what the effect does alone.
internal static class WaitForSignalTests
{
    private const int FireStep = 60;

    public static void Run(string library)
    {
        var folder = Path.Combine(Path.GetTempPath(), "LiberaFx-wait-" + Guid.NewGuid().ToString("N"));
        Directory.CreateDirectory(folder);
        var wrong = new List<string>();
        try
        {
            foreach (var (name, graph, before, after, on) in new[]
            {
                ("to the root, which starts a group", Root(), 0u, 3u, new Played(0, 0, 0, false)),
                // It begins to end at once, and waits for the group, which has no Life Time.
                ("to a running group, which starts a group", Group(), 0u, 3u, new Played(null, 0, 0, false)),
                // A rate that the graph works out may become positive at any time: such particles are never idle.
                ("to the burst of particles", Burst(), 0u, 3u, new Played(null, 0, 3, true)),
                // Its particles live, so the Signal comes in time; then nothing is left.
                ("to a CPU Particle Input Signal", Particles(), 3u, 0u, new Played(FireStep, 3, 0, true)),
                ("to an Output Signal, nothing else in the effect", OnlySignals(), 0u, 0u, new Played(1, 0, 0, false))
            })
            foreach (var idle in new[] { false, true })
            {
                var effect = (graph with { AutoDestroyWhenIdle = idle }).Alike();
                var path = Path.Combine(folder, "waits.lfxproj");
                Write(path, effect);
                var node = EffectNodeAssets.CreateNode(EffectNodeAssets.Load(path), null, null, 0, 0);
                var (alone, inside) = (Play(effect, null, library), Play(Around(node), node.Id, library));
                var title = $"{name}, switch {(idle ? "on" : "off")}";
                Console.WriteLine($"{title}: alone {alone}; in an Effect node {inside}");
                if (alone with { Taken = null } != inside) wrong.Add($"{title}: alone {alone}, in an Effect node {inside}");
                if (!idle && alone != new Played(null, before, after, true)) wrong.Add($"{title}: it does not wait for the Signal: {alone}");
                if (idle && alone != on) wrong.Add($"{title}: {alone} and not {on}");
            }
        }
        finally { Directory.Delete(folder, true); }
        LifeTimes(wrong, library);
        Hints(wrong);
        LeftEmpty(wrong);
        if (wrong.Count != 0) throw new InvalidOperationException(string.Join("\n", wrong));
        Console.WriteLine("Waiting for a Signal passed.");
    }

    // The step it ends in; the particles just before the Signal and three steps after it; whether the effect itself took the
    // Signal (null in an Effect node, where the effect around takes it).
    private sealed record Played(int? End, uint Before, uint After, bool? Taken)
    {
        public override string ToString() => $"{(End is { } step ? $"ends in step {step}" : "stays")}, particles {Before} -> {After}{(Taken == false ? ", refuses the Signal" : "")}";
    }

    private static Played Play(GraphSnapshot graph, Guid? node, string library)
    {
        using var session = new EditorNativeHostSession(SpawnableGroupPackage.Compile(graph), library);
        var fire = graph.Nodes.Single(item => GraphNodeDefinition.Find(item.Kind)?.TypeName == "InputSignal").Id;
        int? end = null;
        var (before, after, taken) = (0u, 0u, false);
        for (var step = 0; step <= 2 * FireStep; step++)
        {
            if (step == FireStep)
            {
                before = (uint)session.ReadStatistics().CpuParticles;
                taken = session.RootVisible && session.TrySendSignal(fire) == 0; // an effect that is ending takes none
            }
            if (!session.RootVisible) break;
            session.Advance(step / 60.0, step == 0 ? 0 : 1 / 60.0);
            if (step == FireStep + 3) after = (uint)session.ReadStatistics().CpuParticles;
            if (end is null && (node is { } id ? session.Events.Any(item => item.ContainerId == id && item.Kind == 3) : !session.RootVisible)) end = step;
        }
        return new(end, before, after, node is null ? taken : null);
    }

    // The effect's own Life Time (0.5 s, step 30) ends it whichever way the switch stands, alone and in an Effect node alike.
    private static void LifeTimes(List<string> wrong, string library)
    {
        foreach (var (name, graph, end) in new (string, GraphSnapshot, int?)[]
        {
            ("only Signals", OnlySignals(), 30),
            ("rain", new([System(0, false, rate: 30)], []), null), // when its last particle is gone
            ("a burst", new([System(3, false)], []), null)
        })
        foreach (var idle in new[] { false, true })
        {
            var life = FinishFixtures.Node("LifeTime", FinishFixtures.Parameter("seconds", "float", 0.5));
            var effect = (graph with { Nodes = [.. graph.Nodes, life], AutoDestroyWhenIdle = idle }).Alike();
            var folder = Directory.CreateTempSubdirectory("liberafx-life-").FullName;
            try
            {
                var path = Path.Combine(folder, "life.lfxproj");
                Write(path, effect);
                var alone = EffectNodeEndTests.Alone(effect, library);
                var inside = EffectNodeEndTests.Inside(EffectNodeAssets.Load(path), library);
                Console.WriteLine($"Life Time, {name}, switch {(idle ? "on" : "off")}: alone {alone}, in an Effect node {inside}");
                if (alone is null or < 30 || alone != inside || end is { } step && alone != step)
                    wrong.Add($"Life Time, {name}, switch {(idle ? "on" : "off")}: alone {alone}, in an Effect node {inside}");
            }
            finally { Directory.Delete(folder, true); }
        }
    }

    // The Problems list: which node has which hint, with the switch on. Off, or with a Life Time, there is none.
    private static void Hints(List<string> wrong)
    {
        var (root, group, only) = (Root(), Group(), OnlySignals());
        var outer = group.Nodes.Single(node => node.Name == "outer");
        var finite = outer with { ChildGraph = outer.ChildGraph! with { Nodes = [.. outer.ChildGraph.Nodes, FinishFixtures.Node("LifeTime")] } };
        GraphSnapshot With(GraphSnapshot graph, GraphNodeSnapshot node) => graph with { Nodes = [.. graph.Nodes.Where(item => item.Id != node.Id), node] };
        var values = new GraphSnapshot([FinishFixtures.Node("OutputProperty", FinishFixtures.Parameter("name", "string", "Heat"))], []);
        Check("a Signal that starts a group", root, "InputSignal Root.EndsBeforeSignal");
        Check("a group without a Life Time", group, "SpawnableGroup Root.GroupNeverEnds, InputSignal Root.EndsBeforeSignal");
        Check("the group has a Life Time", With(group, finite), "InputSignal Root.EndsBeforeSignal");
        Check("only Signals", only, "InputSignal Root.EndsBeforeSignal");
        Check("only values", values, "OutputProperty Root.OnlyValues");
        Check("particles with a Burst input", Burst(), "");
        Check("rain beside it", With(root, System(0, false, rate: 30)), "");
        Check("a Life Time of the effect", With(root, FinishFixtures.Node("LifeTime")), "");
        if (IdleEndHints.Of(root with { AutoDestroyWhenIdle = false }).Any()) wrong.Add("hints with the switch off");
        var workspace = new GraphWorkspaceViewModel(new UndoRedoManager());
        workspace.InitializeFromSnapshot(only with { AutoDestroyWhenIdle = true });
        if (workspace.TypeProblems is not [{ Node.Name: var named, Message: var message }] || !message.StartsWith(named, StringComparison.Ordinal))
            wrong.Add("the Problems list does not show the hint");
        workspace.AutoDestroyWhenIdle = false;
        if (workspace.TypeProblems.Count != 0) wrong.Add("the hint stays in the Problems list after the switch is turned off");
        void Check(string name, GraphSnapshot graph, string expected)
        {
            var found = string.Join(", ", IdleEndHints.Of(graph with { AutoDestroyWhenIdle = true }).Select(hint =>
                $"{GraphNodeDefinition.Find(graph.Nodes.Single(node => node.Id == hint.NodeId).Kind)!.TypeName} {hint.TextKey}"));
            if (found != expected) wrong.Add($"hints, {name}: '{found}' and not '{expected}'");
        }
    }

    // A group that nothing can end and that is empty after its burst has a note, on every level; a group that is meant to stay has none.
    private static void LeftEmpty(List<string> wrong)
    {
        GraphNodeSnapshot Node(string type) => FinishFixtures.Node(type);
        GraphNodeSnapshot Around(string name, params GraphNodeSnapshot[] nodes) => Named("SpawnableGroup", name) with { ChildGraph = new(nodes, []) };
        GraphSnapshot Effect(params GraphNodeSnapshot[] nodes) => new(nodes, []) { AutoDestroyWhenIdle = false };
        GraphSnapshot Forced(bool delayed)
        {
            var (hit, wait, force) = (Named("SpawnInputSignal", "Hit"), Node("Delay"), Node("ForceCurrent"));
            var start = delayed ? Node("OnStart") : hit;
            var forces = GraphNodeDefinition.Find(force.Kind)!.InputPorts![0].Id;
            GraphConnectionSnapshot[] wires = delayed ? [new(start.Id, wait.Id, "signal", "then"), new(wait.Id, force.Id, forces, "then")] : [new(hit.Id, force.Id, forces, "then")];
            return Effect(Around("sparks") with { ChildGraph = new(delayed ? [System(3, false), start, wait, force] : [System(3, false), hit, force], wires) });
        }
        var burst = Around("sparks", System(3, false));
        Check("a burst alone", Effect(burst), "sparks");
        Check("a burst with a Life Time", Effect(Around("sparks", System(3, false), Node("LifeTime"))), "");
        Check("a Signal to Force Current", Forced(delayed: false), "");
        Check("a Delay to Force Current", Forced(delayed: true), "");
        Check("a Force Effect elsewhere", Effect(burst, Node("ForceEffect")), "");
        Check("rain", Effect(Around("rain", System(0, false, rate: 30))), "");
        Check("a Direct Draw", Effect(Around("model", System(3, false), Node("DirectDraw"))), "");
        Check("a Field", Effect(Around("wind", System(3, false), new(Guid.NewGuid(), new("WorldFieldPublishAttractor"), "attractor", 0, 0, "Float", GraphPortCategory.Parameter))), "");
        Check("waits for a Signal", Effect(Around("waits", System(3, false), Named("SpawnInputSignal", "Hit"))), "");
        Check("one in the other", Effect(Around("outer", System(3, false), burst)), "outer, outer/sparks");
        Check("a burst beside rain", Effect(Around("outer", System(0, false, rate: 30), burst)), "outer/sparks");
        Check("in a Graph Group", Effect(Named("GraphGroup", "folder") with { ChildGraph = new([burst], []) }), "folder/sparks");
        var file = Path.Combine(Directory.CreateTempSubdirectory("liberafx-empty-").FullName, "inner.lfxproj");
        try
        {
            Write(file, Effect(burst));
            Check("an Effect node", Effect(EffectNodeAssets.CreateNode(EffectNodeAssets.Load(file), null, null, 0, 0)), "");
        }
        finally { Directory.Delete(Path.GetDirectoryName(file)!, true); }

        // The Problems list: on the card at each level, without a frame of an error, and one note when the switch says it already.
        var workspace = new GraphWorkspaceViewModel(new UndoRedoManager());
        workspace.InitializeFromSnapshot(Effect(Around("outer", System(0, false, rate: 30), burst)));
        if (workspace.TypeProblems is not [{ Node: { Name: "outer", DiagnosticToolTip: null }, Message: var above }] || !above.StartsWith("sparks", StringComparison.Ordinal)) wrong.Add("left empty: the level above");
        workspace.TypeProblems.FirstOrDefault()?.SelectCommand.Execute(null);
        if (workspace.Nodes.All(node => node.Name != "sparks") || workspace.TypeProblems is not [{ Node.Name: "sparks" }]) wrong.Add("left empty: the level itself");
        var start = Node("OnStart");
        workspace = new GraphWorkspaceViewModel(new UndoRedoManager());
        var silent = Around("silent", System(0, false));
        workspace.InitializeFromSnapshot(new([start, silent], [new(start.Id, silent.Id, "spawn", "then")]) { AutoDestroyWhenIdle = true });
        if (workspace.TypeProblems.Count(problem => problem.Node.Name == "silent") != 1) wrong.Add($"left empty: {workspace.TypeProblems.Count} notes for one group");

        void Check(string name, GraphSnapshot graph, string expected)
        {
            var found = string.Join(", ", IdleEndHints.StayEmpty(graph).Select(item =>
            {
                var (names, level) = ("", graph);
                foreach (var id in item.ParentPath) { var node = level.Nodes.Single(node => node.Id == id); names += node.Name + "/"; level = node.ChildGraph!; }
                return names + item.Group.Name;
            }));
            if (found != expected) wrong.Add($"left empty, {name}: '{found}' and not '{expected}'");
        }
    }

    private static GraphSnapshot OnlySignals()
    {
        var (go, done) = (Go(), FinishFixtures.Node("OutputSignal", FinishFixtures.Parameter("name", "string", "Done")));
        return new([go, done], [new(go.Id, done.Id, "signal", "then")]);
    }

    private static GraphSnapshot Root()
    {
        var (go, group) = (Go(), Named("SpawnableGroup", "sparks") with { ChildGraph = new([System(3, false)], []) });
        return new([go, group], [new(go.Id, group.Id, "spawn", "then")]);
    }

    private static GraphSnapshot Group()
    {
        var (go, start, hit) = (Go(), FinishFixtures.Node("OnStart"), Named("SpawnInputSignal", "Hit"));
        var sparks = Named("SpawnableGroup", "sparks") with { ChildGraph = new([System(3, false)], []) };
        var outer = Named("SpawnableGroup", "outer") with { ChildGraph = new([hit, sparks], [new(hit.Id, sparks.Id, "spawn", "then")]) };
        return new([go, start, outer], [new(start.Id, outer.Id, "spawn", "then"), new(go.Id, outer.Id, SpawnableGroupSchema.PortId(hit.Id), "then")]);
    }

    private static GraphSnapshot Burst()
    {
        var (go, system) = (Go(), System(0, true));
        return new([go, system], [new(go.Id, system.Id, ParticleEmission.PortId(ParticleEmission.DerivedId(system.Id, "burstSignal")), "then")]);
    }

    // The Signal sets the age of what lives past every life.
    private static GraphSnapshot Particles()
    {
        var (go, system) = (Go(), System(3, false));
        var (input, over) = (FinishFixtures.Node("CpuParticleInputSignal"), FinishFixtures.Node("CpuParticleSetAge", FinishFixtures.Parameter("value", "float", 1000d)));
        var update = Stage(system, "CpuParticleUpdate");
        system = With(system, update with { ChildGraph = new([.. update.ChildGraph!.Nodes, input, over], [.. update.ChildGraph.Connections, new(input.Id, over.Id, "signal")]) });
        return new([go, system], [new(go.Id, system.Id, CpuParticleSchema.PortId(input.Id), "then")]);
    }

    // A CPU particle container with a life of 1.5 s: `burst` at its start, or 3 with a Signal.
    internal static GraphNodeSnapshot System(int burst, bool withSignal, double rate = 0, double seconds = 1.5)
    {
        var system = FinishFixtures.Node("CpuParticle");
        system = system with { ChildGraph = CpuParticleSchema.CreateChild(system.Kind) };
        var emission = ParticleEmission.Stage(system.ChildGraph)?.Id;
        system = system with
        {
            ChildGraph = system.ChildGraph with
            {
                Nodes = [.. system.ChildGraph.Nodes.Where(node => node.Id != emission), ParticleEmission.Create(system.Id, rate, burst, 3, withSignal)],
                Connections = [.. system.ChildGraph.Connections.Where(edge => edge.SourceNodeId != emission && edge.TargetNodeId != emission)]
            }
        };
        var draw = Stage(system, "CpuParticleSpriteDraw");
        system = With(system, draw with { Parameters = [FinishFixtures.Parameter("assetPath", "string", "builtin:white")] });
        var spawn = Stage(system, "CpuParticleSpawn");
        var entry = spawn.ChildGraph!.Nodes.Single(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleStageEvent");
        var life = FinishFixtures.Node("CpuParticleSetLife", FinishFixtures.Parameter("value", "float", seconds));
        return With(system, spawn with { ChildGraph = new([entry, life], [new(entry.Id, life.Id, "signal", "then")]) });
    }

    private static GraphNodeSnapshot Stage(GraphNodeSnapshot system, string name) => system.ChildGraph!.Nodes.Single(node => CpuParticleSchema.Name(node.Kind) == name);
    private static GraphNodeSnapshot With(GraphNodeSnapshot system, GraphNodeSnapshot stage) =>
        system with { ChildGraph = system.ChildGraph! with { Nodes = [.. system.ChildGraph.Nodes.Select(node => node.Id == stage.Id ? stage : node)] } };
    private static GraphNodeSnapshot Named(string kind, string name) => FinishFixtures.Node(kind) with { Name = name };
    private static GraphNodeSnapshot Go() => FinishFixtures.Node("InputSignal", FinishFixtures.Parameter("name", "string", "Go"));

    // On Start starts the effect; the game's Signal goes into its pin.
    private static GraphSnapshot Around(GraphNodeSnapshot effect)
    {
        var (start, go) = (FinishFixtures.Node("OnStart"), Go());
        var pin = SpawnableGroupSchema.Effective(GraphNodeDefinition.Find(effect.Kind)!, effect.ChildGraph).InputPorts!.Single(port => port.Name == "Go").Id;
        return new GraphSnapshot([start, go, effect], [new(start.Id, effect.Id, "spawn", "then"), new(go.Id, effect.Id, pin, "then")]) { AutoDestroyWhenIdle = false }.Alike();
    }

    internal static void Write(string path, GraphSnapshot graph) => File.WriteAllBytes(path, SavedGraph.Bytes(graph));
}
