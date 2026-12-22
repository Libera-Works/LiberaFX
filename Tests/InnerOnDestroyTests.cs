using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;
using LiberaFx.Models.Commands;
using LiberaFx.Services.Preview;
using LiberaFx.ViewModels.Graph;
using LiberaFx.Tests;

// #369 R4: On Destroy inside a Spawnable Group and in an effect played by an Effect node.
internal static class InnerOnDestroyTests
{
    private const double Life = 0.5, Wait = 0.2, After = 0.3;

    public static void Run(string library)
    {
        Placement();
        InGroup(library);
        InEffectNode(library);
        ReachesAnOwnerThatIsOver(library);
        ReachesAnOwnerInItsLastStep(library);
        Console.WriteLine("On Destroy inside groups passed.");
    }

    private static void Placement()
    {
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        graph.CreateNode(new("OnDestroy"));
        Refused(graph, "a second one at the root");
        var group = graph.CreateNode(GraphNodeKind.SpawnableGroup);
        Require(graph.EnterGraph(group), "Cannot enter the group.");
        graph.CreateNode(new("OnDestroy"));
        Refused(graph, "a second one in a group");
        var inner = graph.CreateNode(GraphNodeKind.GraphGroup);
        Require(graph.EnterGraph(inner), "Cannot enter the Graph Group.");
        Refused(graph, "one in a Graph Group");
    }

    private static void Refused(GraphWorkspaceViewModel graph, string what)
    {
        try { graph.CreateNode(new("OnDestroy")); }
        catch (InvalidOperationException) { return; }
        throw new InvalidOperationException($"On Destroy: {what} must be refused.");
    }

    // The group's On Destroy sends "gone" and, after a Delay, spawns an inner group; its Destroy waits for that one.
    private static GraphSnapshot Group(out GraphNodeSnapshot group)
    {
        var last = FinishFixtures.Node("SpawnableGroup") with { Name = "last", ChildGraph = new([Seconds("LifeTime", After)], []) };
        var (ended, both, delay) = (FinishFixtures.Node("OnDestroy"), FinishFixtures.Node("Sequence", FinishFixtures.Parameter("outputs", "int", 2)), Seconds("Delay", Wait));
        var gone = FinishFixtures.Node("SpawnOutputSignal") with { Name = "gone" };
        group = FinishFixtures.Node("SpawnableGroup") with
        {
            Name = "group", ChildGraph = new([Seconds("LifeTime", Life), ended, both, delay, last, gone],
                [new(ended.Id, both.Id, "signal", "then"), new(both.Id, gone.Id, "signal", "then_0"), new(both.Id, delay.Id, "signal", "then_1"),
                    new(delay.Id, last.Id, "spawn", "then")])
        };
        var (start, heard) = (FinishFixtures.Node("OnStart"), FinishFixtures.Signal("gone"));
        return new([start, group, heard], [new(start.Id, group.Id, "spawn", "then"),
            new(group.Id, heard.Id, "signal", SpawnableGroupSchema.OutputPortId(gone.Id))]) { AutoDestroyWhenIdle = true };
    }

    private static void InGroup(string library)
    {
        var graph = Group(out var group);
        var package = SpawnableGroupPackage.Compile(graph);
        Require(package.Templates.Count(item => item.OnDestroyNodeId is not null) == 1 && package.OnDestroyNodeId is null, "One template has an On Destroy.");
        Require(SpawnableGroupPackageBinary.Deserialize(SpawnableGroupPackageBinary.Serialize(package)).Templates.Select(item => item.OnDestroyNodeId)
            .SequenceEqual(package.Templates.Select(item => item.OnDestroyNodeId)), "On Destroy survives the package.");
        using (var session = new EditorNativeHostSession(package, library))
        {
            var heard = Listen(session, 120, group.Id);
            Require(heard.SequenceEqual([("gone", 30), ("destroyed", 60)]), $"On Destroy, its Delay and its group, then Destroy: {string.Join(", ", heard)}.");
            Require(!session.RootVisible, "The effect ends after them.");
        }
        using (var session = new EditorNativeHostSession(package, library))
        {
            Require(Listen(session, 10, group.Id).Count == 0, "Nothing before the end.");
            session.Stop();
            Require(session.GameIoEvents.Count == 0, "Stop sends no On Destroy.");
        }
    }

    // The owner's Life Time is over before the inner group's. Owner Destroy (at the owner's end) and On Destroy (at its own) still
    // reach the owner's graph, whose Delay runs, and the owner's Destroy waits for all of it.
    private static void ReachesAnOwnerThatIsOver(string library)
    {
        var (told, over, both) = (FinishFixtures.Node("OwnerDestroy"), FinishFixtures.Node("OnDestroy"), FinishFixtures.Node("SpawnOutputSignal") with { Name = "both" });
        var inner = FinishFixtures.Node("SpawnableGroup") with
        {
            Name = "inner", ChildGraph = new([Seconds("LifeTime", Life + 0.4), told, over, both], [new(told.Id, both.Id, "signal", "then"), new(over.Id, both.Id, "signal", "then")])
        };
        var (begin, delay, late) = (FinishFixtures.Node("OnStart"), Seconds("Delay", Wait), FinishFixtures.Node("SpawnOutputSignal") with { Name = "late" });
        var outer = FinishFixtures.Node("SpawnableGroup") with
        {
            Name = "outer", ChildGraph = new([Seconds("LifeTime", Life), begin, inner, delay, late], [new(begin.Id, inner.Id, "spawn", "then"),
                new(inner.Id, delay.Id, "signal", SpawnableGroupSchema.OutputPortId(both.Id)), new(delay.Id, late.Id, "signal", "then")])
        };
        var (start, heard) = (FinishFixtures.Node("OnStart"), FinishFixtures.Signal("late"));
        using var session = new EditorNativeHostSession(SpawnableGroupPackage.Compile(new([start, outer, heard], [new(start.Id, outer.Id, "spawn", "then"),
            new(outer.Id, heard.Id, "signal", SpawnableGroupSchema.OutputPortId(late.Id))]) { AutoDestroyWhenIdle = true }), library);
        var actual = Listen(session, 90, outer.Id);
        Require(actual.SequenceEqual([("late", 42), ("late", 66), ("destroyed", 66)]), $"Signals to an owner that is over: {string.Join(", ", actual)}.");
        Require(!session.RootVisible, "The effect ends after them.");
    }

