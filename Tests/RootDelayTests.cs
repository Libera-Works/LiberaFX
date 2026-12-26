using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.Preview;

namespace LiberaFx.Tests;

// #393: On Start -> Delay -> a burst of the root's own particles ends by itself, for CPU and GPU particles, alone and in an Effect
// node, as the same wait before a Spawnable Group always did. What the game or a loop feeds may go on, and stays.
internal static class RootDelayTests
{
    private const double CpuLife = 1.5, GpuLife = 0.75;
    private const int Longest = 300; // steps of 1/60 s

    public static void Run(string library)
    {
        var wrong = new List<string>();
        foreach (var gpu in new[] { false, true })
        {
            var (name, life) = gpu ? ("GPU", GpuLife) : ("CPU", CpuLife);
            foreach (var wait in new[] { 0, 0.3, 0.7, 0.7083, 1.0 }) // on a step and between two
                Ends($"{name}, Delay {wait} s", Fed(gpu, (start, system) => Through(start, system, Delay(wait))), wait, life);
            Ends($"{name}, the seconds come from a property of the game", Fed(gpu, (start, system) =>
            {
                var delay = Delay(9);
                return Given(Through(start, system, delay), "Wait", 0.5, delay.Id, "seconds");
            }), 0.5, life);
            Ends($"{name}, the count comes from a property of the game", Fed(gpu, (start, system) =>
            {
                return Given(Through(start, system, Delay(0.5)), "Count", 4, system.Id, Port(system, "burstCount"));
            }), 0.5, life);
            Ends($"{name}, two Delays one after the other", Fed(gpu, (start, system) => Through(start, system, Delay(0.4), Delay(0.4))), 0.8, life);
            Ends($"{name}, a Delay inside the Emission", Fed(gpu, (start, system) => InEmission(system, Delay(0.6))), 0.6, life);
            Ends($"{name}, nothing is wired to the burst", Fed(gpu, (start, system) => new([start, system], [])), null, life);

            var go = FinishFixtures.Node("InputSignal", FinishFixtures.Parameter("name", "string", "Go"));
            Stays($"{name}, On Start and a Signal of the game", Fed(gpu, (start, system) =>
            {
                var either = FinishFixtures.Node("SignalOr");
                return new([start, go, either, system], [new(start.Id, either.Id, "a", "then"), new(go.Id, either.Id, "b", "then"), new(either.Id, system.Id, Port(system, "burstSignal"), "signal")]);
            }), go.Id, IdleEndHints.Cause.Game, null);
            Stays($"{name}, a Signal of the game and a Delay", Fed(gpu, (start, system) => Through(go, system, Delay(0.2))), go.Id, IdleEndHints.Cause.Game, null);
            var clock = FinishFixtures.Node("LoopClock", FinishFixtures.Parameter("length", "float", 0.5));
            Stays($"{name}, a loop", Fed(gpu, (start, system) => new([clock, system], [new(clock.Id, system.Id, Port(system, "burstSignal"), "boundary")])),
                clock.Id, IdleEndHints.Cause.Loop, "Root.LoopNeverEnds");
        }
        if (IdleEndHints.GoesOn(new([WaitForSignalTests.System(0, false, rate: 30)], [])) is not [{ Cause: IdleEndHints.Cause.Rate }]) wrong.Add("a rate goes on");
        Unfinished(wrong);
        if (wrong.Count != 0) throw new InvalidOperationException(string.Join("\n", wrong));
        Console.WriteLine("The root ends after a Delay.");

        // wait: when the burst comes; null: never.
        void Ends(string name, GraphSnapshot graph, double? wait, double life)
        {
            var (alone, inside, later) = Play(name, graph);
            // How many GPU particles live is not known on the CPU: their longest life is waited for, also when none was born.
            var steps = wait is { } seconds ? (seconds + life) * 60 : life == GpuLife ? life * 60 : 0;
            if (alone is not { } end || end < steps - 0.01 || end > steps + 3) wrong.Add($"{name}: ends in step {alone} and not about {steps:0.#}");
            if (alone is not null && later != alone + 60) wrong.Add($"{name}: started 1 s later it ends in step {later} and not 60 after {alone}");
            if (alone != inside) wrong.Add($"{name}: alone {alone}, in an Effect node {inside}");
            if (IdleEndHints.GoesOn(graph).Count != 0 || IdleEndHints.Of(graph).Any()) wrong.Add($"{name}: the editor says that it goes on");
            if (EffectLengthMeasurement.Measure(graph, library) is var length && (length.Kind != EffectLengthKind.Ends && wait is not null ||
                length.Kind == EffectLengthKind.Ends && Math.Abs(length.Seconds * 60 - steps) > 3.5)) wrong.Add($"{name}: the preview measures {length}");
            if (wait is { } && graph.Nodes.Any(node => CpuParticleSchema.IsContainer(node.Kind)) && Born(graph) is var born && born != Math.Max(1, (int)Math.Ceiling(wait.Value * 60 - 1e-6)))
                wrong.Add($"{name}: born in step {born}, the burst comes at {wait * 60:0.#}"); // #562: in the step that ends with the Delay; the first has no time
        }

        void Stays(string name, GraphSnapshot graph, Guid node, IdleEndHints.Cause cause, string? problem)
        {
            var (alone, inside, _) = Play(name, graph);
            if (alone is not null || inside is not null) wrong.Add($"{name}: ends in step {alone}, in an Effect node {inside}");
            if (IdleEndHints.GoesOn(graph) is not [var item] || item.Node.Id != node || item.Cause != cause)
                wrong.Add($"{name}: the editor names {string.Join(", ", IdleEndHints.GoesOn(graph).Select(other => other.Node.Name + " " + other.Cause))}");
            if (IdleEndHints.Of(graph).Select(hint => hint.TextKey).SingleOrDefault() != problem) wrong.Add($"{name}: the Problems list");
        }

        (int? Alone, int? Inside, int? Later) Play(string name, GraphSnapshot graph)
        {
            var folder = Directory.CreateTempSubdirectory("liberafx-delay-").FullName;
            try
            {
                var path = Path.Combine(folder, "delay.lfxproj");
                WaitForSignalTests.Write(path, graph);
                var result = (EffectNodeEndTests.Alone(graph, library), EffectNodeEndTests.Inside(EffectNodeAssets.Load(path), library),
                    EffectNodeEndTests.Inside(EffectNodeAssets.Load(path), library, after: 1));
                Console.WriteLine($"{name}: alone {result.Item1?.ToString() ?? "stays"}, in an Effect node {result.Item2?.ToString() ?? "stays"}");
                return result;
            }
            finally { Directory.Delete(folder, true); }
        }

        // The step in which the first particle is there, or -1.
        int Born(GraphSnapshot graph)
        {
            using var session = new EditorNativeHostSession(SpawnableGroupPackage.Compile(graph), library);
            for (var step = 0; step < Longest && session.RootVisible; ++step)
            {
                session.Advance(step / 60.0, step == 0 ? 0 : 1 / 60.0);
                if (session.RootVisible && session.ReadStatistics().CpuParticles > 0) return step;
            }
            return -1;
        }
    }

