using System.Runtime.InteropServices;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Preview;
using LiberaFx.ViewModels.Graph;
using static LiberaFx.Tests.InnerGameIoTests;

namespace LiberaFx.Tests;

/// <summary>
/// #361 Branch (docs/design/value-logic.md), played in Core: every Signal goes one way with the values it carries, also when several
/// come in one step, by the condition of that step. Quality Branch, the operation of its own that it replaces in the lists, is the
/// reference for the order, the count and the values. Compare with Signal AND, which could be thought to do the same, does not.
/// </summary>
internal static class BranchTests
{
    public static void Run()
    {
        VerifyLists();
        VerifyAgainstOneOperation();
        VerifyConditionOfTheStep();
        VerifyValueOfTheSignal();
        VerifyWithoutAWire();
        VerifyInAnEnumBranch();
        VerifyInAGroup();
        VerifyEmissionEnds();
        VerifyInAStage();
        Console.WriteLine("Branch: the lists, order, count and values of the Signals, the condition of the step, and every place passed.");
    }

    private static void VerifyLists()
    {
        var workspace = new GraphWorkspaceViewModel(new UndoRedoManager());
        var shown = NodeCatalogViewModel.BuildEntries(workspace, null, null);
        foreach (var words in new[] { "Quality Branch", "品質による分岐", "Branch", "if" })
        {
            var found = NodeCatalogViewModel.GroupEntries(shown, words).SelectMany(group => group.Nodes).Select(entry => entry.KindName).ToArray();
            Require(found.Contains("Branch") && !found.Contains("QualityBranch"), $"a search for '{words}' finds Branch, not the old card: {string.Join(", ", found)}");
        }
        // The old card stays what it is: it opens, copies and compiles.
        Require(workspace.CreateNode(new("QualityBranch")).OutputPorts.Count == 3, "an old Quality Branch still opens");
    }

    // ---- What a Signal does ----

    // Two Signals of one step with a value each, and beside them a Signal that takes as many cards: 1, 2 and the order of all.
    private static GraphSnapshot Stream(GraphNodeSnapshot branch, params (GraphNodeSnapshot Node, GraphConnectionSnapshot Edge)[] condition)
    {
        var (go, all, count) = (Node("InputSignal", ("name", "Go")), Node("Sequence", ("outputs", 5)), Node("SignalToNumber", ("mode", 2)));
        var (vector, capture, split) = (Node("ComposeVector4"), Node("SignalCaptureVector4"), Node("BreakVector4"));
        var (yes, no, beside, passes) = (Send("Yes"), Send("No"), Send("Beside"), Node("Signal"));
        static string Out(int index) => SequenceSchema.OutputId(index);
        return new([go, all, count, vector, capture, split, yes, no, beside, passes, branch, .. condition.Select(item => item.Node)],
        [
            new(go.Id, all.Id, "signal", "then"),
            new(all.Id, count.Id, "signal", Out(0)), new(all.Id, capture.Id, "signal", Out(1)),
            new(all.Id, count.Id, "signal", Out(2)), new(all.Id, capture.Id, "signal", Out(3)), new(all.Id, passes.Id, null, Out(4)),
            new(count.Id, vector.Id, "r", "value"), new(vector.Id, capture.Id, "value", Port(vector)), new(capture.Id, split.Id, "a", "value"),
            new(capture.Id, branch.Id, "signal", "signal"),
            new(branch.Id, yes.Id, "signal", "whenTrue"), new(branch.Id, no.Id, "signal", "whenFalse"), new(passes.Id, beside.Id, "signal"),
            new(split.Id, yes.Id, "value", "x"), new(split.Id, no.Id, "value", "x"), new(split.Id, beside.Id, "value", "x"),
            .. condition.Select(item => item.Edge)
        ]);
    }