    // A Delay keeps the owner until step 36, past its Life Time; in that very step a Delay of the inner group sends its Signal.
    private static void ReachesAnOwnerInItsLastStep(string library)
    {
        var (innerStart, innerDelay, output) = (FinishFixtures.Node("OnStart"), Seconds("Delay", 0.6), FinishFixtures.Node("SpawnOutputSignal") with { Name = "output" });
        var inner = FinishFixtures.Node("SpawnableGroup") with
        {
            Name = "inner", ChildGraph = new([Seconds("LifeTime", 0.8), innerStart, innerDelay, output],
                [new(innerStart.Id, innerDelay.Id, "signal", "then"), new(innerDelay.Id, output.Id, "signal", "then")])
        };
        var (begin, both, delay) = (FinishFixtures.Node("OnStart"), FinishFixtures.Node("Sequence", FinishFixtures.Parameter("outputs", "int", 2)), Seconds("Delay", 0.6));
        var (own, passed) = (FinishFixtures.Node("SpawnOutputSignal") with { Name = "own" }, FinishFixtures.Node("SpawnOutputSignal") with { Name = "passed" });
        var outer = FinishFixtures.Node("SpawnableGroup") with
        {
            Name = "outer", ChildGraph = new([Seconds("LifeTime", Life), begin, both, delay, inner, own, passed], [new(begin.Id, both.Id, "signal", "then"),
                new(both.Id, delay.Id, "signal", "then_0"), new(both.Id, inner.Id, "spawn", "then_1"), new(delay.Id, own.Id, "signal", "then"),
                new(inner.Id, passed.Id, "signal", SpawnableGroupSchema.OutputPortId(output.Id))])
        };
        var (start, first, second) = (FinishFixtures.Node("OnStart"), FinishFixtures.Signal("own"), FinishFixtures.Signal("passed"));
        using var session = new EditorNativeHostSession(SpawnableGroupPackage.Compile(new([start, outer, first, second], [new(start.Id, outer.Id, "spawn", "then"),
            new(outer.Id, first.Id, "signal", SpawnableGroupSchema.OutputPortId(own.Id)), new(outer.Id, second.Id, "signal", SpawnableGroupSchema.OutputPortId(passed.Id))])
            { AutoDestroyWhenIdle = true }), library);
        var actual = Listen(session, 90, outer.Id);
        Require(actual.Order().SequenceEqual([("destroyed", 48), ("own", 36), ("passed", 36)]), $"Signals in the owner's last step: {string.Join(", ", actual)}.");
    }

    private static void InEffectNode(string library)
    {
        var root = FinishFixtures.Automatic() with { WarmupTime = 0, FixedSeed = 1 };
        var effect = new EffectNodeAssets.LoadedEffect("finishing.lfxproj", root, "1", []);
        using var alone = new EditorNativeHostSession(SpawnableGroupPackage.Compile(root), library);
        var expected = Listen(alone, 600, default);
        Require(expected is [("finished", _)], "The effect alone sends On Destroy once.");
        var (start, node, heard) = (FinishFixtures.Node("OnStart"), EffectNodeAssets.CreateNode(effect, null, null, 0, 0),
            FinishFixtures.Signal("finished"));
        var pin = node.ChildGraph!.Nodes.Single(item => item.Kind.Value == "SpawnOutputSignal" && item.Name == "finished");
        using var inside = new EditorNativeHostSession(SpawnableGroupPackage.Compile(new([start, node, heard],
            [new(start.Id, node.Id, "spawn", "then"), new(node.Id, heard.Id, "signal", SpawnableGroupSchema.OutputPortId(pin.Id))]) { FixedSeed = 1 }), library);
        var actual = Listen(inside, 600, node.Id);
        Require(actual.SequenceEqual([expected[0], ("destroyed", expected[0].Step)]), $"Alone {expected[0]}, in an Effect node {string.Join(", ", actual)}.");
    }

    // The game's Signals, and "destroyed" for the Destroy (natural) of one container's instance, with their steps.
    private static List<(string Name, int Step)> Listen(EditorNativeHostSession session, int steps, Guid container)
    {
        var heard = new List<(string, int)>();
        var (signals, events) = (0, 0);
        for (var step = 0; step <= steps; step++)
        {
            session.Advance(step / 60.0, step == 0 ? 0 : 1 / 60.0);
            heard.AddRange(session.GameIoEvents.Skip(signals).Select(item => (item.PortName, step)));
            signals = session.GameIoEvents.Count;
            heard.AddRange(session.Events.Skip(events).Where(item => item.Kind == 3 && item.ContainerId == container).Select(_ => ("destroyed", step)));
            events = session.Events.Count;
        }
        return heard;
    }

    private static GraphNodeSnapshot Seconds(string kind, double seconds) => FinishFixtures.Node(kind, FinishFixtures.Parameter("seconds", "float", seconds));

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }
}