    // The hints of an open graph never throw, and an edit elsewhere works out no GPU program again.
    private static void Unfinished(List<string> wrong)
    {
        var graph = Fed(true, (start, system) => Through(start, system, Delay(0.2)));
        if (IdleEndHints.GoesOn(graph).Count != 0) wrong.Add("a finished GPU program: the editor says that it goes on");
        var before = GpuRootLifetime.WorkedOut;
        for (var index = 0; index < 10; index++)
        {
            var edited = graph with { Nodes = [.. graph.Nodes, Delay(index)] };
            _ = (IdleEndHints.GoesOn(edited), IdleEndHints.Of(edited).ToArray());
        }
        if (GpuRootLifetime.WorkedOut != before) wrong.Add($"ten edits beside a GPU program worked it out {GpuRootLifetime.WorkedOut - before} times");

        // A wire that ends nowhere, as it is while the graph is edited: the strict form refuses it.
        var broken = graph with
        {
            Nodes = [.. graph.Nodes.Select(node =>
            {
                if (!GpuParticleEditorService.IsGpu(node.Kind)) return node;
                var state = GpuParticleEditorService.ReadState(node);
                return GpuParticleEditorService.WithState(node, state with
                {
                    Program = state.Program with { Kernels = [.. state.Program.Kernels.Select(kernel => kernel with
                        { Nodes = [.. kernel.Nodes.Select(item => item with { Inputs = [.. item.Inputs.Select(_ => "nowhere")] })] })] }
                });
            })]
        };
        var refused = false;
        try { GpuRootLifetime.Of(broken); } catch (Exception) { refused = true; }
        if (!refused) wrong.Add("the unfinished GPU program of this test can be lowered");
        try
        {
            if (IdleEndHints.GoesOn(broken) is not [{ Cause: IdleEndHints.Cause.Gpu }] || IdleEndHints.Of(broken).Any())
                wrong.Add("an unfinished GPU program has no known lifetime, and the Problems list says nothing about the end");
        }
        catch (Exception error) { wrong.Add($"the hints throw for an unfinished GPU program: {error.Message}"); }
    }

