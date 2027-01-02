using System.Runtime.InteropServices;
using System.Text.Json;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Preview;

namespace LiberaFx.Tests;

/// <summary>
/// #346: Delay, Interval and Repeats of a Burst and the Duration of an Emitter Rate. The births and their times are the same with every length
/// of step, over a pause and with fixed steps; the effect ends after the last one; and cards without these numbers give the program of before.
/// </summary>
internal static class EmissionTimingTests
{
    private const double End = 3, Count = 5;

    public static void Run()
    {
        LifeWordTests.Passes();
        LifeWordTests.ProjectPasses();
        LifeWordTests.Births();
        LifeWordTests.ProjectBirths();
        var library = NativeLibrary.Load(PreviewNativeLibrary.ResolveLibraryPath());
        try
        {
            VerifyBursts(library);
            VerifyDuration(library);
            VerifyEnd(library);
        }
        finally { NativeLibrary.Free(library); }
        VerifyProgram();
        Console.WriteLine("Times of an Emission: bursts and rates with long, short and fixed steps and a pause, in a group, their end, wrong numbers, and plain cards as before passed.");
    }

    /// <summary>A particle with its Emission: the numbers of its Burst and of its Emitter Rate.</summary>
    private static GraphNodeSnapshot Particle((string Id, double Value)[] burst, (string Id, double Value)[] rate)
    {
        var system = ParticleGoalTests.Edit(ParticleGoalTests.Container()).Nodes.Single();
        system = system with
        {
            Parameters = [.. system.Parameters!.Where(item => item.Id != "capacity"), new("capacity", "int", JsonSerializer.SerializeToElement(20000))]
        };
        return Timed(system, burst.Any(item => item.Id == "value") ? burst : [("value", Count), .. burst], rate);
    }

    /// <summary>The particle with the default Emission, and these numbers on its two cards.</summary>
    internal static GraphNodeSnapshot Timed(GraphNodeSnapshot system, (string Id, double Value)[] burst, (string Id, double Value)[] rate)
    {
        var stage = ParticleEmission.Create(system.Id, 0, 0);
        NodeParameterSnapshot[] With(IReadOnlyList<NodeParameterSnapshot>? own, (string Id, double Value)[] numbers) =>
            [.. (own ?? []).Where(item => numbers.All(number => number.Id != item.Id)), .. numbers.Select(number => new NodeParameterSnapshot(number.Id, "float", JsonSerializer.SerializeToElement(number.Value)))];
        stage = stage with { ChildGraph = stage.ChildGraph! with { Nodes = [.. stage.ChildGraph.Nodes.Select(node => node.Kind.Value switch
        {
            "EmissionBurst" => node with { Parameters = With(node.Parameters, burst) },
            "EmitterRate" => node with { Parameters = With(node.Parameters, rate) },
            _ => node
        })] } };
        return system with
        {
            ChildGraph = system.ChildGraph! with { Nodes = [.. system.ChildGraph.Nodes.Where(node => node.Kind.Value != "ParticleEmission"), stage] }
        };
    }

    private static readonly (string Name, double[] Steps)[] Ways =
    [
        ("60 steps a second", [.. Enumerable.Repeat(1 / 60d, 180)]), ("10 steps a second", [.. Enumerable.Repeat(.1, 30)]), ("7 steps a second", [.. Enumerable.Repeat(1 / 7d, 21)]),
        ("one step", [End]), ("a pause", [.. Enumerable.Repeat(.25, 2), .1, 0, 0, 0, .15, .. Enumerable.Repeat(.25, 9)]), ("uneven steps", [.01, .333, .001, .9, .05, 1.2, .006, .5])
    ];

