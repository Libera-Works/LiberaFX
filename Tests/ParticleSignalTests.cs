using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;
using static LiberaFx.Tests.InnerGameIoTests;

namespace LiberaFx.Tests;

// #402 (docs/design/sound.md section 1): a Signal that a particle sends reaches the graph with the values of that particle, and
// whether the game reads the particle events does not matter.
internal static class ParticleSignalTests
{
    private const int CpuEvents = 1, CpuSignals = 2; // the drop counters of Editor/Assets/Limits/Limits.json

    public static void Run()
    {
        var failures = new List<Exception>();
        foreach (var part in new Action[] { EachHasItsOwnValues, ManyWithoutAReader, ThePinsKeepTheStepsValue, IntoTwoCards, IntoAVariable, InGroups, StartsGroups, IntoARunningGroup, TheLastStep })
            try { part(); }
            catch (Exception error) { failures.Add(error); }
        if (failures.Count != 0) throw new AggregateException(failures);
        Console.WriteLine("PASS particle Signals (own values, many of them, groups, the last step)");
    }

    // 200 particles send in one step. "interpreted": Loop Clock keeps the stage off the batch path.
    private static void EachHasItsOwnValues()
    {
        foreach (var interpreted in new[] { false, true })
        {
            var sparks = Sparks(200, interpreted: interpreted);
            using var host = new Host(Compile(sparks.Heard()));
            for (var frame = 1; frame <= 3; frame++)
            {
                host.Advance(frame);
                AreOwn(host.Events(), 200, $"interpreted {interpreted}, frame {frame}");
            }
        }
    }

    private static void ManyWithoutAReader()
    {
        // 8,000 one after another, and 5,000 in one step: more than the queue of the game holds (4,096).
        foreach (var (count, frames) in new[] { (200, 40), (5000, 3) })
        {
            using var host = new Host(Compile(Sparks(count).Heard()));
            for (var frame = 1; frame <= frames; frame++)
            {
                host.Advance(frame);
                AreOwn(host.Events(), count, $"{count} particles, frame {frame}");
            }
            Require(host.Counter(CpuEvents) == 0 && host.Counter(CpuSignals) == 0, "nothing that somebody wanted was left out");
        }
    }

    // What reads the pins without a Signal has the value of the highest ID, as before; nodes with a state too.
    private static void ThePinsKeepTheStepsValue()
    {
        var sparks = Sparks(50);
        var (newest, before, earlier) = (Node("OutputProperty", ("name", "Newest"), ("valueType", 0)), Node("PreviousValue"), Node("OutputProperty", ("name", "Earlier"), ("valueType", 0)));
        var (compare, limit, crossed) = (Node("Compare"), Node("Float", ("value", 25.0)), Node("OutputProperty", ("name", "Above"), ("valueType", 6)));
        var graph = sparks.Heard();
        graph = graph with
        {
            Nodes = [.. graph.Nodes, newest, before, earlier, compare, limit, crossed],
            Connections =
            [
                .. graph.Connections, new(sparks.System.Id, newest.Id, "value", sparks.Strength), new(sparks.System.Id, before.Id, "value", sparks.Strength),
                new(before.Id, earlier.Id, "value", "value"), new(sparks.System.Id, compare.Id, "a", sparks.Strength), new(limit.Id, compare.Id, "b"),
                new(compare.Id, crossed.Id, "value", "condition")
            ]
        };
        var package = Compile(graph);
        using var host = new Host(package);
        var properties = new Dictionary<string, List<double>>();
        for (var frame = 1; frame <= 4; frame++)
        {
            host.Advance(frame);
            var events = host.Events();
            AreOwn(events, 50, "beside other readers");
            foreach (var item in events.Where(item => !item.IsSignal))
            {
                var name = package.GameIoPorts[(int)item.Port].Name;
                if (!properties.TryGetValue(name, out var seen)) properties[name] = seen = [];
                seen.Add(item.Values[0]);
            }
        }
        foreach (var name in new[] { "Newest", "Earlier" })
            Require(properties[name].Last() == 50 && properties[name].All(value => value is 0 or 50), $"{name} stays at the highest ID: {string.Join(" ", properties[name])}");
    }