    private static GraphSnapshot Fed(bool gpu, Func<GraphNodeSnapshot, GraphNodeSnapshot, GraphSnapshot> build)
    {
        var system = gpu ? FinishFixtures.Gpu(GpuLife, rate: 0) : WaitForSignalTests.System(0, true);
        if (gpu)
        {
            var stage = ParticleEmission.Stage(system.ChildGraph)!;
            system = system with { ChildGraph = system.ChildGraph! with { Nodes = [.. system.ChildGraph.Nodes.Where(node => node.Id != stage.Id), ParticleEmission.Create(system.Id, 0, 0, 3, true)] } };
        }
        return (build(FinishFixtures.Node("OnStart"), system) with { AutoDestroyWhenIdle = true }).Alike();
    }

    private static GraphSnapshot Through(GraphNodeSnapshot source, GraphNodeSnapshot system, params GraphNodeSnapshot[] delays)
    {
        var edges = new List<GraphConnectionSnapshot>();
        var from = source;
        foreach (var delay in delays) { edges.Add(new(from.Id, delay.Id, "signal", "then")); from = delay; }
        edges.Add(new(from.Id, system.Id, Port(system, "burstSignal"), "then"));
        return new([source, .. delays, system], edges);
    }

    // Emission Start -> Delay -> the burst: the wait stands in the particle itself.
    private static GraphSnapshot InEmission(GraphNodeSnapshot system, GraphNodeSnapshot delay)
    {
        var stage = ParticleEmission.Stage(system.ChildGraph)!;
        var (emission, burst) = (stage.ChildGraph!, ParticleEmission.DerivedId(system.Id, "burst"));
        var start = ParticleEmission.DerivedId(system.Id, "start");
        stage = stage with
        {
            ChildGraph = new([.. emission.Nodes.Where(node => node.Id != ParticleEmission.DerivedId(system.Id, "burstSignal")), delay],
                [.. emission.Connections.Where(edge => edge.SourceNodeId != start && (edge.TargetNodeId != burst || edge.TargetPortId != "signal")),
                 new(start, delay.Id, "signal", "then"), new(delay.Id, burst, "signal", "then")])
        };
        return new([system with { ChildGraph = system.ChildGraph! with { Nodes = [.. system.ChildGraph.Nodes.Select(node => node.Id == stage.Id ? stage : node)] } }], []);
    }

    private static string Port(GraphNodeSnapshot system, string role) => ParticleEmission.PortId(ParticleEmission.DerivedId(system.Id, role));
    private static GraphNodeSnapshot Delay(double seconds) => FinishFixtures.Node("Delay", FinishFixtures.Parameter("seconds", "float", seconds));

    // A property of the game (0 until it is set) and a constant: finite, but the converter cannot know it.
    private static GraphSnapshot Given(GraphSnapshot graph, string name, double value, Guid target, string port)
    {
        var property = FinishFixtures.Node("InputProperty", FinishFixtures.Parameter("name", "string", name));
        var (constant, sum) = (FinishFixtures.Node("Float", FinishFixtures.Parameter("value", "float", value)), FinishFixtures.Node("Add"));
        return graph with
        {
            Nodes = [.. graph.Nodes, property, constant, sum],
            Connections = [.. graph.Connections, new(property.Id, sum.Id, "a", "value"), new(constant.Id, sum.Id, "b"), new(sum.Id, target, port)]
        };
    }
}