    private static void VerifyBursts(nint library)
    {
        foreach (var (delay, interval, repeats) in new[] { (0d, 0d, 1), (.25, 0, 1), (0, .1, 2), (.25, .1, 7), (.5, .05, 32), (0, .001, 1000), (.1, 1 / 30d, 45), (.2, 0, 3) })
        {
            var system = Particle([(BurstTiming.Delay, delay), (BurstTiming.Interval, interval), (BurstTiming.Repeats, repeats)], [("rate", 0)]);
            var wanted = Enumerable.Range(0, repeats).SelectMany(index => Enumerable.Repeat(delay + index * interval, (int)Count)).ToArray();
            foreach (var grouped in new[] { false, true })
                foreach (var rate in new[] { 0, 60 })
                    foreach (var (name, steps) in Ways)
                    {
                        if (rate > 0 && steps.Max() > FixedStepSettings.MaxMaxSteps / (double)rate) continue; // such a frame is cut short
                        var label = $"Burst {delay} s, {repeats} times each {interval} s, {name}{(grouped ? ", in a group" : "")}{(rate > 0 ? ", fixed steps" : "")}";
                        var born = Births(library, system, steps, grouped, rate);
                        Require(born.Length == wanted.Length, $"{label}: {born.Length} births, not {wanted.Length}.");
                        // A burst belongs to one moment, as a Delay before a Burst always did: the next one that the effect calculates, which is the
                        // end of the step or the time of the next burst.
                        var ends = Ends(rate > 0 ? [.. Enumerable.Repeat(1d / rate, (int)(End * rate))] : steps);
                        for (var index = 0; index < born.Length; index++)
                        {
                            var moment = ends.Concat(wanted.Where(time => time > wanted[index] + 1e-6)).Order().First(end => end > wanted[index] - 1e-6);
                            Require(Math.Abs(born[index] - moment) < 2e-5 || rate > 0 && Math.Abs(born[index] - moment - 1d / rate) < 2e-5,
                                $"{label}: birth {index} at {born[index]}, not {moment} ({wanted[index]}).");
                        }
                    }
        }
    }

    private static double[] Ends(double[] steps)
    {
        var time = 0d;
        return [0, .. steps.Select(step => time += step)];
    }

    private static void VerifyDuration(nint library)
    {
        foreach (var (rate, duration) in new[] { (30d, 1d), (30, 2), (100, .33), (7, 1.5), (1000, .1), (600, 1 / 3d) })
            foreach (var wired in new[] { false, true })
            {
                var system = Particle([("value", 0)], [("rate", rate), (BurstTiming.Duration, duration)]);
                if (wired) system = Wired(system, rate);
                var wanted = (int)Math.Floor(rate * duration + 1e-3);
                foreach (var grouped in new[] { false, true })
                    foreach (var (name, steps) in Ways)
                    {
                        var label = $"{rate} births a second for {duration} s, {name}{(grouped ? ", in a group" : "")}{(wired ? ", the rate by a wire" : "")}";
                        var born = Births(library, system, steps, grouped, 0);
                        Require(born.Length == wanted, $"{label}: {born.Length} births, not {wanted}.");
                        Require(born.All(time => time <= duration + 1e-5), $"{label}: a birth at {born.Max()}.");
                    }
            }
    }

    // An effect that ends by itself waits for the births of a slow rate, and for a late burst.
    private static void VerifyEnd(nint library)
    {
        foreach (var steps in new double[][] { [.. Enumerable.Repeat(1 / 60d, 180)], [End] })
        {
            Require(Births(library, Particle([("value", 0)], [("rate", 1), (BurstTiming.Duration, 2.5)]), steps, false, 0, ends: true).Length == 2, "The effect waits until the Duration is over.");
            Require(Births(library, Particle([(BurstTiming.Delay, 1.5), (BurstTiming.Repeats, 2), (BurstTiming.Interval, 1)], [("rate", 0)]), steps, false, 0, ends: true).Length == 2 * (int)Count, "The effect waits for the last burst.");
        }
    }

    private static GraphNodeSnapshot Wired(GraphNodeSnapshot system, double rate) => system with { ChildGraph = system.ChildGraph! with { Nodes = [.. system.ChildGraph.Nodes.Select(stage =>
    {
        if (stage.Kind.Value != "ParticleEmission") return stage;
        var number = ParticleEmission.Node("Float", Guid.NewGuid(), 0, 0, ("value", rate));
        var card = stage.ChildGraph!.Nodes.Single(node => node.Kind.Value == "EmitterRate");
        return stage with { ChildGraph = new([.. stage.ChildGraph.Nodes.Select(node => node != card ? node : card with { Parameters = [.. card.Parameters!.Where(item => item.Id != "rate")] }), number],
            [.. stage.ChildGraph.Connections, new(number.Id, card.Id, "rate")]) };
    })] } };