    private static void VerifyAgainstOneOperation()
    {
        foreach (var way in new[] { true, false })
        {
            // Quality is High (2) as long as the game provides none: at least Low is true, at least Ultra is false.
            var reference = Play(Stream(Node("QualityBranch", ("tier", way ? 0 : 3))));
            Require(reference.Contains(way ? "Yes 1" : "No 1") && reference.Contains(way ? "Yes 2" : "No 2"), "the reference sends both: " + reference);
            var branch = Node("Branch");
            var condition = Node("InputProperty", ("name", "On"), ("valueType", 6));
            var played = Play(Stream(branch, Condition(branch, condition)), way);
            Require(played == reference, $"condition {way}: Branch sends\n{played}\nand one operation\n{reference}");
        }
        // The other way to build it from what is there: a Compare, and a Signal AND of its Event and the Signal.
        var (compare, both) = (Node("Compare", ("operation", 5), ("mode", 1)), Node("SignalAnd"));
        var graph = Stream(Node("Branch"));
        var old = graph.Nodes.Single(node => node.Kind.Value == "Branch");
        var with = new GraphSnapshot([.. graph.Nodes.Where(node => node != old && Name(node) != "No"), compare, both],
            [.. graph.Connections.Where(edge => edge.SourceNodeId != old.Id && edge.TargetNodeId != old.Id && graph.Nodes.Any(node => node.Id == edge.TargetNodeId && Name(node) != "No")),
             new(compare.Id, both.Id, "b", "event"), new(graph.Connections.Single(edge => edge.TargetNodeId == old.Id).SourceNodeId, both.Id, "a", "signal"),
             new(both.Id, graph.Nodes.Single(node => Name(node) == "Yes").Id, "signal", "signal")]);
        var once = Play(with);
        Require(once.Split('\n').Count(line => line.StartsWith("Yes", StringComparison.Ordinal)) < 2, "Signal AND passes one Signal in a step; if it passes both now, Branch may be built from it: " + once);
    }

    private static string Play(GraphSnapshot graph, bool? on = null)
    {
        var package = SpawnableGroupPackage.Compile(graph);
        using var host = new Host(package);
        if (on is { } value) host.Set("On", value ? 1 : 0);
        host.Advance(1); // a Signal of the game comes between two steps and reads what the last one worked out
        host.Fire("Go");
        host.Advance(2);
        return Text(package, host.Events());
    }

    private static string Text(SpawnableGroupPackage package, IEnumerable<Heard> events) =>
        string.Join("\n", events.Where(item => item.IsSignal).Select(item => package.GameIoPorts[(int)item.Port].Name + " " + item.Value));

    // A Signal that a step sends itself takes the condition of that step. One that the game sends comes between two steps, and
    // reads what the last one worked out, as everything does that it starts: here the value that goes with it.
    private static void VerifyConditionOfTheStep()
    {
        var (one, always, go, on, number, capture, split) = (Node("Float", ("value", 1d)), Node("Compare", ("operation", 5), ("mode", 1)), Node("InputSignal", ("name", "Go")),
            Node("InputProperty", ("name", "On"), ("valueType", 6)), Node("BoolToFloat"), Node("SignalCaptureVector4"), Node("BreakVector4"));
        var (vector, ofStep, ofGame) = (Node("ComposeVector4"), Node("Branch"), Node("Branch"));
        var (yes, no, gameYes, gameNo) = (Send("Yes", 0), Send("No", 0), Send("Game yes"), Send("Game no"));
        var package = SpawnableGroupPackage.Compile(new([one, always, go, on, number, capture, split, vector, ofStep, ofGame, yes, no, gameYes, gameNo],
        [
            new(one.Id, always.Id, "a"), new(always.Id, ofStep.Id, "signal", "event"), new(on.Id, ofStep.Id, "condition", "value"),
            new(ofStep.Id, yes.Id, "signal", "whenTrue"), new(ofStep.Id, no.Id, "signal", "whenFalse"),
            new(on.Id, number.Id, "a", "value"), new(number.Id, vector.Id, "r", Port(number)), new(vector.Id, capture.Id, "value", Port(vector)), new(go.Id, capture.Id, "signal", "then"),
            new(capture.Id, split.Id, "a", "value"), new(capture.Id, ofGame.Id, "signal", "signal"), new(on.Id, ofGame.Id, "condition", "value"),
            new(ofGame.Id, gameYes.Id, "signal", "whenTrue"), new(ofGame.Id, gameNo.Id, "signal", "whenFalse"),
            new(split.Id, gameYes.Id, "value", "x"), new(split.Id, gameNo.Id, "value", "x")
        ]));
        using var host = new Host(package);
        var before = false;
        for (var frame = 1; frame <= 6; frame++)
        {
            var now = frame is 2 or 3 or 6;
            host.Set("On", now ? 1 : 0);
            host.Fire("Go");
            host.Advance(frame);
            var sent = Text(package, host.Events()).Split('\n').Order(StringComparer.Ordinal);
            string[] expected = [before ? "Game yes 1" : "Game no 0", now ? "Yes 0" : "No 0"];
            Require(sent.SequenceEqual(expected.Order(StringComparer.Ordinal)), $"step {frame}, condition {before} then {now}: {string.Join(", ", sent)}");
            before = now;
        }
        // On Start: the condition is there before the first Signal.
        foreach (var way in new[] { true, false })
            Require(Starts(way, wired: true) == (way ? "Yes 0" : "No 0"), $"On Start with the condition {way}: {Starts(way, true)}");
    }

