using System.Runtime.InteropServices;
using LiberaFx.Models.Graph;
using LiberaFx.Converter.Cpu;
using LiberaFx.Services.Mcp;
using LiberaFx.Services.Preview;
using LiberaFx.Services.Samples;
using LiberaFx.Services.Settings;
using LiberaFx.Tests;

// #581: a value that a node does not take never ends an effect. It plays on with 0 or the nearest value and tells it once,
// with the author's node.
internal static class PreviewReportValueTests
{
    private const int Frames = 30;

    public static void Run(string library)
    {
        Texts();
        Births(library);
        Particles(library);
        Calculations(library);
        Groups(library);
        Loops(library);
        Edited(library);
        Console.WriteLine("Values that an effect plays on without passed.");
    }

    // Every text of Core has one in the editor, in both languages.
    private static void Texts()
    {
        foreach (var key in EffectValueNote.Known.Append("Other"))
        {
            var text = new EffectValueNote(key, []).Describe((EffectFailurePlace?)null);
            Require(text.Length > 20 && !text.Contains("PlayNote.", StringComparison.Ordinal), key + ": " + text);
        }
    }

    private static void Births(string library)
    {
        // 5.5 is 5, below 0 is 0, a whole number is itself and tells nothing.
        foreach (var (count, born) in new[] { (5.5, 5), (-1d, 0), (-0.5, 0), (7d, 7), (0d, 0) })
        {
            var (graph, burst, _) = Emitting(nodes => Constant(nodes, "EmissionBurst", "value", count));
            Plays($"a burst of {count}", graph, library, born, count is 7 or 0 ? null : "Burst", burst);
        }
        // More than there is room for: as many as fit.
        {
            var (graph, burst, _) = Emitting(nodes => Constant(nodes, "EmissionBurst", "value", 1e12));
            Plays("a burst of 1e12", graph, library, 256, "Burst", burst);
        }
        foreach (var rate in new[] { -3d, 60d })
        {
            var (graph, _, node) = Emitting(nodes => Constant(nodes, "EmitterRate", "rate", rate));
            Plays($"a rate of {rate}", graph, library, rate < 0 ? 0 : 29, rate < 0 ? "Rate" : null, node, tolerance: 1);
        }
        // A number of all births so far that goes back: nothing is born then, and it counts on from the new number.
        // 20 at first, then 0.5 less in each frame down to 10, then up again by 1 a frame.
        {
            var time = Node("Time");
            var frame = Node("Multiply", Number("b", 60));
            var from = Node("Subtract", Number("b", 20.25));
            var way = Node("Abs");
            var total = Node("Add", Number("b", 10));
            Guid requests = default;
            var (graph, _, _) = Emitting(stage =>
            {
                var output = stage.Nodes.Single(node => node.Kind.Value == "GroupOutputFloat");
                requests = output.Id;
                return stage with
                {
                    Nodes = [.. stage.Nodes, time, frame, from, way, total],
                    Connections = [.. stage.Connections.Where(edge => edge.TargetNodeId != output.Id), new(time.Id, frame.Id, "a"), new(frame.Id, from.Id, "a"),
                        new(from.Id, way.Id, "a"), new(way.Id, total.Id, "a", "value"), new(total.Id, output.Id)]
                };
            });
            // 30 at the start, 10 at frame 20, 19 at frame 29.
            Plays("a total that goes back", graph, library, 39, "Total", requests, tolerance: 2);
        }
    }