    // One Signal, through a Sequence, with its place and strength into two Output Signals.
    private static void IntoTwoCards()
    {
        var sparks = Sparks(20);
        var (graph, second, both) = (sparks.Heard(), Node("OutputSignal", ("name", "Again"), ("valueType", 1)), Node("Sequence", (SequenceSchema.OutputCountParameter, 2)));
        var first = graph.Connections.Single(edge => edge.SourcePortId == sparks.Hit);
        var package = Compile(graph with
        {
            Nodes = [.. graph.Nodes, second, both],
            Connections =
            [
                .. graph.Connections.Where(edge => edge != first), first with { TargetNodeId = both.Id }, new(both.Id, first.TargetNodeId, "signal", SequenceSchema.OutputId(0)),
                new(both.Id, second.Id, "signal", SequenceSchema.OutputId(1)), new(sparks.System.Id, second.Id, "position", sparks.Place),
                new(graph.Nodes.Single(node => node.Kind.Value == "Multiply").Id, second.Id, "value")
            ]
        });
        using var host = new Host(package);
        for (var frame = 1; frame <= 3; frame++)
        {
            host.Advance(frame);
            var ports = host.Events().GroupBy(item => item.Port).ToArray();
            Require(ports.Length == 2, "both cards send");
            foreach (var port in ports) AreOwn([.. port], 20, "into two cards");
        }
    }

    // The same in two running instances of a Spawnable Group.
    // #359: the Signal sets a variable and goes on into the card. The variable keeps the value of the last particle, for the next step.
    private static void IntoAVariable()
    {
        var sparks = Sparks(20);
        var graph = sparks.Heard();
        GraphNodeSnapshot Card(string kind) => Node(kind, ("name", "kept"));
        var (kept, set, read, shown) = (Card("Variable"), Card("SetVariable"), Card("ReadVariable"), Node("OutputProperty", ("name", "Kept"), ("valueType", 0)));
        var first = graph.Connections.Single(edge => edge.SourcePortId == sparks.Hit);
        var package = Compile(graph with
        {
            Nodes = [.. graph.Nodes, kept, set, read, shown],
            Connections =
            [
                .. graph.Connections.Where(edge => edge != first), first with { TargetNodeId = set.Id }, new(set.Id, first.TargetNodeId, "signal", "then"),
                new(graph.Nodes.Single(node => node.Kind.Value == "Multiply").Id, set.Id, "value"), new(read.Id, shown.Id, "value", "value")
            ]
        });
        using var host = new Host(package);
        var last = 0d;
        for (var frame = 1; frame <= 3; frame++)
        {
            host.Advance(frame);
            var events = host.Events();
            AreOwn(events, 20, $"behind a Set, frame {frame}");
            foreach (var item in events.Where(item => !item.IsSignal)) last = item.Values[0];
        }
        Require(last == 40, $"the variable has the last particle's value, got {last}");
    }

    private static void InGroups()
    {
        var go = Node("InputSignal", ("name", "Go"));
        var group = Node("SpawnableGroup") with { ChildGraph = Sparks(30).Heard() };
        using var host = new Host(Compile(new GraphSnapshot([go, group], [new(go.Id, group.Id, "spawn", "then")])));
        host.Fire("Go");
        host.Fire("Go");
        var heard = new List<Heard>();
        for (var frame = 1; frame <= 6; frame++)
        {
            host.Advance(frame);
            heard = [.. host.Events().Where(item => item.IsSignal)];
        }
        Require(heard.Count == 60 && heard.GroupBy(item => item.Values[0]).All(same => same.Count() == 2) && heard.All(Own), "two instances: " + Say(heard));
    }

    // A Signal that spawns: the instance starts with the values of the particle.
    private static void StartsGroups()
    {
        var sparks = Sparks(20, life: 0.01);
        var (start, power, born) = (Node("OnStart"), Node("SpawnInputFloat"), Node("OutputSignal", ("name", "Born"), ("valueType", 1)));
        var group = Node("SpawnableGroup") with { ChildGraph = new GraphSnapshot([start, power, born], [Then(start, born), new(power.Id, born.Id, "value")]) };
        using var host = new Host(Compile(new GraphSnapshot([sparks.System, group],
            [new(sparks.System.Id, group.Id, "spawn", sparks.Hit), new(sparks.System.Id, group.Id, SpawnableGroupSchema.PortId(power.Id), sparks.Strength)])));
        IsEach(Play(host, 4), 20, "spawned by particles");
    }