    // The condition comes from the value that the Signal carries, so it is another one for each of the two Signals of the step.
    private static void VerifyValueOfTheSignal()
    {
        var (branch, choose, on) = (Node("Branch"), Node("Select", ("outOfRange", 1)), Node("Bool", ("value", true)));
        var graph = Stream(branch, (choose, new(choose.Id, branch.Id, "condition", "value")));
        var split = graph.Nodes.Single(node => node.Kind.Value == "BreakVector4");
        var sent = Play(new([.. graph.Nodes, on], [.. graph.Connections, new(split.Id, choose.Id, "index", "x"), new(on.Id, choose.Id, "in1")]));
        Require(sent.Contains("Yes 1") && sent.Contains("No 2") && !sent.Contains("Yes 2") && !sent.Contains("No 1"), "1 is odd and goes to True, 2 to False: " + sent);
    }

    private static string Starts(bool way, bool wired)
    {
        var (start, branch, yes, no, value) = (Node("OnStart"), wired ? Node("Branch") : Node("Branch", ("condition", way)), Send("Yes", 0), Send("No", 0), Node("Bool", ("value", way)));
        return Began(new([start, branch, yes, no, .. wired ? new[] { value } : []],
            [new(start.Id, branch.Id, "signal", "then"), new(branch.Id, yes.Id, "signal", "whenTrue"), new(branch.Id, no.Id, "signal", "whenFalse"),
             .. wired ? new[] { new GraphConnectionSnapshot(value.Id, branch.Id, "condition") } : []]));
    }

    private static string Began(GraphSnapshot graph)
    {
        var package = SpawnableGroupPackage.Compile(graph);
        using var host = new Host(package);
        return Text(package, host.Started);
    }

    private static void VerifyWithoutAWire()
    {
        foreach (var way in new[] { true, false }) Require(Starts(way, wired: false) == (way ? "Yes 0" : "No 0"), $"the checkbox {way}: {Starts(way, false)}");
        Require(Began(Only("whenFalse")).Length == 0, "a new card sends to True, and a way that is not taken sends nothing");
    }

    private static GraphSnapshot Only(string port)
    {
        var (start, branch, send) = (Node("OnStart"), Node("Branch"), Send("Only", 0));
        return new([start, branch, send], [new(start.Id, branch.Id, "signal", "then"), new(branch.Id, send.Id, "signal", port)]);
    }

    // ---- Places ----

