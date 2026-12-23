using System.Runtime.InteropServices;
using System.Text.Json;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Preview;
using LiberaFx.Services.Samples;

namespace LiberaFx.Tests;

// The Fields that an effect publishes are the effect's: the number of its Spawnable Groups changes neither their strength nor
// their time, and a tagged Point Set is found by other effects without any other link to the World Field.
internal static partial class WorldFieldTests
{
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int ActiveCount(ulong host, out ulong count);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int ScopedParticle(ulong host, byte[] container, ulong instance, byte[] id, uint index, nint output);

    /// <summary>
    /// PreviewWind's wind (+y at 3, everywhere near the origin) read at the root, and by two Spawnable Groups that start
    /// <paramref name="delay"/> seconds after the effect: through the collecting Field (Wind) and by its own name (Gust).
    /// </summary>
    private static GraphSnapshot WindyGroups(int groups, double delay, double? burst)
    {
        var graph = PreviewWind();
        var layer = GraphLayers.Find(graph, GraphLayer.Field)!;
        GraphNodeSnapshot Timed(GraphNodeSnapshot node) => node.Kind.Value != "WorldFieldPublishAttractor" ? node : node with
        {
            Parameters = [.. node.Parameters!.Where(item => item.Id != "timeShape"), Parameter("timeShape", "enum:a17e0000-82d7-4b6a-9f15-6e2d0a7b5e14", burst is null ? 0 : 1),
                Parameter("duration", "float", burst ?? 1), Parameter("physics", "bool", true)]
        };
        var start = Node("OnStart");
        var wait = Node("Delay", Parameter("seconds", "float", delay));
        var nodes = graph.Nodes.Select(node => node.Id == layer.Id ? node with { ChildGraph = layer.ChildGraph! with { Nodes = layer.ChildGraph.Nodes.Select(Timed).ToArray() } } : node).ToList();
        var edges = graph.Connections.ToList();
        var each = Node("Sequence", Parameter("outputs", "int", 2));
        nodes.AddRange([start, wait, each]);
        edges.AddRange([new(start.Id, wait.Id, "signal", "then"), new(wait.Id, each.Id, "signal", "then")]);
        for (var index = 0; index < groups; index++)
        {
            var group = Node("SpawnableGroup") with { Name = "Group" + index, ChildGraph = new GraphSnapshot([ReaderSystem("Collected", "Wind"), ReaderSystem("Own", "Gust")], []) };
            nodes.Add(group);
            edges.Add(new(each.Id, group.Id, "spawn", "then_" + index));
        }
        return graph with { Nodes = nodes, Connections = edges };
    }

    private static void GroupsPublishOnce()
    {
        var wrong = new List<string>();
        foreach (var groups in new[] { 0, 1, 2 })
        {
            var (values, forces) = Windy(groups, delay: 0, burst: null, steps: 6);
            if (values.Count != 1 + 2 * groups || !values.All(value => Near(value.Wind, 3)) || forces != 7)
                wrong.Add($"With {groups} groups the wind of 3 is {Text(values)}, and the engine's physics gets {forces} forces in 7 frames.");
        }
        // The Field's time counts from the effect's start: a group that starts later does not blow again.
        var (late, sent) = Windy(1, delay: 0.5, burst: 0.25, steps: 36);
        if (late.Count != 3 || late.Any(value => value.Wind != 0) || sent != 1)
            wrong.Add($"A burst of 0.25 s blows again when a group starts at 0.5 s: {Text(late)}, {sent} impulses.");
        // A group that ends when idle, as an Effect node does, is not kept by the effect's Field, which the root publishes.
        var graph = WindyGroups(1, delay: 0, burst: null);
        graph = graph with { Nodes = graph.Nodes.Select(node => node.Kind.Value == "SpawnableGroup" ? node with { ChildGraph = node.ChildGraph! with { EndWhenIdle = true } } : node).ToArray() };
        using (var world = new FieldWorld(RibbonTestGraphs.Direct(graph)))
        {
            world.Step(0, 0);
            Require(world.Runs(), "The group starts.");
            var step = 1;
            while (step <= 1800 && world.Runs()) world.Step(step++ / 60.0, 1 / 60.0);
            if (step > 1800) wrong.Add("A group that ends when idle still runs after 30 s, because the effect's wind blows.");
        }
        Require(wrong.Count == 0, string.Join(" ", wrong));

        static string Text(List<(string System, double Wind)> values) => string.Join(", ", values.Select(value => value.System + " " + value.Wind));
    }