    // A Signal into a group that runs, with a value that the group reads live.
    private static void IntoARunningGroup()
    {
        var sparks = Sparks(20);
        var (start, hit, power, took) = (Node("OnStart"), Node("SpawnInputSignal"), Node("SpawnInputFloat", ("bindingMode", 1)), Node("OutputSignal", ("name", "Took"), ("valueType", 1)));
        var group = Node("SpawnableGroup") with { ChildGraph = new GraphSnapshot([hit, power, took], [Then(hit, took), new(power.Id, took.Id, "value")]) };
        using var host = new Host(Compile(new GraphSnapshot([start, sparks.System, group],
        [
            new(start.Id, group.Id, "spawn", "then"), new(sparks.System.Id, group.Id, SpawnableGroupSchema.PortId(hit.Id), sparks.Hit),
            new(sparks.System.Id, group.Id, SpawnableGroupSchema.PortId(power.Id), sparks.Strength)
        ])));
        _ = Play(host, 3);
        host.Advance(4);
        IsEach(host.Events(), 20, "into a running group");
    }

    // What a particle sends in its last step arrives, also when its instance or the effect has nothing else left.
    private static void TheLastStep()
    {
        foreach (var life in new[] { 0.01, 0.05, 0.1 })
        {
            var root = new[] { false, true }.Select(ends => Count(Sparks(3, life: life).Heard() with { AutoDestroyWhenIdle = ends }, ends)).ToArray();
            Require(root[0] > 0 && root[0] == root[1], $"life {life}: {root[1]} Signals from an effect that ends, {root[0]} from one that stays");
            foreach (var time in new[] { life / 2, life, 5 })
            {
                var sparks = Sparks(3, life: life).Heard();
                var start = Node("OnStart");
                var group = Node("SpawnableGroup") with { ChildGraph = sparks with { Nodes = [.. sparks.Nodes, Node("LifeTime", ("seconds", time))] } };
                // A Life Time that is over between two frames cuts the frame there: particles that still live take one more step.
                var steps = time < life && Math.Abs(time * 60 - Math.Round(time * 60)) > 1e-6 ? root[0] + 3 : root[0];
                var graph = new GraphSnapshot([start, group], [new(start.Id, group.Id, "spawn", "then")]);
                foreach (var ends in new[] { false, true })
                {
                    var count = Count(graph with { AutoDestroyWhenIdle = ends }, ends);
                    Require(count == steps, $"life {life}, an instance with a Life Time of {time}, the effect ends: {ends}: {count} Signals, expected {steps}");
                }
            }
        }
    }

    private static int Count(GraphSnapshot graph, bool ends)
    {
        using var host = new Host(Compile(graph), ends: ends);
        return host.Started.Count(item => item.IsSignal) + Play(host, 30).Count(item => item.IsSignal);
    }

    // ParticleSignals.lfxp for the engines: three particles send Hit once, with 2, 4 and 6, from 1, 2 and 3 m beside the effect.
    public static void WriteFixture(string? folder)
    {
        if (string.IsNullOrWhiteSpace(folder)) return;
        Directory.CreateDirectory(folder);
        File.WriteAllBytes(Path.Combine(folder, "ParticleSignals.lfxp"),
            SpawnableGroupPackageBinary.Serialize(Compile(Sparks(3, life: 0.001).Heard() with { AutoDestroyWhenIdle = false })));
    }

    // ---- Helpers ----