    private static void Particles(string library)
    {
        foreach (var (pin, note, left) in new[] { ("size", "Size", 8), ("life", "Lifetime", 0) })
        {
            var (graph, _, _) = Emitting(nodes => Constant(nodes, "EmissionBurst", "value", 8));
            // A value for each particle, always below 0.
            var id = Node("CpuParticleId");
            var value = Node("Subtract", Number("b", 1000));
            var both = Node("ScalarToVector2");
            graph = InSystem(graph, "CpuParticleSpawn", stage =>
            {
                var output = stage.Nodes.Single(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleAttributesOutput");
                return stage with
                {
                    Nodes = pin == "size" ? [.. stage.Nodes, id, value, both] : [.. stage.Nodes, id, value],
                    Connections = [.. stage.Connections.Where(edge => edge.TargetNodeId != output.Id || edge.TargetPortId != pin),
                        new(id.Id, value.Id, "a", GraphNodeDefinition.Find(id.Kind)!.OutputPorts?.FirstOrDefault()?.Id),
                        .. pin == "size" ? new GraphConnectionSnapshot[] { new(value.Id, both.Id, "a"), new(both.Id, output.Id, pin) } : [new(value.Id, output.Id, pin)]]
                };
            });
            Plays($"a {pin} below 0", graph, library, left, note, pin == "size" ? both.Id : value.Id);
        }
    }

    // A calculation without a result, in the size of 8 particles: they all live on, and the node is told that did it.
    private static void Calculations(string library)
    {
        var id = Node("CpuParticleId");
        var zero = Node("Multiply", Number("b", 0));
        var divide = Node("Divide", Number("a", 1));
        GraphConnectionSnapshot[] byZero = [new(id.Id, zero.Id, "a", GraphNodeDefinition.Find(id.Kind)!.OutputPorts?.FirstOrDefault()?.Id), new(zero.Id, divide.Id, "b")];
        Sized("a division by 0", [id, zero, divide], byZero, divide.Id, "Divide", divide.Id);
        var root = Node("Sqrt");
        var below = Node("Subtract", Number("b", 1000));
        Sized("the root of a number below 0", [id, below, root], [new(id.Id, below.Id, "a", byZero[0].SourcePortId), new(below.Id, root.Id, "a")], root.Id, "NotAllowed", root.Id);
        // The second product is too large; what the others make of it is not told.
        var large = Node("Multiply", Number("b", 1e20));
        var larger = Node("Multiply", Number("b", 1e30));
        var after = Node("Add", Number("b", 1));
        Sized("a product that is too large", [id, large, larger, after], [new(id.Id, large.Id, "a", byZero[0].SourcePortId), new(large.Id, larger.Id, "a"),
            new(larger.Id, after.Id, "a")], after.Id, "NotFinite", larger.Id);
        // Behind a Select: only when it is chosen.
        foreach (var chosen in new[] { 0d, 1d })
        {
            var select = Node("Select");
            var index = Node("Add", Number("b", chosen)); // worked out while it plays
            Sized($"input {chosen} of a Select", [id, zero, divide, index, select], [.. byZero, new(zero.Id, index.Id, "a"),
                new(index.Id, select.Id, "index"), new(id.Id, select.Id, "in0", byZero[0].SourcePortId), new(divide.Id, select.Id, "in1")],
                select.Id, chosen == 0 ? null : "Divide", divide.Id);
        }

        void Sized(string what, GraphNodeSnapshot[] nodes, GraphConnectionSnapshot[] edges, Guid value, string? note, Guid node) => InParticles(library, what, 8, nodes, edges, value, note, node);
    }

    /// <summary>These nodes give the size of `count` CPU particles at their birth: all live on, and only `note` is told, at `node`.</summary>
    internal static void InParticles(string library, string what, int count, GraphNodeSnapshot[] nodes, GraphConnectionSnapshot[] edges, Guid value, string? note, Guid node)
    {
        var (graph, _, _) = Emitting(stage => Constant(stage, "EmissionBurst", "value", count));
        var both = Node("ScalarToVector2");
        graph = InSystem(graph, "CpuParticleSpawn", stage =>
        {
            var output = stage.Nodes.Single(item => CpuParticleSchema.Name(item.Kind) == "CpuParticleAttributesOutput");
            return stage with { Nodes = [.. stage.Nodes, .. nodes, both], Connections = [.. stage.Connections.Where(edge => edge.TargetNodeId != output.Id || edge.TargetPortId != "size"),
                .. edges, new(value, both.Id, "a", GraphNodeDefinition.Find(nodes.Single(item => item.Id == value).Kind)!.OutputPorts?.FirstOrDefault()?.Id), new(both.Id, output.Id, "size")] };
        });
        Plays(what, graph, library, count, note, node);
    }

    private static void Groups(string library)
    {
        var (graph, life) = Group(-1, 0);
        using (var host = Play(graph, library))
        {
            Require(host.ActiveCount == 0, "A group with a Life Time below 0 ends at once.");
            Told("a Life Time below 0", host, graph, "GroupLife", life);
        }
        Guid delay;
        (graph, delay) = Group(5, -1);
        using (var host = Play(graph, library))
        {
            Require(host.ActiveCount == 1, "A Delay below 0 starts the group at once.");
            Told("a Delay below 0", host, graph, "Delay", delay);
        }
        // One Signal that starts more nodes than a step may run: seven Sequences of 8 one after the other.
        var start = Node("OnStart");
        var hit = Node("SpawnableGroup") with { ChildGraph = new([Node("LifeTime")], []) };
        var chain = Enumerable.Range(0, 7).Select(_ => Node("Sequence", FinishFixtures.Parameter("outputs", "int", 8))).ToArray();
        var wires = new List<GraphConnectionSnapshot> { new(start.Id, chain[0].Id, "signal", "then") };
        for (var at = 1; at < chain.Length; at++)
            for (var pin = 0; pin < 8; pin++) wires.Add(new(chain[at - 1].Id, chain[at].Id, "signal", "then_" + pin));
        wires.Add(new(chain[^1].Id, hit.Id, "spawn", "then_0"));
        graph = new GraphSnapshot([start, .. chain, hit], [.. wires]) { AutoDestroyWhenIdle = false };
        using (var host = Play(graph, library))
        {
            var told = host.Report().Values.Where(note => note.Note == "Endless").ToArray();
            Require(told is [var one] && one.Locate(graph) is { } where && chain.Any(node => node.Id == where.NodeId), "Two million Signals in one step: " + Notes(host));
        }
    }

    // A Loop Clock whose loops have no length, or too little to count them, stands still: in the Effect Graph and in the Update of a particle.
    private static void Loops(string library)
    {
        foreach (var length in new[] { 0d, 1e-20 })
        {
            var clock = Node("LoopClock", Number("length", length));
            using (var host = Play(new GraphSnapshot([clock], []) { AutoDestroyWhenIdle = false }, library))
            {
                Require(host.Report().Failure is null, $"A loop of {length} seconds stops the effect.");
                Told($"a loop of {length} seconds", host, new([clock], []), "Loop", clock.Id);
            }
            var (graph, _, _) = Emitting(stage => Constant(stage, "EmissionBurst", "value", 3));
            graph = InSystem(graph, "CpuParticleUpdate", stage => stage with { Nodes = [.. stage.Nodes, clock] });
            Plays($"a loop of {length} seconds in an Update", graph, library, 3, "Loop", clock.Id);
        }
    }

    // Edits of a playing effect in the Live Preview: a wrong value is told, and after the next edit only what is still wrong.
    private static void Edited(string library)
    {
        var go = Node("InputSignal", FinishFixtures.Parameter("name", "string", "Go"));
        var group = Node("SpawnableGroup") with { ChildGraph = new([Node("LifeTime", Number("seconds", 100))], []) };
        var delay = Node("Delay", Number("seconds", 0));
        GraphSnapshot With(double seconds) => new GraphSnapshot([go, delay with { Parameters = [Number("seconds", seconds)] }, group],
            [new(go.Id, delay.Id, "signal", "then"), new(delay.Id, group.Id, "spawn", "then")]) { AutoDestroyWhenIdle = false };
        var graph = With(0);
        using var host = Play(graph, library);
        var step = Frames;
        void Edit(double seconds)
        {
            Require(PackageParameterDelta.TryCreatePayload(graph, With(seconds), step, out var payload), "A changed number needs no new package.");
            graph = With(seconds);
            var json = payload!.AsSpan(CompiledPreviewProtocol.HeaderSize).ToArray();
            var apply = Marshal.GetDelegateForFunctionPointer<ApplyDelta>(NativeLibrary.GetExport(NativeLibrary.Load(library), "libera_spawnable_host_apply_parameter_delta"));
            Require(apply(host.Host, json, (ulong)json.Length) == 0, "The edit was refused.");
            host.SendSignal(go.Id);
            host.Advance(step++ / 60.0, 1 / 60.0);
        }
        Edit(-3);
        Require(host.ActiveCount == 1, "A Delay edited to -3 is no Delay.");
        Told("a Delay edited to -3", host, graph, "Delay", delay.Id);
        Edit(5);
        Require(host.ActiveCount == 1 && host.Report().Values.Count == 0, "The Delay is good again: " + Notes(host));
        Edit(-1);
        Require(host.ActiveCount == 2, "A Delay edited to -1 is no Delay.");
        Told("a Delay edited to -1", host, graph, "Delay", delay.Id);
    }

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int ApplyDelta(ulong host, byte[] json, ulong length);

    private static (GraphSnapshot Graph, Guid Node) Group(double seconds, double wait)
    {
        var start = Node("OnStart");
        var delay = Node("Delay", Number("seconds", wait));
        var time = Node("Float", Number("value", seconds));
        var life = Node("LifeTime");
        var group = Node("SpawnableGroup") with { Name = "group", ChildGraph = new([time, life], [new(time.Id, life.Id, "seconds")]) };
        return (new GraphSnapshot([start, delay, group], [new(start.Id, delay.Id, "signal", "then"), new(delay.Id, group.Id, "spawn", "then")]) { AutoDestroyWhenIdle = false },
            wait < 0 ? delay.Id : life.Id);
    }

    // One CPU system that lives longer than the test, whose Emission `change` rewrites. Burst: the start burst's node.
    private static (GraphSnapshot Graph, Guid Burst, Guid Rate) Emitting(Func<GraphSnapshot, GraphSnapshot> change)
    {
        var owner = Guid.NewGuid();
        var emission = ParticleEmission.Create(owner, 0, 0);
        var stage = emission.ChildGraph!;
        var system = FinishFixtures.Cpu(life: 100, rate: 0);
        system = system with { ChildGraph = system.ChildGraph! with { Nodes = [emission with { ChildGraph = change(stage) }, .. system.ChildGraph.Nodes.Where(node => node.Kind.Value != "ParticleEmission")] } };
        return (new GraphSnapshot([system], []) { AutoDestroyWhenIdle = false }, stage.Nodes.Single(node => node.Kind.Value == "EmissionBurst").Id,
            stage.Nodes.Single(node => node.Kind.Value == "EmitterRate").Id);
    }

    private static GraphSnapshot Constant(GraphSnapshot stage, string kind, string pin, double value)
    {
        var target = stage.Nodes.Single(node => node.Kind.Value == kind);
        var number = Node("Float", Number("value", value));
        return stage with { Nodes = [.. stage.Nodes, number], Connections = [.. stage.Connections, new(number.Id, target.Id, pin)] };
    }

    private static GraphSnapshot InSystem(GraphSnapshot graph, string stage, Func<GraphSnapshot, GraphSnapshot> change)
    {
        var system = graph.Nodes.Single();
        return graph with { Nodes = [system with { ChildGraph = system.ChildGraph! with { Nodes = [.. system.ChildGraph.Nodes.Select(node =>
            CpuParticleSchema.Name(node.Kind) == stage ? node with { ChildGraph = change(node.ChildGraph!) } : node)] } }] };
    }

    private static void Plays(string what, GraphSnapshot graph, string library, int particles, string? note, Guid node, int tolerance = 0)
    {
        using var host = Play(graph, library);
        var alive = (long)host.ReadStatistics().CpuParticles;
        Require(Math.Abs(alive - particles) <= tolerance, $"{what}: {alive} particles; expected {particles}.");
        if (note is null) Require(host.Report().Values.Count == 0, $"{what} is a good value: {Notes(host)}");
        else Told(what, host, graph, note, node);
    }

    private static void Told(string what, EditorNativeHostSession host, GraphSnapshot graph, string note, Guid node)
    {
        var told = host.Report().Values.Where(item => item.Note == note).ToArray();
        Require(told.Length == 1, $"{what} is told once: {Notes(host)}");
        var place = told[0].Locate(graph);
        Require(place?.NodeId == node, $"{what}: at {place?.Name}, expected {node}.");
        Console.WriteLine($"{what}: {told[0].Describe(place)}");
    }

    private static string Notes(EditorNativeHostSession host) => "[" + string.Join(", ", host.Report().Values.Select(item => item.Note)) + "]";

    private static EditorNativeHostSession Play(GraphSnapshot graph, string library)
    {
        var host = new EditorNativeHostSession(SpawnableGroupPackage.Compile(graph), library);
        for (var step = 0; step < Frames; step++) host.Advance(step / 60.0, step == 0 ? 0 : 1 / 60.0);
        return host;
    }

    private static GraphNodeSnapshot Node(string kind, params NodeParameterSnapshot[] parameters) => FinishFixtures.Node(kind, parameters);
    private static NodeParameterSnapshot Number(string id, double value) => FinishFixtures.Parameter(id, "float", value);
    private static void Require(bool condition, string message) { if (!condition) throw new InvalidOperationException(message); }
}