    // The wind's y that the first particle of each reading system has at the end, and the physics events of all frames.
    private static (List<(string System, double Wind)> Values, uint Events) Windy(int groups, double delay, double? burst, int steps)
    {
        var graph = WindyGroups(groups, delay, burst);
        using var world = new FieldWorld(RibbonTestGraphs.Direct(graph));
        var events = 0u;
        for (var step = 0; step <= steps; step++) events += world.Step(step / 60.0, step == 0 ? 0 : 1 / 60.0);
        var values = new List<(string, double)> { ("Leaf", world.Color(0, Guid.Empty, graph.Nodes.Single(node => node.Name == "Leaf").Id)[1]) };
        foreach (var group in graph.Nodes.Where(node => node.Kind.Value == "SpawnableGroup"))
            values.AddRange(group.ChildGraph!.Nodes.Where(node => node.Kind.Value == "CpuParticle").Select(system => (group.Name + "." + system.Name, world.Color(0, group.Id, system.Id)[1])));
        return (values, events);
    }

    private static void TaggedPointSetIsFound()
    {
        var sample = LiberaFx.Tests.MeshSurfaceFixture.Create();
        var layer = sample.Nodes.Single(node => node.Kind == GraphLayers.AttributeKind);
        var tagged = layer.ChildGraph! with
        {
            Nodes = layer.ChildGraph.Nodes.Select(node => node.Kind.Value == PointSetTable.OutputKind ? node with { Parameters = GraphLayers.WithTags(node.Parameters, ["Ki"]) } : node).ToArray()
        };
        var crystal = Crystal();
        using var world = new FieldWorld(RibbonTestGraphs.Direct(crystal),
            sample with { Nodes = sample.Nodes.Select(node => node.Id == layer.Id ? node with { ChildGraph = tagged } : node).ToArray() });
        for (var step = 0; step < 3; step++) world.Step(step * .1, step == 0 ? 0 : .1);
        var seen = world.Color(0, Guid.Empty, crystal.Nodes.Single(node => node.Name == "Crystal").Id);
        Require(seen[3] > 100, $"Another effect collects the points of a tagged Point Set: {string.Join(", ", seen)}.");
    }

    /// <summary>Effects that play in one effect world.</summary>
    private sealed class FieldWorld : IDisposable
    {
        private readonly nint library = NativeLibrary.Load(PreviewNativeLibrary.ResolveLibraryPath());
        private readonly nint memory = Marshal.AllocHGlobal(CpuParticleSnapshotLayout.Size);
        private readonly EffectFrame[] frames;
        private readonly ulong world;

        public FieldWorld(params GraphSnapshot[] graphs)
        {
            frames = [.. graphs.Select(graph =>
            {
                var bytes = SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph));
                Check(Export<CreateHost>("libera_spawnable_host_create")(bytes, (ulong)bytes.Length, 32, 64 * 1024 * 1024, 4096, 10000, out var host));
                return new EffectFrame { Host = host };
            })];
            Check(Export<CreateWorld>("libera_effect_world_create")(8, 0, out world));
        }

        private T Export<T>(string name) where T : Delegate => Marshal.GetDelegateForFunctionPointer<T>(NativeLibrary.GetExport(library, name));

        /// <summary>One frame of every effect; the number of its physics events.</summary>
        public uint Step(double time, double delta)
        {
            for (var index = 0; index < frames.Length; index++) (frames[index].Time, frames[index].Delta) = (time, delta);
            Check(Export<AdvanceWorld>("libera_effect_world_advance")(world, frames, (uint)frames.Length, delta));
            foreach (var frame in frames) Check(frame.Result);
            var events = new LiberaFieldPhysicsEvent[16];
            Check(Export<PhysicsEvents>("libera_effect_world_physics_events")(world, ref UnrealBasisRef(), events, (uint)events.Length, out var sent));
            return sent;
        }

        /// <summary>Whether the first effect has a running group.</summary>
        public bool Runs()
        {
            Check(Export<ActiveCount>("libera_spawnable_host_active_count")(frames[0].Host, out var running));
            return running != 0;
        }

        /// <summary>The colour of a system's first particle, in the first instance of a group or at the root.</summary>
        public double[] Color(int effect, Guid group, Guid system)
        {
            Check(Export<ScopedParticle>("libera_spawnable_host_scoped_cpu_particle_at")(frames[effect].Host, group.ToByteArray(true), group == Guid.Empty ? 0ul : 1ul, system.ToByteArray(true), 0, memory));
            return [.. Enumerable.Range(0, 4).Select(lane => (double)CpuParticleSnapshotLayout.Lane(memory, 3 + lane))];
        }

        public void Dispose()
        {
            Check(Export<ReleaseWorld>("libera_effect_world_release")(world));
            foreach (var frame in frames) Check(Export<Release>("libera_spawnable_host_release")(frame.Host));
            Marshal.FreeHGlobal(memory);
            NativeLibrary.Free(library);
        }
    }
}