    // A CPU Particle whose particles send a Signal in every step, with their ID and a place that depends on it.
    private sealed record Emitter(GraphNodeSnapshot System, string Hit, string Place, string Strength)
    {
        // Into an Output Signal of the game, the strength through a node of the graph.
        public GraphSnapshot Heard()
        {
            var (twice, card) = (Node("Multiply", ("b", 2.0)), Node("OutputSignal", ("name", "Hit"), ("valueType", 1)));
            return new([System, twice, card],
                [new(System.Id, card.Id, "signal", Hit), new(System.Id, card.Id, "position", Place), new(System.Id, twice.Id, "a", Strength), new(twice.Id, card.Id, "value")]);
        }
    }

    private static Emitter Sparks(int count, double life = 10, bool interpreted = false)
    {
        var system = Node("CpuParticle", ("rate", 0.0), ("burst", count), ("capacity", count));
        var child = CpuParticleSchema.CreateChild(system.Kind);
        var (hit, place, strength, id, at) = (Node("CpuParticleOutputSignal"), Node("CpuParticleOutputVector3"), Node("CpuParticleOutputFloat"), Node("CpuParticleId"), Node("ComposeVector3"));
        var set = Node("CpuParticleSetLife", ("value", life));
        child = child with
        {
            Nodes = [.. child.Nodes.Select(node => CpuParticleSchema.Name(node.Kind) switch
            {
                "CpuParticleSpawn" => node with { ChildGraph = Stage(node, [set], entry => [Then(entry, set)]) },
                "CpuParticleUpdate" => node with
                {
                    ChildGraph = Stage(node, interpreted ? [hit, place, strength, id, at, Node("LoopClock")] : [hit, place, strength, id, at],
                        entry => [new(entry.Id, hit.Id, null, "then"), new(id.Id, at.Id, "x", "value"), new(at.Id, place.Id, null, "value"), new(id.Id, strength.Id, null, "value")])
                },
                "CpuParticleSpriteDraw" => node with { Parameters = [new("assetPath", "string", System.Text.Json.JsonSerializer.SerializeToElement("builtin:white"))] },
                _ => node
            })]
        };
        return new(system with { ChildGraph = child }, CpuParticleSchema.PortId(hit.Id), CpuParticleSchema.PortId(place.Id), CpuParticleSchema.PortId(strength.Id));
    }

    private static GraphSnapshot Stage(GraphNodeSnapshot stage, GraphNodeSnapshot[] nodes, Func<GraphNodeSnapshot, GraphConnectionSnapshot[]> edges)
    {
        var entry = stage.ChildGraph!.Nodes.Single(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleStageEvent");
        return new([entry, .. nodes], edges(entry));
    }

    private static List<Heard> Play(Host host, int frames)
    {
        var heard = new List<Heard>();
        for (var frame = 1; frame <= frames; frame++)
        {
            host.Advance(frame);
            heard.AddRange(host.Events());
        }
        return heard;
    }

    private static bool Own(Heard item) => item.Position.SequenceEqual([item.Values[0] / 2, 0, 0]);

    private static void AreOwn(IReadOnlyList<Heard> events, int count, string label)
    {
        Heard[] heard = [.. events.Where(item => item.IsSignal)];
        Require(heard.Length == count && heard.Select(item => item.Values[0]).Order().SequenceEqual(Enumerable.Range(1, count).Select(id => 2.0 * id)) && heard.All(Own), label + ": " + Say(heard));
    }

    private static void IsEach(IReadOnlyList<Heard> events, int count, string label)
    {
        Heard[] heard = [.. events.Where(item => item.IsSignal)];
        Require(heard.Select(item => item.Values[0]).Order().SequenceEqual(Enumerable.Range(1, count).Select(id => (double)id)), label + ": " + Say(heard));
    }

    private static string Say(IReadOnlyCollection<Heard> heard) => $"{heard.Count} Signals, the first: " +
        string.Join("; ", heard.Take(5).Select(item => $"{string.Join(' ', item.Values)} at {string.Join(' ', item.Position)}"));

    private static SpawnableGroupPackage Compile(GraphSnapshot graph)
    {
        GraphValidator.Validate(graph);
        return SpawnableGroupPackage.Compile(graph);
    }

    private static GraphConnectionSnapshot Then(GraphNodeSnapshot from, GraphNodeSnapshot to) => new(from.Id, to.Id, "signal", "then");

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException("Particle Signals: " + message);
    }
}
