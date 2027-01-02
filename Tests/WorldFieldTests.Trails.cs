using System.Runtime.InteropServices;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Preview;

namespace LiberaFx.Tests;

// #654 (docs/design/shared-trail.md): one effect that stays, the keeper, has the past points of the particles of others. Its Trail is drawn in the
// colours of those particles, and goes on until its tail is gone when the effect that it came from is gone.
internal static partial class WorldFieldTests
{
    private const double TrailSeconds = .4;

    private static void Trails()
    {
        var keeper = SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(Keeper()));
        var left = SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(Flier("Left", -3, [1, 0, 0, 1])));
        var right = SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(Flier("Right", 3, [0, 0, 1, 1])));
        var library = NativeLibrary.Load(PreviewNativeLibrary.ResolveLibraryPath());
        try
        {
            T Export<T>(string name) where T : Delegate => Marshal.GetDelegateForFunctionPointer<T>(NativeLibrary.GetExport(library, name));
            ulong Host(byte[] bytes)
            {
                Check(Export<CreateHost>("libera_spawnable_host_create")(bytes, (ulong)bytes.Length, 32, 64 * 1024 * 1024, 4096, 10000, out var made));
                return made;
            }
            var release = Export<Release>("libera_spawnable_host_release");
            var advance = Export<AdvanceWorld>("libera_effect_world_advance");
            var hosts = new List<ulong> { Host(keeper), Host(left), Host(right) };
            Check(Export<CreateWorld>("libera_effect_world_create")(8, 0, out var world));
            var render = SpawnableGroupPackageBinary.DrawBlock(SpawnableGroupPackage.Compile(Keeper()).RootRenderConfiguration);
            Check(Export<PointSetSortTests.Describe>("libera_render_describe")(render, (ulong)render.Length, 0, 0, out var description, new byte[256], 256));
            var adapter = IntPtr.Zero;
            for (var draw = 0u; draw < 16 && adapter == IntPtr.Zero; draw++)
                if (Export<PointSetSortTests.AdapterCreate>("libera_ribbon_adapter_create")(description, draw, out var found) == 0) adapter = found;
            Export<PointSetSortTests.DescriptionDestroy>("libera_render_description_destroy")(description);
            Require(adapter != IntPtr.Zero, "The keeper has a ribbon.");
            var camera = new PointSetSortTests.Camera { StructSize = (uint)Marshal.SizeOf<PointSetSortTests.Camera>(), Position = [0, 0, 20], Back = [0, 0, 1], Projection = [0, Math.PI / 2, 1, .1] };
            var frame = 0;
            // The red and the blue vertices on each side, after one more frame.
            (int Left, int Right) Step()
            {
                var entries = hosts.Select(host => new EffectFrame { Host = host, Time = frame / 60.0, Delta = frame == 0 ? 0 : 1 / 60.0 }).ToArray();
                Check(advance(world, entries, (uint)entries.Length, entries[0].Delta));
                foreach (var entry in entries) Check(entry.Result);
                Check(Export<PointSetSortTests.AdapterUpdate>("libera_ribbon_adapter_update")(adapter, hosts[0], IntPtr.Zero, frame / 60.0, ref camera));
                Check(Export<PointSetSortTests.AdapterGeometry>("libera_ribbon_adapter_geometry")(adapter, out var vertices, out _, out var counts));
                frame++;
                var (red, blue) = (0, 0);
                for (var index = 0; index < counts.Vertices; index++)
                {
                    // LiberaSpriteVertex: position (3), uv (2), colour (4).
                    float Lane(int lane) => Marshal.PtrToStructure<float>(vertices + index * 36 + lane * 4);
                    var isLeft = Lane(0) < 0;
                    Require(Lane(isLeft ? 5 : 7) > .99 && Lane(isLeft ? 7 : 5) < .01 && Lane(6) < .01,
                        $"A trail has the colour of its particle: at x {Lane(0)} it is ({Lane(5)}, {Lane(6)}, {Lane(7)}).");
                    if (isLeft) red++; else blue++;
                }
                return (red, blue);
            }
            try
            {
                var drawn = (Left: 0, Right: 0);
                for (var step = 0; step < 30; step++) drawn = Step();
                Require(drawn.Left > 8 && drawn.Right > 8, $"One ribbon draws the trails of two effects: {drawn}.");
                // The game takes the left effect away.
                Check(release(hosts[1]));
                hosts.RemoveAt(1);
                var steps = 0;
                for (drawn = Step(); drawn.Left > 0 && steps < 120; drawn = Step()) steps++;
                Require(Math.Abs(steps / 60.0 - TrailSeconds) < .1, $"The trail of an effect that is gone ends {TrailSeconds} s later, not {steps / 60.0:0.00} s.");
                Require(drawn.Right > 8, $"The other effect still has its trail: {drawn}.");
            }
            finally
            {
                Export<PointSetSortTests.AdapterDestroy>("libera_ribbon_adapter_destroy")(adapter);
                Check(Export<ReleaseWorld>("libera_effect_world_release")(world));
                foreach (var host in hosts) Check(release(host));
            }
        }
        finally { NativeLibrary.Free(library); }
    }

    // One particle that rises for 3 seconds, `x` beside the middle, and that other effects may find.
    private static GraphSnapshot Flier(string name, double x, double[] color)
    {
        var root = new GraphBuilder();
        var (system, _) = root.System(true, 1, 0, 3, color, name: name, spread: 0, rise: 6);
        root.SetParameter(system, WorldFieldTable.WriteParameter, "bool", true);
        root.Replace(system, root.Node(system) with { Parameters = GraphLayers.WithTags(root.Node(system).Parameters, ["Test.Flier"]) });
        return Placed(root.Graph, name, x);
    }

    /// <summary>The effect that stays: a Field that remembers the fliers, a Trail through them, and a ribbon that draws it.</summary>
    internal static GraphSnapshot Keeper()
    {
        var root = new GraphBuilder();
        root.System(false, 0, 0, 1, [1, 1, 1, 1], name: "Nothing"); // Fields run with the CPU particles
        root.DirectRibbon("Trails", (TopologyLayer.DrawParameter, "string", "Trails"), ("width", "float", .1d));
        var graph = GraphLayers.Ensure(root.Graph with { AutoDestroyWhenIdle = false }, GraphLayer.Field, out var fieldLayer);
        var fields = new GraphBuilder();
        fields.Add("WorldFieldCollectParticles", "Fliers", ("fieldName", "string", "Fliers"), ("radius", "float", 1000d), ("memory", "bool", true), ("forget", "float", 0d), ("maxSources", "int", 64));
        var fieldGraph = fields.Graph;
        fieldGraph = fieldGraph with { Nodes = fieldGraph.Nodes.Select(node => node with { Parameters = GraphLayers.WithTags(node.Parameters, ["Test.Flier"]) }).ToArray() };
        graph = graph with { Nodes = graph.Nodes.Select(node => node.Id == fieldLayer.Id ? node with { ChildGraph = fieldGraph } : node).ToArray() };
        var topology = new GraphBuilder();
        var source = topology.Add("TopologySource", "Fliers", (TopologyLayer.SourceParameter, "string", "Fliers"));
        var rule = topology.Add("TopologyTrail", "Trail", ("points", "int", 32), ("maxAge", "float", TrailSeconds), ("tailAlpha", "float", 1d));
        var output = topology.Add("TopologyOutput", "Trails", (TopologyLayer.OutputParameter, "string", "Trails"));
        topology.Wire(source, rule, TopologyLayer.DrawPort);
        topology.Wire(rule, output, TopologyLayer.DrawPort);
        graph = GraphLayers.Ensure(graph, GraphLayer.Topology, out var layer);
        return graph with { Nodes = graph.Nodes.Select(node => node.Id == layer.Id ? node with { ChildGraph = topology.Graph } : node).ToArray() };
    }
}
