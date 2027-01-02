using System.Text;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Mcp;
using LiberaFx.Services.Preview;
using LiberaFx.Services.Assets;
using LiberaFx.Tests;
using LiberaFx.ViewModels.Main;

// #445, #581 a wrong value while an effect plays names the author's node; #352 how often each Output Signal was sent
// (docs/design/preview-report.md). Real graphs through the converter and the native host.
internal static class PreviewReportTests
{
    public static void Run(string library)
    {
        Messages();
        Failures(library);
        Divisions(library);
        Signals(library);
        PreviewReportValueTests.Run(library);
        Console.WriteLine("Preview report passed.");
    }

    /// <summary>For the engines: an effect that divides by 0 after half a second, and the id of the node that does it; and one that Core
    /// refuses.</summary>
    public static void WriteWrong(string folder)
    {
        WriteDividing(folder);
        File.WriteAllBytes(Path.Combine(folder, "PreviewFailureAtStart.lfxp"), SpawnableGroupPackageBinary.Serialize(Refused()));
    }

    // No value and no Signal stops an effect (#581), so this program is broken by hand: a node of a type that Core does not have.
    private static SpawnableGroupPackage Refused()
    {
        var count = Node("PointSetCount", FinishFixtures.Parameter("set", "float", 0d));
        var output = Node("OutputProperty", Text("name", "Value"));
        var bytes = VfxProgram.Compile(new GraphSnapshot([count, output], [new(count.Id, output.Id, "value", "value")]) { AutoDestroyWhenIdle = false }).ToBinary();
        var type = Convert.FromHexString("4a94e88239e84efb92c7180000000052");
        var at = bytes.AsSpan().IndexOf(type);
        Require(at >= 0, "The program names the type of its node.");
        bytes[at + 15] = 0xee;
        var package = SpawnableGroupPackage.Compile(new GraphSnapshot([output], []) { AutoDestroyWhenIdle = false });
        return package with { ParentBytecode = bytes };
    }

    private static void WriteDividing(string folder)
    {
        var (nodes, edges, wrong) = Dividing(0.5);
        var output = Node("OutputProperty", Text("name", "Value"));
        var package = SpawnableGroupPackage.Compile(new GraphSnapshot([.. nodes, output], [.. edges, new(wrong.Id, output.Id, "value")]) { AutoDestroyWhenIdle = false });
        File.WriteAllBytes(Path.Combine(folder, "PreviewWrongValue.lfxp"), SpawnableGroupPackageBinary.Serialize(package));
        File.WriteAllText(Path.Combine(folder, "PreviewWrongValue.node"), wrong.Id.ToString("D"));
    }

    private static void Failures(string library)
    {
        try { using var host = new EditorNativeHostSession(Refused(), library); }
        catch (NativeHostException) { return; }
        throw new InvalidOperationException("A program with a node that Core does not have must be refused.");
    }

    private static void Divisions(string library)
    {
        // In the effect: 1 / (1 - Time) at 1 s, read by a Property.
        var (nodes, edges, wrong) = Dividing(1);
        var output = Node("OutputProperty", Text("name", "Value"));
        var root = new GraphSnapshot([.. nodes, output], [.. edges, new(wrong.Id, output.Id, "value")]);
        PlaysOn("the effect", root, library, 1, wrong.Id, []);

        // In a line of a content (#648): the author sees its card only.
        var percent = NodeContentTests.Node("Percent");
        var share = new GraphNodeSnapshot(Guid.NewGuid(), percent.Kind, "Wrong", 0, 0, percent.PortType, percent.PortCategory);
        var clock = Node("Time");
        output = Node("OutputProperty", Text("name", "Value"));
        PlaysOn("a content", new([clock, share, output], [new(clock.Id, share.Id, "part"), new(share.Id, output.Id, "value")]), library, 0.5, share.Id, []);

        // In a group, in a group.
        (nodes, edges, wrong) = Dividing(0.5);
        output = Node("OutputProperty", Text("name", "Value"));
        var life = Node("LifeTime", FinishFixtures.Parameter("seconds", "float", 5d));
        var inner = Node("SpawnableGroup") with { Name = "inner", ChildGraph = new([.. nodes, output, life], [.. edges, new(wrong.Id, output.Id, "value")]) };
        var starts = Node("OnStart");
        var outer = Node("SpawnableGroup") with { Name = "outer", ChildGraph = new([starts, inner, Node("LifeTime", FinishFixtures.Parameter("seconds", "float", 5d))], [new(starts.Id, inner.Id, "spawn", "then")]) };
        var start = Node("OnStart");
        PlaysOn("a group in a group", new([start, outer], [new(start.Id, outer.Id, "spawn", "then")]), library, 0.5, wrong.Id, [outer.Id, inner.Id]);

        // A Signal: the time of a Delay divides by 0.
        (nodes, edges, wrong) = Dividing(0);
        var delay = Node("Delay");
        start = Node("OnStart");
        var hit = Node("SpawnableGroup") with { ChildGraph = new([Node("LifeTime")], []) };
        PlaysOn("a Signal", new([start, delay, hit, .. nodes], [.. edges, new(wrong.Id, delay.Id, "seconds"), new(start.Id, delay.Id, "signal", "then"),
            new(delay.Id, hit.Id, "spawn", "then")]), library, 0, wrong.Id, []);

        // A value of CPU particles, in Update.
        var (graph, node, system, update) = Particles();
        PlaysOn("CPU particles", graph, library, 1, node, [system, update]);
    }

