using System.Text;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Mcp;
using LiberaFx.Services.Preview;
using LiberaFx.Services.Samples;
using LiberaFx.Tests;
using LiberaFx.ViewModels.Main;

// #445 an error while an effect plays names the author's node; #352 how often each Output Signal was sent
// (docs/design/preview-report.md). Real graphs through the converter and the native host.
internal static class PreviewReportTests
{
    public static void Run(string library)
    {
        Messages();
        Failures(library);
        Signals(library);
        Console.WriteLine("Preview report passed.");
    }

    /// <summary>For the engines: an effect that stops with DivideByZero after half a second, and the id of the node that does it; and one
    /// that does so in its first step.</summary>
    public static void WriteFailing(string folder)
    {
        File.WriteAllText(Path.Combine(folder, "PreviewFailure.node"), WriteFailing(folder, "PreviewFailure.lfxp", 0.5).ToString("D"));
        WriteFailing(folder, "PreviewFailureAtStart.lfxp", 0);
    }

    private static Guid WriteFailing(string folder, string file, double seconds)
    {
        var (nodes, edges, wrong) = Dividing(seconds);
        var output = Node("OutputProperty", Text("name", "Value"));
        var package = SpawnableGroupPackage.Compile(new GraphSnapshot([.. nodes, output], [.. edges, new(wrong.Id, output.Id, "value")]) { AutoDestroyWhenIdle = false });
        File.WriteAllBytes(Path.Combine(folder, file), SpawnableGroupPackageBinary.Serialize(package));
        return wrong.Id;
    }

    private static void Failures(string library)
    {
        // In the effect: 1 / (1 - Time) at 1 s, read by a Property.
        var (nodes, edges, wrong) = Dividing(1);
        var output = Node("OutputProperty", Text("name", "Value"));
        var root = new GraphSnapshot([.. nodes, output], [.. edges, new(wrong.Id, output.Id, "value")]);
        Stops("the effect", root, library, 1, 9, wrong.Id, []);

        // In a group, in a group.
        (nodes, edges, wrong) = Dividing(0.5);
        output = Node("OutputProperty", Text("name", "Value"));
        var life = Node("LifeTime", FinishFixtures.Parameter("seconds", "float", 5d));
        var inner = Node("SpawnableGroup") with { Name = "inner", ChildGraph = new([.. nodes, output, life], [.. edges, new(wrong.Id, output.Id, "value")]) };
        var starts = Node("OnStart");
        var outer = Node("SpawnableGroup") with { Name = "outer", ChildGraph = new([starts, inner, Node("LifeTime", FinishFixtures.Parameter("seconds", "float", 5d))], [new(starts.Id, inner.Id, "spawn", "then")]) };
        var start = Node("OnStart");
        Stops("a group in a group", new([start, outer], [new(start.Id, outer.Id, "spawn", "then")]), library, 0.5, 9, wrong.Id, [outer.Id, inner.Id]);

        // A Signal: a Delay with a negative time.
        var delay = Node("Delay", FinishFixtures.Parameter("seconds", "float", -1d));
        start = Node("OnStart");
        var hit = Node("SpawnableGroup") with { ChildGraph = new([Node("LifeTime")], []) };
        Stops("a Signal", new([start, delay, hit], [new(start.Id, delay.Id, "signal", "then"), new(delay.Id, hit.Id, "spawn", "then")]), library, 0, 1, delay.Id, []);

        // One Signal that starts more nodes than a step may run: seven Sequences of 8 one after the other.
        start = Node("OnStart");
        var chain = Enumerable.Range(0, 7).Select(_ => Node("Sequence", FinishFixtures.Parameter("outputs", "int", 8))).ToArray();
        var wires = new List<GraphConnectionSnapshot> { new(start.Id, chain[0].Id, "signal", "then") };
        for (var at = 1; at < chain.Length; at++)
            for (var pin = 0; pin < 8; pin++) wires.Add(new(chain[at - 1].Id, chain[at].Id, "signal", "then_" + pin));
        wires.Add(new(chain[^1].Id, hit.Id, "spawn", "then_0"));
        var storm = new GraphSnapshot([start, .. chain, hit], [.. wires]) { AutoDestroyWhenIdle = false };
        var many = Play(storm, library, 0) ?? throw new InvalidOperationException("Two million Signals in one step must stop.");
        Require(many.Result == 14 && many.Locate(storm) is { } where && chain.Any(node => node.Id == where.NodeId), many.Describe(many.Locate(storm)));

        // A value of CPU particles, in Update.
        var (graph, node, system, update) = Particles();
        Stops("CPU particles", graph, library, 1, 9, node, [system, update]);
    }

