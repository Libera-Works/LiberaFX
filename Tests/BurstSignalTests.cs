using System.Text.Json;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Preview;
using static LiberaFx.Tests.FinishFixtures;

namespace LiberaFx.Tests;

// A Signal that fires the burst of a particle system does the same in a Spawnable Group as outside one, whether it comes from
// the instance's start, from later in its own graph, or from the game through the root. CPU: the particles that live. GPU: the
// running total that the engines read (gpuBurstTriggers), whose difference is the number of particles they spawn.
// A graph with the old Burst pins is changed to the Emission stage, which counts by itself. The burst node of its
// own that such pins became once is gone: no package holds it, and Core refuses one that does.
internal static class BurstSignalTests
{
    private const int FireStep = 30, Steps = 40;
    private enum From { Start, Later, Game }

    public static void Run(string library)
    {
        var wrong = new List<string>();
        foreach (var gpu in new[] { false, true })
        foreach (var from in Enum.GetValues<From>())
        foreach (var pins in new[] { "3", "wired 5", "old pins 3", "old pins wired 5" })
        {
            var count = pins.EndsWith('5') ? 5 : 3;
            foreach (var instances in new[] { 0, 1, 2 }) // 0: the system is at the root of the effect
            {
                var expected = $"0 -> {count * Math.Max(1, instances)}";
                var played = Play(Graph(gpu, from, count, pins.Contains("wired"), pins.StartsWith("old"), instances), gpu, from, library);
                var title = $"{(gpu ? "GPU" : "CPU")}, {(instances == 0 ? "at the root" : $"{instances} instance(s) of a group")}, Signal from {from}, count {pins}";
                Console.WriteLine($"{title}: {played}");
                if (played != expected) wrong.Add($"{title}: {played} and not {expected}");
            }
        }
        foreach (var gpu in new[] { false, true })
            if (Both(gpu) is { } problem) wrong.Add(problem);
        if (Pause(library) is { } paused) wrong.Add(paused);
        if (OldNode(library) is { } accepted) wrong.Add(accepted);
        if (wrong.Count != 0) throw new InvalidOperationException(string.Join("\n", wrong));
        Console.WriteLine("Burst Signals passed.");
    }

    // ---- A burst while the time stands still (#574, docs/design/gpu-children.md §8.5) ----
    // A CPU and a GPU system with the same emission: PauseStart particles at time 0, and PauseBurst for each "Go" of the game. What is
    // triggered in a pause is born when time moves, all of it together. The engines play pause-burst.lfxp in their fixed step checks
    // (Libera.Runtime.FixedStep, LiberaFixedStepVerification, fixed_step_smoke); here the CPU system plays, which is their reference.
    internal const int PauseStart = 2, PauseBurst = 3;