    // CPU particles whose size in Update divides by 0 from an age of half a second on.
    private static (GraphSnapshot Graph, Guid Wrong, Guid System, Guid Update) Particles()
    {
        var graph = BundledSamples.Open("CpuFountain");
        var system = graph.Nodes.Single(node => CpuParticleSchema.Name(node.Kind) == "CpuParticle");
        var update = system.ChildGraph!.Nodes.Single(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleUpdate");
        var scope = update.ChildGraph!;
        var from = scope.Nodes.Single(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleAttributesInput");
        var to = scope.Nodes.Single(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleAttributesOutput");
        var left = Node("Subtract", FinishFixtures.Parameter("a", "float", 0.5));
        var most = Node("Max", FinishFixtures.Parameter("b", "float", 0d));
        var divide = Node("Divide", FinishFixtures.Parameter("a", "float", 1d)) with { Name = "Wrong" };
        var half = Node("ScalarToVector2");
        scope = scope with
        {
            Nodes = [.. scope.Nodes, left, most, divide, half],
            Connections = [.. scope.Connections.Where(edge => edge.TargetNodeId != to.Id || edge.TargetPortId != "size"), new(from.Id, left.Id, "b", "age"),
                new(left.Id, most.Id, "a"), new(most.Id, divide.Id, "b", "value"), new(divide.Id, half.Id, "a"), new(half.Id, to.Id, "size")]
        };
        var changed = system with { ChildGraph = system.ChildGraph with { Nodes = [.. system.ChildGraph.Nodes.Select(node => node.Id == update.Id ? update with { ChildGraph = scope } : node)] } };
        return (graph with { Nodes = [.. graph.Nodes.Select(node => node.Id == system.Id ? changed : node)] }, divide.Id, system.Id, update.Id);
    }

    // #581: no division stops the effect, and it is told once, at the author's node.
    private static void PlaysOn(string what, GraphSnapshot graph, string library, double seconds, Guid node, Guid[] path)
    {
        graph = graph with { AutoDestroyWhenIdle = false };
        using var host = new EditorNativeHostSession(SpawnableGroupPackage.Compile(graph), library);
        for (var step = 0; step <= seconds * 60 + 2; step++) host.Advance(step / 60.0, step == 0 ? 0 : 1 / 60.0);
        var told = host.Report().Values;
        Require(host.Report().Failure is null && told.Count == 1 && told[0].Note == "Divide",
            $"{what}: told {string.Join(", ", told.Select(item => item.Note))}; expected one division by 0.");
        var place = told[0].Locate(graph);
        Require(place?.NodeId == node && place.Path.SequenceEqual(path), $"{what}: at {place?.Name}, expected {node}.");
        Console.WriteLine($"{what}: {told[0].Describe(place)}");
    }

    private static (GraphNodeSnapshot[] Nodes, GraphConnectionSnapshot[] Edges, GraphNodeSnapshot Wrong) Dividing(double at)
    {
        var time = Node("Time");
        var left = Node("Subtract", FinishFixtures.Parameter("a", "float", at));
        var divide = Node("Divide", FinishFixtures.Parameter("a", "float", 1d)) with { Name = "Wrong" };
        return ([time, left, divide], [new(time.Id, left.Id, "b"), new(left.Id, divide.Id, "b")], divide);
    }

    private static void Signals(string library)
    {
        var (start, go, hit, quiet) = (Node("OnStart"), Node("InputSignal", Text("name", "Go")), Node("OutputSignal", Text("name", "Hit")), Node("OutputSignal", Text("name", "Quiet")));
        var (never, both) = (Node("InputSignal", Text("name", "Never")), Node("Sequence", FinishFixtures.Parameter("outputs", "int", 2)));
        // A card in a group counts as itself.
        var (born, inside) = (Node("OnStart"), Node("OutputSignal", Text("name", "Born")));
        var (order, told) = (Node("Sequence", FinishFixtures.Parameter("outputs", "int", 2)), Node("InstanceOutputSignal", Text("name", "Told")));
        var group = Node("SpawnableGroup") with { ChildGraph = new([born, inside, told, order, Node("LifeTime", FinishFixtures.Parameter("seconds", "float", 0.1))],
            [new(born.Id, order.Id, "signal", "then"), new(order.Id, inside.Id, "signal", "then_0"), new(order.Id, told.Id, "signal", "then_1")]) };
        var graph = new GraphSnapshot([start, go, both, hit, quiet, never, group], [new(go.Id, both.Id, "signal", "then"), new(both.Id, hit.Id, "signal", "then_0"), new(never.Id, quiet.Id, "signal", "then"), new(both.Id, group.Id, "spawn", "then_1")]) { AutoDestroyWhenIdle = false };
        using var host = new EditorNativeHostSession(SpawnableGroupPackage.Compile(graph), library);
        host.Advance(0);
        Require(host.Report() is { Failure: null, Signals.Count: 0 }, "Nothing was sent yet.");
        for (var step = 1; step <= 3; step++)
        {
            host.SendSignal(go.Id);
            host.Advance(step / 60.0, 1 / 60.0);
        }
        var sent = host.Report().Signals.ToDictionary(item => item.Node, item => item.Count);
        Require(sent.Count == 3 && sent.GetValueOrDefault(hit.Id) == 3 && sent.GetValueOrDefault(inside.Id) == 3 && sent.GetValueOrDefault(told.Id) == 3,
            "Sent: " + string.Join(", ", sent.Select(item => $"{item.Key} {item.Value}")) + $"; expected 3 of {hit.Id}, {inside.Id} and {told.Id}.");
    }

    // What an engine sends, and what the editor makes of it.
    private static void Messages()
    {
        var telemetry = new PreviewTelemetryStore();
        var peer = Guid.NewGuid();
        telemetry.Connect(peer, 3, _ => Task.CompletedTask);
        Require(telemetry.Receive(peer, Encoding.UTF8.GetBytes("""{"type":"hello","version":1,"engine":"Godot","role":"editor","capabilities":["statistics"]}""")), "hello");
        const string node = "6f0c7d1e-58a2-4d0b-9f3e-2b1a4c5d6e7f";
        var report = $$"""{"failure":{"result":9,"nodes":["{{node}}"]},"values":[{"note":"Burst","nodes":["{{node}}"]}],"signals":[{"node":"{{node}}","count":3}]}""";
        Require(Send(4, report + "," + report) && telemetry.Clients(peer).Single() is { Failures: [{ Result: 9 }], ValueNotes: [{ Note: "Burst" }], SentSignals: [{ Count: 6 }] } client && client.SentSignals[0].Node == Guid.Parse(node),
            "Two copies of an effect: one error, and their Signals together.");
        telemetry.ExpectProgramAcknowledgement(peer, 5);
        Require(telemetry.Clients(peer).Single() is { Failures.Count: 0, ValueNotes.Count: 0, SentSignals.Count: 0 }, "What an older program did is not shown for the next.");
        foreach (var wrong in new[] { "1", "{}", """{"signals":1}""", """{"signals":[{"node":"no","count":1}]}""", $$"""{"signals":[{"node":"{{node}}","count":-1}]}""",
            """{"signals":[],"failure":{"result":0,"nodes":[]}}""", """{"signals":[],"failure":{"result":9}}""", """{"signals":[],"values":[{"note":"Rate"}]}""", """{"signals":[],"values":[{"note":"","nodes":[]}]}""", """{"signals":[],"extra":1}""", string.Join(",", Enumerable.Repeat("""{"signals":[]}""", 65)) })
            Require(!Send(6, wrong), "This must be refused: " + wrong);
        Require(Send(6, """{"signals":[]}"""), "An effect that sent nothing.");

        // An error that does end an effect: the text for the author.
        var card = Node("Divide") with { Name = "Wrong" };
        var graph = new GraphSnapshot([card], []);
        var failure = new EffectFailure(4, [card.Id]);
        var text = MainViewModel.DescribePlayError(new NativeHostException(4, failure), graph);
        Require(text.Contains("result 4", StringComparison.Ordinal) && text.Contains("Wrong", StringComparison.Ordinal) && !text.Contains("PlayError.", StringComparison.Ordinal), text);
        Require(failure.Sentence(graph).Contains(card.Id.ToString("D"), StringComparison.Ordinal), failure.Sentence(graph));

        bool Send(long sequence, string effects) => telemetry.Receive(peer, Encoding.UTF8.GetBytes(
            $$$"""{"type":"statistics","programSequence":{{{sequence}}},"counters":{},"limits":{},"effects":[{{{effects}}}]}"""));
    }

    private static GraphNodeSnapshot Node(string kind, params NodeParameterSnapshot[] parameters) => FinishFixtures.Node(kind, parameters);
    private static NodeParameterSnapshot Text(string id, string value) => FinishFixtures.Parameter(id, "string", value);
    private static void Require(bool condition, string message) { if (!condition) throw new InvalidOperationException(message); }
}