    // CPU particles whose size in Update divides by 0 from an age of half a second on.
    private static (GraphSnapshot Graph, Guid Wrong, Guid System, Guid Update) Particles()
    {
        var graph = ParticleSamples.Create("CpuFountain");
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

    private static void Stops(string what, GraphSnapshot graph, string library, double seconds, int result, Guid node, Guid[] path)
    {
        graph = graph with { AutoDestroyWhenIdle = false };
        var failure = Play(graph, library, seconds) ?? throw new InvalidOperationException($"{what}: the effect must stop.");
        var place = failure.Locate(graph);
        Require(failure.Result == result && place?.NodeId == node && place.Path.SequenceEqual(path),
            $"{what}: {failure.Describe(place)} among {string.Join(", ", failure.Nodes)}; expected {node}.");
        var text = MainViewModel.DescribePlayError(new NativeHostException(result, failure), graph);
        Require(text.Contains("result " + result, StringComparison.Ordinal) && text.Contains(place!.Name, StringComparison.Ordinal) && !text.Contains("PlayError.", StringComparison.Ordinal), text);
        Require(failure.Sentence(graph).Contains(node.ToString("D"), StringComparison.Ordinal), failure.Sentence(graph));
        Console.WriteLine($"{what}: {text}");
    }

    private static EffectFailure? Play(GraphSnapshot graph, string library, double seconds)
    {
        try
        {
            using var host = new EditorNativeHostSession(SpawnableGroupPackage.Compile(graph), library);
            for (var step = 0; step <= seconds * 60 + 2; step++) host.Advance(step / 60.0, step == 0 ? 0 : 1 / 60.0);
            Require(host.Report() is { Failure: null }, "A report without an error names none.");
            return null;
        }
        catch (NativeHostException error) { return error.Failure ?? throw new InvalidOperationException("The error names no node: " + error.Message); }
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
        var report = $$"""{"failure":{"result":9,"nodes":["{{node}}"]},"signals":[{"node":"{{node}}","count":3}]}""";
        Require(Send(4, report + "," + report) && telemetry.Clients(peer).Single() is { Failures: [{ Result: 9 }], SentSignals: [{ Count: 6 }] } client && client.SentSignals[0].Node == Guid.Parse(node),
            "Two copies of an effect: one error, and their Signals together.");
        telemetry.ExpectProgramAcknowledgement(peer, 5);
        Require(telemetry.Clients(peer).Single() is { Failures.Count: 0, SentSignals.Count: 0 }, "What an older program did is not shown for the next.");
        foreach (var wrong in new[] { "1", "{}", """{"signals":1}""", """{"signals":[{"node":"no","count":1}]}""", $$"""{"signals":[{"node":"{{node}}","count":-1}]}""",
            """{"signals":[],"failure":{"result":0,"nodes":[]}}""", """{"signals":[],"failure":{"result":9}}""", """{"signals":[],"extra":1}""", string.Join(",", Enumerable.Repeat("""{"signals":[]}""", 65)) })
            Require(!Send(6, wrong), "This must be refused: " + wrong);
        Require(Send(6, """{"signals":[]}"""), "An effect that sent nothing.");

        bool Send(long sequence, string effects) => telemetry.Receive(peer, Encoding.UTF8.GetBytes(
            $$$"""{"type":"statistics","programSequence":{{{sequence}}},"counters":{},"limits":{},"effects":[{{{effects}}}]}"""));
    }

    private static GraphNodeSnapshot Node(string kind, params NodeParameterSnapshot[] parameters) => FinishFixtures.Node(kind, parameters);
    private static NodeParameterSnapshot Text(string id, string value) => FinishFixtures.Parameter(id, "string", value);
    private static void Require(bool condition, string message) { if (!condition) throw new InvalidOperationException(message); }
}