    // Behind a case of an Enum Select both must be open: the case, and the way of the Branch.
    private static void VerifyInAnEnumBranch()
    {
        var type = GraphLogicalSchema.CompareModeTypeId;
        var select = GraphNodeDefinition.All.Single(item => GraphEnumBranchSchema.TryGetSelector(item.Kind, out var id, out var output, out _) && id == type && output == "Float").Kind.Value;
        foreach (var open in new[] { true, false })
            foreach (var way in new[] { true, false })
            {
                var (chooser, selector, one) = (Node(GraphEnumBranchSchema.ValueKind(type), ("value", open ? 0 : 1)), Node(select), Node("Float", ("value", 1d)));
                var (compare, number, shown) = (Node("Compare", ("operation", 5), ("mode", 1)), Node("BoolToFloat"), Node("OutputProperty", ("name", "Shown")));
                var (branch, value, yes, no) = (Node("Branch"), Node("Bool", ("value", way)), Send("Yes", 0), Send("No", 0));
                var sent = Began(new([chooser, selector, one, compare, number, shown, branch, value, yes, no],
                [
                    new(chooser.Id, selector.Id, "selector"), new(one.Id, compare.Id, "a"), new(compare.Id, number.Id, "a", "condition"),
                    new(number.Id, selector.Id, GraphEnumBranchSchema.CasePortId(0)), new(selector.Id, shown.Id, GraphNodeDefinition.Find(shown.Kind)!.InputPorts!.First().Id),
                    new(compare.Id, branch.Id, "signal", "event"), new(value.Id, branch.Id, "condition"),
                    new(branch.Id, yes.Id, "signal", "whenTrue"), new(branch.Id, no.Id, "signal", "whenFalse")
                ]));
                Require(sent == (!open ? "" : way ? "Yes 0" : "No 0"), $"case open {open}, condition {way}: '{sent}'");
            }
    }

    // The condition and the Signal come into a Graph Group, and the ways leave it; in a Spawnable Group the Branch is the group's own.
    private static void VerifyInAGroup()
    {
        foreach (var way in new[] { true, false })
        {
            var (signal, condition, branch, yes, no) = (Node("GroupInputSignal"), Node("GroupInputBool"), Node("Branch"), Node("GroupOutputSignal"), Node("GroupOutputSignal"));
            var group = Node("GraphGroup") with { ChildGraph = new([signal, condition, branch, yes, no],
                [new(signal.Id, branch.Id, "signal"), new(condition.Id, branch.Id, "condition"), new(branch.Id, yes.Id, null, "whenTrue"), new(branch.Id, no.Id, null, "whenFalse")]) };
            var (start, value, sendYes, sendNo) = (Node("OnStart"), Node("Bool", ("value", way)), Send("Yes", 0), Send("No", 0));
            var graph = new GraphSnapshot([start, value, group, sendYes, sendNo],
                [new(start.Id, group.Id, GroupBoundarySchema.InputPortId(signal.Id), "then"), new(value.Id, group.Id, GroupBoundarySchema.InputPortId(condition.Id)),
                 new(group.Id, sendYes.Id, "signal", GroupBoundarySchema.OutputPortId(yes.Id)), new(group.Id, sendNo.Id, "signal", GroupBoundarySchema.OutputPortId(no.Id))]);
            Require(Began(graph) == (way ? "Yes 0" : "No 0"), $"in a Graph Group, condition {way}: {Began(graph)}");
            var begin = Node("OnStart");
            var spawned = Group([.. graph.Nodes], [.. graph.Connections]);
            var package = SpawnableGroupPackage.Compile(new([begin, spawned], [new(begin.Id, spawned.Id, "spawn", "then")]));
            using var host = new Host(package);
            Require(host.Started.Count(item => item.IsSignal) == 1, "in a Spawnable Group one way sends");
        }
    }