    internal static void WritePause(string directory)
    {
        var graph = PauseGraph();
        File.WriteAllBytes(Path.Combine(directory, "pause-burst.lfxp"), SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph)));
        File.WriteAllLines(Path.Combine(directory, "pause-burst.txt"),
            new[] { "cpu", "gpu" }.Select(role => $"{role} {graph.Nodes.Single(node => node.Name == role).Id:D}"));
    }

    private static GraphSnapshot PauseGraph()
    {
        var game = Node("InputSignal", Parameter("name", "string", "Go"));
        var both = Node("Sequence", Parameter("outputs", "int", 2));
        GraphNodeSnapshot[] systems = [Emitting(Cpu(1000, 0)), Emitting(Gpu(1000, 0))];
        return (new GraphSnapshot([game, both, .. systems],
        [
            new(game.Id, both.Id, "signal", "then"), new(both.Id, systems[0].Id, Pin(systems[0].Id), "then_0"),
            new(both.Id, systems[1].Id, Pin(systems[1].Id), "then_1")
        ]) with { AutoDestroyWhenIdle = false }).Alike();

        static string Pin(Guid system) => ParticleEmission.PortId(ParticleEmission.DerivedId(system, "burstSignal"));
        static GraphNodeSnapshot Emitting(GraphNodeSnapshot system) => system with
        {
            ChildGraph = system.ChildGraph! with
            {
                Nodes = [ParticleEmission.Create(system.Id, 0, PauseStart, PauseBurst, true),
                    .. system.ChildGraph.Nodes.Where(node => !ParticleEmission.IsStage(node.Kind))]
            }
        };
    }

    private static string? Pause(string library)
    {
        var graph = PauseGraph();
        using var session = new EditorNativeHostSession(SpawnableGroupPackage.Compile(graph), library);
        var go = graph.Nodes.Single(node => node.Kind == Node("InputSignal").Kind).Id;
        var counts = new List<ulong>();
        void Advance(double time, double delta, bool fire = false)
        {
            if (fire) session.SendSignal(go);
            session.Advance(time, delta);
            counts.Add((ulong)session.ReadStatistics().CpuParticles);
        }
        Advance(0, 0); // the first step, at time 0
        Advance(1 / 60.0, 1 / 60.0);
        Advance(1 / 60.0, 0, true);
        Advance(1 / 60.0, 0);
        Advance(1 / 60.0, 0, true);
        Advance(2 / 60.0, 1 / 60.0);
        Advance(3 / 60.0, 1 / 60.0);
        var (played, expected) = (string.Join(" ", counts), "2 2 2 2 2 8 8");
        Console.WriteLine($"CPU, two bursts in a pause: {played}");
        return played == expected ? null : $"CPU, two bursts in a pause: {played} and not {expected}";
    }

    private static GraphSnapshot Graph(bool gpu, From from, int count, bool wired, bool oldPins, int instances)
    {
        var system = gpu ? Gpu(2, 0) : Cpu(2, 0);
        // Only the Signal emits. The old pins belong to a system without an Emission stage: the converter gives it one.
        var stage = ParticleEmission.Create(system.Id, 0, 0, wired ? 0 : count, true);
        var others = system.ChildGraph!.Nodes.Where(node => !ParticleEmission.IsStage(node.Kind));
        system = system with { ChildGraph = system.ChildGraph with { Nodes = oldPins ? [.. others] : [stage, .. others] } };
        if (oldPins)
        {
            var parameters = system.Parameters!.Where(item => item.Id is not ("rate" or "burst"));
            system = system with { Parameters = [.. parameters.Select(Quiet), Parameter("burstCount", "float", wired ? 0d : count),
                .. gpu ? Array.Empty<NodeParameterSnapshot>() : [Parameter("rate", "float", 0d), Parameter("burst", "int", 0)]] };
        }
        string Pin(string role) => oldPins ? role == "burstSignal" ? "burstTrigger" : role : ParticleEmission.PortId(ParticleEmission.DerivedId(system.Id, role));

        var nodes = new List<GraphNodeSnapshot> { system };
        var edges = new List<GraphConnectionSnapshot>();
        if (wired)
        {
            var value = Node("Float", Parameter("value", "float", (double)count));
            nodes.Add(value);
            edges.Add(new(value.Id, system.Id, Pin("burstCount")));
        }
        var game = Node("InputSignal", Parameter("name", "string", "Go"));
        var input = Node("SpawnInputSignal") with { Name = "Go" };
        var source = from != From.Game ? Node("OnStart") : instances == 0 ? game : input;
        nodes.Add(source);
        if (from == From.Later)
        {
            var delay = Node("Delay", Parameter("seconds", "float", 0.25));
            nodes.Add(delay);
            edges.Add(new(source.Id, delay.Id, "signal", "then"));
            source = delay;
        }
        edges.Add(new(source.Id, system.Id, Pin("burstSignal"), "then"));
        var scope = new GraphSnapshot(nodes, edges);
        if (instances == 0) return (scope with { AutoDestroyWhenIdle = false }).Alike();

        var group = Node("SpawnableGroup") with { ChildGraph = scope };
        var start = Node("OnStart");
        var both = Node("Sequence", Parameter("outputs", "int", 2));
        List<GraphConnectionSnapshot> root = [new(start.Id, both.Id, "signal", "then"), new(both.Id, group.Id, "spawn", "then_0")];
        if (instances == 2) root.Add(new(both.Id, group.Id, "spawn", "then_1"));
        if (from == From.Game) root.Add(new(game.Id, group.Id, SpawnableGroupSchema.PortId(input.Id), "then"));
        return (new GraphSnapshot(from == From.Game ? [start, both, group, game] : [start, both, group], root) with { AutoDestroyWhenIdle = false }).Alike();
    }

    // The type id of the old burst node: that of the system with four bytes changed.
    private static Guid OldNodeType(Guid system)
    {
        var type = system.ToByteArray(bigEndian: true);
        foreach (var (at, value) in new[] { (0, 0x4c), (1, 0x42), (2, 0x46), (3, 0x58) }) type[at] ^= (byte)value;
        return new(type, bigEndian: true);
    }

    // A package that holds the old burst node is refused like one that holds any node nobody knows. The node is made from the
    // one that starts a group with one number: a Signal with one Float too.
    private static string? OldNode(string library)
    {
        var (system, start) = (Cpu(2, 0), Node("OnStart"));
        var input = Node("SpawnInputFloat") with { Name = "Count" };
        var group = Node("SpawnableGroup") with { ChildGraph = new([input], []) };
        var package = SpawnableGroupPackage.Compile(new GraphSnapshot([system, start, group], [new(start.Id, group.Id, "spawn", "then")]) { AutoDestroyWhenIdle = false });
        var spawn = package.Templates.Single().SignalTypeId.ToByteArray(bigEndian: true);
        var (old, unknown) = (Result(OldNodeType(system.Id)), Result(Guid.NewGuid()));
        Console.WriteLine($"A package with the old burst node: {old}; with an unknown node: {unknown}");
        return old == unknown && old != "loads" ? null : $"a package with the old burst node: {old}; with an unknown node: {unknown}";

        string Result(Guid type)
        {
            var code = package.ParentBytecode.ToArray();
            var at = code.AsSpan().IndexOf(spawn);
            type.ToByteArray(bigEndian: true).CopyTo(code, at);
            if (code.AsSpan().IndexOf(spawn) >= 0) throw new InvalidOperationException("The start of the group is in the bytecode twice.");
            try { using var session = new EditorNativeHostSession(package with { ParentBytecode = code, Templates = [] }, library); return "loads"; }
            catch (NativeHostException error) { return $"refused with result {error.Result}"; }
        }
    }

    // An old pin beside an Emission stage is refused: it is not a Signal that is lost in silence.
    private static string? Both(bool gpu)
    {
        var graph = Graph(gpu, From.Start, 3, false, false, 1);
        var group = graph.Nodes.Single(node => node.ChildGraph is not null);
        var child = group.ChildGraph!;
        child = child with { Connections = [.. child.Connections.Select(edge => edge with { TargetPortId = "burstTrigger" })] };
        graph = graph with { Nodes = [.. graph.Nodes.Select(node => node.Id == group.Id ? group with { ChildGraph = child } : node)] };
        try { SpawnableGroupPackage.Compile(graph); }
        catch (Exception error) { Console.WriteLine($"{(gpu ? "GPU" : "CPU")}, an old pin beside an Emission stage: {error.Message}"); return null; }
        return $"{(gpu ? "GPU" : "CPU")}: an old Burst pin beside an Emission stage compiles";
    }

    // The program of a GPU system holds its rate and its first burst too.
    private static NodeParameterSnapshot Quiet(NodeParameterSnapshot item)
    {
        if (item.Id != LiberaFx.Services.Gpu.GpuParticleEditorService.ParameterId) return item;
        var state = System.Text.Json.Nodes.JsonNode.Parse(item.Value.GetRawText())!;
        var program = state.AsObject().Single(entry => entry.Key.Equals("program", StringComparison.OrdinalIgnoreCase)).Value!.AsObject();
        foreach (var name in program.Select(entry => entry.Key).Where(key => key.ToLowerInvariant() is "spawnrate" or "initialburst").ToArray()) program[name] = 0;
        return item with { Value = JsonSerializer.SerializeToElement(state) };
    }

    // The particles (CPU) or the total (GPU) just before the Signal is due and at the end, over all instances.
    private static string Play(GraphSnapshot graph, bool gpu, From from, string library)
    {
        var package = SpawnableGroupPackage.Compile(graph);
        var system = graph.Nodes.Concat(graph.Nodes.SelectMany(node => node.Kind.Value == "SpawnableGroup" ? node.ChildGraph!.Nodes : []))
            .Single(node => ParticleEmission.IsContainer(node.Kind)).Id;
        var old = OldNodeType(system).ToByteArray(bigEndian: true);
        if (package.Templates.Select(template => template.Bytecode).Append(package.ParentBytecode).Any(code => code.AsSpan().IndexOf(old) >= 0)) return "the package holds the old burst node";

        using var session = new EditorNativeHostSession(package, library);
        var before = "0"; // a Signal of On Start has done its work after the first step: nothing comes before it
        for (var step = 0; step <= Steps; step++)
        {
            if (step == (from == From.Later ? 10 : FireStep) && from != From.Start) before = Total();
            if (step == FireStep && from == From.Game) session.SendSignal(graph.Nodes.Single(node => node.Kind == Node("InputSignal").Kind).Id);
            session.Advance(step / 60.0, step == 0 ? 0 : 1 / 60.0);
        }
        return $"{before} -> {Total()}";

        string Total()
        {
            if (!gpu) return session.ReadStatistics().CpuParticles.ToString();
            var total = 0d;
            if (package.Templates.Count == 0) return session.ReadRoot(Counter(package.RootRenderConfiguration)).Lanes[0].ToString();
            var counter = Counter(package.Templates.Single().RenderConfiguration);
            foreach (var (container, instance) in session.ActiveInstances) total += session.Read(container, instance, counter).Lanes[0];
            return total.ToString();
        }
    }

    private static Guid Counter(byte[] renderConfiguration)
    {
        using var render = JsonDocument.Parse(renderConfiguration);
        return render.RootElement.GetProperty("gpuBurstTriggers").EnumerateArray().Single().GetProperty("countNodeId").GetGuid();
    }
}
