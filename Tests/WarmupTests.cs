using System.Diagnostics;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Preview;

namespace LiberaFx.Tests;

// #419: an effect with an Effect Warmup of W seconds shows at any time what it shows W seconds later without one: as many
// particles, the same ones (ids), in the same places, with the same colours and sizes, and the same groups. Every bundled
// effect says it for its CPU particles, alone and in an effect world; then what no bundled effect has.
internal static class WarmupTests
{
    private const double Ahead = 1.5;
    private static readonly int[] Steps = [0, 1, 20, 75];

    public static void Run(string library)
    {
        var different = new List<string>();
        var (compared, unseen) = (0, 0);
        foreach (var path in Directory.GetFiles(Path.Combine(AppContext.BaseDirectory, "Assets", "Samples"), "*.lfxproj").Order(StringComparer.Ordinal))
        {
            var root = (EffectNodeAssets.Load(path).Root with { WarmupTime = 0 }).Alike();
            var name = Path.GetFileNameWithoutExtension(path);
            var seen = Compare(name, root, different, false);
            Compare(name + " in an effect world", root, different, true);
            if (seen) compared++;
            else unseen++;
        }
        foreach (var (name, graph) in Cases())
            if (!Compare(name, graph, different, false)) different.Add(name + ": no particles at all");
        if (different.Count != 0) throw new InvalidOperationException($"{different.Count} differences ({compared} compared):\n" + string.Join("\n", different));
        Signals(library);
        Refusals();
        Cost(library);
        Console.WriteLine($"Warmup passed ({compared} bundled effects show {Ahead} s earlier what they show without it; {unseen} have no CPU particles then).");

        bool Compare(string name, GraphSnapshot graph, List<string> different, bool world)
        {
            var rate = graph.FixedStepRate == 0 ? 60 : graph.FixedStepRate;
            var late = Play(graph, library, (int)Math.Round(Ahead * 60), world);
            var early = Play(graph with { WarmupTime = Ahead, WarmupFps = 60 }, library, 0, world);
            for (var step = 0; step < Steps.Length; step++)
                if (Difference(late[step], early[step]) is { } difference)
                {
                    different.Add($"{name} ({rate} steps/s), step {Steps[step]}: {difference}");
                    break;
                }
            return late.Any(points => points.Count != 0);
        }
    }