    // A burst behind a Branch of On Start comes at most once, so the effect can end by itself.
    private static void VerifyEmissionEnds()
    {
        var (start, game, branch, particle) = (Node("OnStart"), Node("InputSignal", ("name", "Go")), Node("Branch"), ParticleGoalTests.Container().Nodes.Single(node => ParticleEmission.IsContainer(node.Kind)));
        var stage = ParticleEmission.Create(particle.Id, 0, 0, 3, true);
        particle = particle with { ChildGraph = particle.ChildGraph! with { Nodes = [stage, .. particle.ChildGraph!.Nodes.Where(node => !ParticleEmission.IsStage(node.Kind))] } };
        var burst = ParticleEmission.PortId(ParticleEmission.DerivedId(particle.Id, "burstSignal"));
        IReadOnlyList<EmissionEnds.Continuing> From(GraphNodeSnapshot source) => EmissionEnds.Of(new([source, branch, particle],
            [new(source.Id, branch.Id, "signal", "then"), new(branch.Id, particle.Id, burst, "whenTrue")]));
        Require(From(start).Count == 0, "a Branch only passes a Signal on: " + string.Join(", ", From(start).Select(item => item.Reason.Name)));
        Require(From(game).Single().Reason.Id == game.Id, "what the game sends may always come again");
    }

    // Every particle sends a Signal in every step; its age decides which of two variables counts it.
    private static void VerifyInAStage()
    {
        var library = NativeLibrary.Load(Environment.GetEnvironmentVariable("LIBERAFX_NATIVE_TEST_LIBRARY") is { Length: > 0 } path ? path : PreviewNativeLibrary.ResolveLibraryPath());
        try
        {
            var graph = VariableTests.Particle((compare, output) =>
            {
                var (branch, vector, color) = (Node("Branch"), Node("ComposeVector4"), Node("Vector4ToColor"));
                var (nodes, edges) = (new List<GraphNodeSnapshot> { branch, vector, color }, new List<GraphConnectionSnapshot>
                    { new(output.Id, branch.Id, "signal", "then"), new(compare.Id, branch.Id, "condition", "condition"), new(vector.Id, color.Id, "a", Port(vector)), new(color.Id, output.Id, "color", Port(color)) });
                foreach (var (way, lane) in new[] { ("whenTrue", "r"), ("whenFalse", "g") })
                {
                    var (count, read, write, next) = (Node("Variable", ("name", way)), Node("ReadVariable", ("name", way)), Node("SetVariable", ("name", way)), Node("Add", ("b", 1d)));
                    nodes.AddRange([count, read, write, next]);
                    edges.AddRange([new(read.Id, next.Id, "a", "value"), new(next.Id, write.Id, "value"), new(branch.Id, write.Id, "signal", way), new(read.Id, vector.Id, lane, "value")]);
                }
                return ([.. nodes], [.. edges]);
            });
            var (before, turned) = ((True: 0f, False: 0f), 0);
            VariableTests.Steps(library, graph, "Branch in a stage", 60, (frame, lane) =>
            {
                var now = (True: lane(0), False: lane(1));
                if (frame > 1)
                {
                    Require(now.True + now.False == before.True + before.False + 1, $"step {frame}: one way counts, {before} then {now}");
                    Require(now.True == before.True ? before.True == 0 : now.False == before.False, $"step {frame}: False first, then True: {before} then {now}");
                    if (now.True > 0 && turned == 0) turned = frame;
                }
                before = now;
            });
            Require(Math.Abs(turned * VariableTests.Frame - VariableTests.SetAt) < 4 * VariableTests.Frame, $"the way changed in step {turned}");
        }
        finally { NativeLibrary.Free(library); }
    }

    // ---- Helpers ----

    private static GraphNodeSnapshot Send(string name, int type = 1) => Node("OutputSignal", ("name", name), ("valueType", type));
    private static (GraphNodeSnapshot, GraphConnectionSnapshot) Condition(GraphNodeSnapshot branch, GraphNodeSnapshot source) => (source, new(source.Id, branch.Id, "condition", "value"));
    private static string? Port(GraphNodeSnapshot node) => GraphNodeDefinition.Find(node.Kind)!.OutputPorts?.FirstOrDefault()?.Id;
    private static string? Name(GraphNodeSnapshot node) => node.Parameters?.FirstOrDefault(item => item.Id == "name")?.Value.GetString();
}