    private static void VerifyProgram()
    {
        // A card with the numbers that change nothing gives the same program as one without them.
        static string Bytes(params (string, double)[] burst)
        {
            var system = Particle(burst, [("rate", 30)]) with { Id = Guid.Parse("a17e0000-82d7-4b6a-9f15-6e2d0a7b5cb1") };
            return ParticleEmission.TryStaticDefaults(system.ChildGraph, out var rate, out var count) ? $"{rate} {count}" : "not static";
        }
        Require(Bytes() == "30 5" && Bytes((BurstTiming.Repeats, 1), (BurstTiming.Interval, 3)) == "30 5" && Bytes((BurstTiming.Repeats, 2)) == "not static" && Bytes((BurstTiming.Delay, 1)) == "not static",
            "Only a delay or a second burst changes an Emission.");
        foreach (var (burst, rate, said) in new (string, double, string)[] { (BurstTiming.Repeats, 1001, "1000"), (BurstTiming.Repeats, 0, "1000"), (BurstTiming.Repeats, 1.5, "1000"), (BurstTiming.Delay, -1, "Delay"), (BurstTiming.Interval, -.1, "Interval") })
            Refused(Particle([(burst, rate)], [("rate", 0)]), said);
        Refused(Particle([], [("rate", 30), (BurstTiming.Duration, -1)]), "Duration");

        static void Refused(GraphNodeSnapshot system, string said)
        {
            try { _ = SpawnableGroupPackage.Compile(new([system], [])); }
            catch (InvalidDataException error) { Require(error.Message.Contains(said, StringComparison.Ordinal), error.Message); return; }
            throw new InvalidOperationException($"A wrong number is accepted ({said}).");
        }

        // An emission with an end lets the effect end.
        Require(EmissionEnds.Of(new([Particle([(BurstTiming.Repeats, 9)], [("rate", 30), (BurstTiming.Duration, 1)])], [])).Count == 0, "A rate with a Duration is over by itself.");
        Require(EmissionEnds.Of(new([Particle([(BurstTiming.Repeats, 9)], [("rate", 30)])], [])).Count == 1, "A rate without one goes on.");
        // 1000 bursts are a few Delays.
        var lowered = EmissionTimingLowering.Lower(ParticleEmission.Stage(Particle([(BurstTiming.Repeats, 1000)], [("rate", 0)]).ChildGraph)!.ChildGraph!);
        Require(lowered.Nodes.Count(node => node.Kind.Value == "Delay") is > 9 and <= 18, $"{lowered.Nodes.Count(node => node.Kind.Value == "Delay")} Delays.");
    }

    /// <summary>When the particles that live after the steps were born, in order.</summary>
    private static double[] Births(nint library, GraphNodeSnapshot system, double[] steps, bool grouped, int fixedRate, bool ends = false)
    {
        T Export<T>(string name) where T : Delegate => Marshal.GetDelegateForFunctionPointer<T>(NativeLibrary.GetExport(library, name));
        var group = ValueLogicTests.Node("SpawnableGroup") with { ChildGraph = new([system], []) };
        var start = ValueLogicTests.Node("OnStart");
        var graph = (grouped ? new GraphSnapshot([start, group], [new(start.Id, group.Id, "spawn", "then")]) : new GraphSnapshot([system], [])) with { AutoDestroyWhenIdle = ends, FixedStepRate = fixedRate, FixedStepMaxSteps = FixedStepSettings.MaxMaxSteps };
        var package = SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph));
        Check(Export<CreateHost>("libera_spawnable_host_create")(package, (ulong)package.Length, 32, 64 << 20, 4096, 10000, out var host), "load");
        try
        {
            var advance = Export<Advance>("libera_spawnable_host_advance");
            Check(advance(host, 0, 0), "start");
            var time = 0d;
            foreach (var step in steps) Check(advance(host, time += step, step), $"step to {time}");
            byte[] container = grouped ? group.Id.ToByteArray(true) : new byte[16], id = system.Id.ToByteArray(true);
            var instance = grouped ? 1ul : 0;
            Check(Export<ParticleCount>("libera_spawnable_host_scoped_cpu_particle_count")(host, container, instance, id, out var count), "count");
            var timing = Export<Timing>("libera_spawnable_host_scoped_cpu_particle_timing");
            var born = new double[count];
            for (var index = 0u; index < count; index++)
            {
                Check(timing(host, container, instance, id, index, out var age, out _), "age");
                born[index] = time - age;
            }
            return [.. born.Order()];
        }
        finally { Check(Export<Release>("libera_spawnable_host_release")(host), "release"); }
    }

    private static void Require(bool valid, string message) { if (!valid) throw new InvalidOperationException(message); }
    private static void Check(int result, string what) => Require(result == 0, $"Native operation failed ({what}): {result}");

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int CreateHost(byte[] data, ulong bytes, uint active, ulong budget, uint events, uint instructions, out ulong host);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Advance(ulong host, double time, double delta);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Release(ulong host);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int ParticleCount(ulong host, byte[] container, ulong instance, byte[] system, out uint count);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Timing(ulong host, byte[] container, ulong instance, byte[] system, uint index, out double age, out double life);
}