    // For the engines: a bundled effect as it is, and with an Effect Warmup of 3.5 s (210 steps); then on the GPU, a fountain and a
    // group whose particles begin in the warm-up (#562), and the same with the most steps that there can be.
    internal static void WriteFixtures(string directory)
    {
        var graph = (EffectNodeAssets.Load(Path.Combine(AppContext.BaseDirectory, "Assets", "Samples", "ReferenceSmoke.lfxproj")).Root with
            { WarmupTime = 0, AutoDestroyWhenIdle = false }).Alike();
        static GraphSnapshot Sample(string name) => EffectNodeAssets.Load(Path.Combine(AppContext.BaseDirectory, "Assets", "Samples", name + ".lfxproj")).Root with { WarmupTime = 0 };
        var fountain = Sample("CpuFountain");
        var (start, wait) = (FinishFixtures.Node("OnStart"), Seconds("Delay", 1.21));
        var late = FinishFixtures.Node("SpawnableGroup") with { ChildGraph = Sample("CpuRadial") };
        var gpu = ManyRenderersFixture.OnGpu((Graph([.. fountain.Nodes, start, wait, late], [.. fountain.Connections,
            new(start.Id, wait.Id, "signal", "then"), new(wait.Id, late.Id, "spawn", "then")]) with { AutoDestroyWhenIdle = false }).Alike());
        foreach (var (name, effect) in new[] { ("warmup-none", graph), ("warmup", graph with { WarmupTime = 3.5, WarmupFps = 60 }),
                     ("warmup-gpu-none", gpu), ("warmup-gpu", gpu with { WarmupTime = 3.5, WarmupFps = 60 }),
                     ("warmup-gpu-long", gpu with { WarmupTime = 20, WarmupFps = 60 }) }) // #630: more than one advance takes
            File.WriteAllBytes(Path.Combine(directory, name + ".lfxp"), SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(effect)));
    }

    private static IEnumerable<(string Name, GraphSnapshot Graph)> Cases()
    {
        yield return ("a rate and a burst", Graph([FinishFixtures.Cpu(0.5, 30)], []));
        yield return ("a fixed step", Graph([FinishFixtures.Cpu(0.5, 30)], []) with { FixedStepRate = 30 });

        var start = FinishFixtures.Node("OnStart");
        var fed = FinishFixtures.Cpu(0.5, 0);
        fed = Emitting(fed, ParticleEmission.Create(fed.Id, 0, 0, 7, true));
        var burst = ParticleEmission.PortId(ParticleEmission.DerivedId(fed.Id, "burstSignal"));
        foreach (var seconds in new[] { 1.21, 1.6 }) // in the warm-up, between two steps of it, and after it
        {
            var delay = Seconds("Delay", seconds);
            yield return ($"a burst after {seconds} s", Graph([start, delay, fed], [new(start.Id, delay.Id, "signal", "then"), new(delay.Id, fed.Id, burst, "then")]));
        }

        var curved = FinishFixtures.Cpu(0.5, 0);
        var (time, twenty) = (FinishFixtures.Node("Time"), FinishFixtures.Node("Multiply", FinishFixtures.Parameter("b", "float", 20d)));
        var emission = ParticleEmission.Create(curved.Id, 0, 0);
        var rate = emission.ChildGraph!.Nodes.Single(node => node.Kind.Value == "EmitterRate");
        emission = emission with { ChildGraph = new([.. emission.ChildGraph.Nodes, time, twenty],
            [.. emission.ChildGraph.Connections, new(time.Id, twenty.Id, "a"), new(twenty.Id, rate.Id, "rate")]) };
        yield return ("a rate over Time", Graph([Emitting(curved, emission)], []));

        var begin = FinishFixtures.Node("OnStart");
        var group = FinishFixtures.Node("SpawnableGroup") with { ChildGraph = new([FinishFixtures.Cpu(0.5, 30), Seconds("LifeTime", 2.9)], []) };
        var wait = Seconds("Delay", 0.3);
        yield return ("a group that begins later", Graph([begin, wait, group], [new(begin.Id, wait.Id, "signal", "then"), new(wait.Id, group.Id, "spawn", "then")]));
        yield return ("an effect that ends in play", Graph([FinishFixtures.Cpu(0.5, 30), Seconds("LifeTime", 1.8)], []));
        yield return ("sparks of rockets that die", FinishFixtures.CpuRockets());
    }

    // What the effect would have sent to the game during the warm-up is not sent; from then on it sends as without one.
    private static void Signals(string library)
    {
        var start = FinishFixtures.Node("OnStart");
        GraphNodeSnapshot Out(string name) => FinishFixtures.Node("OutputSignal", FinishFixtures.Parameter("name", "string", name));
        var (wait, late, first, second, third) = (Seconds("Delay", 0.7), Seconds("Delay", 1.0), Out("begun"), Out("passed"), Out("coming"));
        GraphNodeSnapshot Both() => FinishFixtures.Node("Sequence", FinishFixtures.Parameter("outputs", "int", 2)); // a Signal output has one destination
        var (begin, middle) = (Both(), Both());
        var graph = Graph([start, begin, wait, middle, late, first, second, third], [new(start.Id, begin.Id, "signal", "then"),
            new(begin.Id, first.Id, "signal", "then_0"), new(begin.Id, wait.Id, "signal", "then_1"), new(wait.Id, middle.Id, "signal", "then"),
            new(middle.Id, second.Id, "signal", "then_0"), new(middle.Id, late.Id, "signal", "then_1"), new(late.Id, third.Id, "signal", "then")]);
        foreach (var (warmup, expected) in new[] { (0d, "begun passed coming"), (Ahead, "coming") })
        {
            using var session = new EditorNativeHostSession(SpawnableGroupPackage.Compile(graph with { WarmupTime = warmup }), library);
            for (var step = 0; step <= 120; step++) session.Advance(step / 60.0, step == 0 ? 0 : 1 / 60.0);
            var heard = string.Join(' ', session.GameIoEvents.Select(item => item.PortName));
            if (heard != expected) throw new InvalidOperationException($"The game hears '{heard}' with a Warmup of {warmup} s, not '{expected}'.");
        }
    }

    private static void Refusals()
    {
        var plain = Graph([FinishFixtures.Cpu(0.5, 30)], []);
        var bytes = SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(plain));
        var warmed = SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(plain with { WarmupTime = 2, WarmupFps = 50 }));
        if (warmed.Length != bytes.Length + 10 || SpawnableGroupPackageBinary.Deserialize(warmed) is not { WarmupTime: 2, WarmupFps: 50 } ||
            SpawnableGroupPackageBinary.Deserialize(bytes) is not { WarmupTime: 0 })
            throw new InvalidOperationException("The Effect Warmup is not in the package as it should be.");
        Refused(plain with { WarmupTime = 20.1 }, "1200");
        Refused(plain with { WarmupTime = 11, FixedStepRate = 120 }, "1200");
        SpawnableGroupPackage.Compile(plain with { WarmupTime = 20 });

        var start = FinishFixtures.Node("OnStart");
        var group = FinishFixtures.Node("SpawnableGroup") with { ChildGraph = new([FinishFixtures.Cpu(0.5, 30), Seconds("LifeTime", 1)], []) { WarmupTime = 1 } };
        var grouped = Graph([start, group], [new(start.Id, group.Id, "spawn", "then")]);
        Refused(grouped, "Warmup");
        if (WarmupHints.Of(grouped, 0).Single() != (group.Id, WarmupHints.GroupText)) throw new InvalidOperationException("The Problems list does not name the group.");
        var (gpu, fluid) = (FinishFixtures.Node("GpuParticle"), new GraphNodeSnapshot(Guid.NewGuid(), LiberaFx.Services.Gpu.GpuParticleEditorService.FluidKind, "Water", 0, 0, FinishFixtures.Node("GpuParticle").PortType, FinishFixtures.Node("GpuParticle").PortCategory));
        if (WarmupHints.Of(Graph([gpu, fluid], []), 1).Single() != (fluid.Id, WarmupHints.FluidText) || WarmupHints.Of(Graph([fluid], []), 0).Any())
            throw new InvalidOperationException("The Problems list does not name the fluid, or it names the GPU particle.");

        static void Refused(GraphSnapshot graph, string part)
        {
            try { SpawnableGroupPackage.Compile(graph); }
            catch (InvalidDataException error) when (error.Message.Contains(part, StringComparison.Ordinal)) { return; }
            throw new InvalidOperationException($"Not refused with '{part}'.");
        }
    }

    // How long the first frame takes, for the guide (no limit here: a busy computer says nothing about the effect).
    private static void Cost(string library)
    {
        foreach (var name in new[] { "CpuFountain", "ReferenceSmoke" })
        {
            var root = EffectNodeAssets.Load(Path.Combine(AppContext.BaseDirectory, "Assets", "Samples", name + ".lfxproj")).Root;
            var package = SpawnableGroupPackage.Compile((root with { WarmupTime = 3, WarmupFps = 60 }).Alike());
            var best = double.MaxValue;
            var particles = 0ul;
            for (var round = 0; round < 5; round++)
            {
                using var session = new EditorNativeHostSession(package, library);
                var clock = Stopwatch.GetTimestamp();
                session.Advance(0);
                best = Math.Min(best, Stopwatch.GetElapsedTime(clock).TotalMilliseconds);
                particles = (ulong)session.ReadStatistics().CpuParticles;
            }
            Console.WriteLine(FormattableString.Invariant($"{name}: a Warmup of 3 s (180 steps, {particles} particles at its end) takes {best:0.0} ms in the first frame."));
        }
    }

    private static GraphSnapshot Graph(GraphNodeSnapshot[] nodes, GraphConnectionSnapshot[] edges) => new(nodes, edges) { AutoDestroyWhenIdle = false };
    private static GraphNodeSnapshot Seconds(string kind, double seconds) => FinishFixtures.Node(kind, FinishFixtures.Parameter("seconds", "float", seconds));
    private static GraphNodeSnapshot Emitting(GraphNodeSnapshot cpu, GraphNodeSnapshot emission) => cpu with
    {
        Parameters = [.. cpu.Parameters!.Where(item => item.Id is not ("rate" or "burst"))],
        ChildGraph = cpu.ChildGraph! with { Nodes = [.. cpu.ChildGraph.Nodes.Where(node => !ParticleEmission.IsStage(node.Kind)), emission] }
    };

    private static string? Difference(List<double[]> without, List<double[]> with)
    {
        if (without.Count != with.Count) return $"{without.Count} particles without a Warmup, {with.Count} with one";
        for (var index = 0; index < without.Count; index++)
            for (var value = 0; value < without[index].Length; value++)
                if (Math.Abs(without[index][value] - with[index][value]) > 1e-5 * Math.Max(1, Math.Abs(without[index][value])))
                    return $"particle {index} of {without.Count}: ({Text(without[index])}) without, ({Text(with[index])}) with";
        return null;
        static string Text(double[] values) => string.Join(", ", values.Select(value => FormattableString.Invariant($"{value:R}")));
    }

    /// <summary>id, position, colour and size of every CPU particle at each of <see cref="Steps"/>, <paramref name="later"/> steps later.</summary>
    private static List<double[]>[] Play(GraphSnapshot graph, string library, int later, bool world)
    {
        var package = SpawnableGroupPackage.Compile(graph);
        using var session = new EditorNativeHostSession(package, library);
        if (world) session.UseEffectWorld();
        if (package.GameIoPorts.Any(port => port.Kind == GameIoPortKind.OwnerMatrix)) session.StartAt(EffectNodePlayTests.Translation([0, 0, 0]));
        var result = new List<List<double[]>>();
        for (var step = 0; step <= Steps[^1] + later; step++)
        {
            if (session.RootVisible) session.Advance(step / 60.0, step == 0 ? 0 : 1 / 60.0);
            if (!Steps.Contains(step - later)) continue;
            result.Add(!session.RootVisible ? [] : [.. session.ActiveInstances.Prepend((Guid.Empty, 0ul)).SelectMany(scope =>
                session.ReadStatistics().SystemList.SelectMany(system => session.CpuParticleRecords(scope.Item1, scope.Item2, system.SystemId)))]);
        }
        return [.. result];
    }
}
