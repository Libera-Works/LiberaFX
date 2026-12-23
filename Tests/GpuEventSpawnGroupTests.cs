using System.Runtime.InteropServices;
using System.Text.Json;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Preview;
using LiberaFx.Services.Samples;

namespace LiberaFx.Tests;

// The event spawn of GpuEventSpawnTests inside a Spawnable Group, for each kind of GPU Event Points. The Attribute Graph stays
// with the effect; the systems that make and count the events are in the group. The engines run the same graph (gpu-fireworks-group.lfxp).
internal static class GpuEventSpawnGroupTests
{
    private const string Rockets = ParticleSamples.GpuFireworksRockets, Sparks = ParticleSamples.GpuFireworksSparks;

    public static void Run()
    {
        var root = ParticleSamples.GpuEventRockets();
        Runs("deaths", InGroup(root));
        // A hit of Collide Shape reaches the Event Points through Emit Event.
        var drops = ParticleSamples.Create("GpuCollideSplash").Nodes.Single(node => node.Name == "Drops");
        Runs("a hit (Emit Event)", InGroup(From(root, drops, "emitted")));
        Runs("deaths and Emit Event", InGroup(From(root, drops, "all")));
        // Two groups with systems of the same names: each spawns from its own.
        var (first, second) = (InGroup(root), InGroup(ParticleSamples.GpuEventRockets()));
        var (start, added) = (first.Nodes.Single(node => node.Kind.Value == "OnStart"), second.Nodes.Single(node => node.Kind == GraphNodeKind.SpawnableGroup));
        var (both, group) = (Node("Sequence", "Both"), first.Nodes.Single(node => node.Kind == GraphNodeKind.SpawnableGroup));
        Runs("two groups", first with { Nodes = [.. first.Nodes, both, added with { Name = "Burst 2" }], Connections = [.. first.Connections.Where(edge => edge.SourceNodeId != start.Id),
            new(start.Id, both.Id, "signal", "then"), new(both.Id, group.Id, "spawn", "then_0"), new(both.Id, added.Id, "spawn", "then_1")] }, spawns: 2);

        // The events of another scope never arrive there: the message says where both belong.
        Expect(InGroup(root, node => node.Name == Sparks), "'Sparks' counts the events of 'Rocket deaths'", "'Rockets'", "same Spawnable Group");
        Expect(InGroup(root, node => node.Name == Rockets), "'Sparks' counts the events of 'Rocket deaths'", "'Rockets'", "same Spawnable Group");

        // Broken links and spray are made by the effect itself only.
        var pairs = ParticleSamples.GpuEventPointSources().Nodes.Single(node => node.Name == ParticleSamples.GpuEventPairs);
        SpawnableGroupPackage.Compile(From(root, pairs, "broken"));
        Expect(InGroup(From(root, pairs, "broken")), "'Rocket deaths'", "'Pairs'", "inside the Spawnable Group 'Burst'", "Move");
        var spray = ParticleSamples.FluidSpray();
        Expect(InGroup(spray), "'Spray'", "'Water'", "inside the Spawnable Group 'Burst'", "Move");
        Expect(InGroup(spray, node => node.Name == ParticleSamples.FluidSprayDrops), "'Drops' counts the events of 'Spray'", "'Water'", "put both outside of the groups");
        // A group next to the water has nothing to do with its spray.
        SpawnableGroupPackage.Compile(spray with { Nodes = [.. spray.Nodes, .. InGroup(new([root.Nodes.Single(node => node.Name == Rockets)], [])).Nodes] });
        Console.WriteLine("GPU event spawn in Spawnable Groups: deaths, hits, both, two groups, and the refused scopes passed.");
    }

    public static void WriteFixture(string directory) => File.WriteAllBytes(Path.Combine(directory, "gpu-fireworks-group.lfxp"),
        SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(InGroup(ParticleSamples.GpuEventRockets()))));

    // The nodes of `inside` (default: all but the layers) in a group "Burst" that starts once with the effect.
    private static GraphSnapshot InGroup(GraphSnapshot graph, Func<GraphNodeSnapshot, bool>? inside = null)
    {
        var moved = graph.Nodes.Where(node => !IsEffectLayer(node) && (inside is null || inside(node))).ToArray();
        var ids = moved.Select(node => node.Id).ToHashSet();
        var start = Node("OnStart", "Start once");
        var group = Node("SpawnableGroup", "Burst") with { ChildGraph = new(moved, graph.Connections.Where(edge => ids.Contains(edge.SourceNodeId)).ToArray()) };
        return graph with
        {
            Nodes = [.. graph.Nodes.Where(node => !ids.Contains(node.Id)), start, group],
            Connections = [.. graph.Connections.Where(edge => !ids.Contains(edge.SourceNodeId)), new(start.Id, group.Id, "spawn", "then")],
            AutoDestroyWhenIdle = false
        };
    }

    // A Local Field belongs to its scope and moves with it; the other layers are the effect's.
    private static bool IsEffectLayer(GraphNodeSnapshot node) => GraphLayers.IsLayer(node.Kind) && node.Kind != GraphLayers.LocalFieldKind;

    // The sparks count the events of `source` instead of the rockets' deaths.
    private static GraphSnapshot From(GraphSnapshot graph, GraphNodeSnapshot source, string events) => graph with
    {
        Nodes = graph.Nodes.Select(node => node.Name == Rockets ? source : node.Kind.Value != GraphLayers.AttributeLayerKind ? node : node with
        {
            ChildGraph = node.ChildGraph! with
            {
                Nodes = node.ChildGraph.Nodes.Select(card => card.Kind.Value != PointSetTable.EventsKind ? card : card with
                {
                    Parameters = [.. card.Parameters!.Where(item => item.Id is not ("system" or "events")),
                        new("system", "string", JsonSerializer.SerializeToElement(source.Name)), new("events", "string", JsonSerializer.SerializeToElement(events))]
                }).ToArray()
            }
        }).ToArray()
    };

    private static GraphNodeSnapshot Node(string kind, string name)
    {
        var definition = GraphNodeDefinition.Find(new GraphNodeKind(kind))!;
        return new(Guid.NewGuid(), definition.Kind, name, 0, 0, definition.PortType, definition.PortCategory);
    }

    // Compiles, and Core (which wants a publisher of the events in the same scope) loads it.
    private static void Runs(string what, GraphSnapshot graph, int spawns = 1)
    {
        SpawnableGroupPackage package;
        try { package = SpawnableGroupPackage.Compile(graph); }
        catch (InvalidDataException error) { throw new InvalidOperationException($"{what} in a group: {error.Message}"); }
        var bytes = SpawnableGroupPackageBinary.Serialize(package);
        var library = NativeLibrary.Load(PreviewNativeLibrary.ResolveLibraryPath());
        T Export<T>(string name) where T : Delegate => Marshal.GetDelegateForFunctionPointer<T>(NativeLibrary.GetExport(library, name));
        var result = Export<Create>("libera_spawnable_host_create")(bytes, (ulong)bytes.Length, 32, 64 * 1024 * 1024, 4096, 10000, out var host);
        if (result != 0) throw new InvalidOperationException($"{what} in a group: Core does not load it ({result}).");
        Export<Release>("libera_spawnable_host_release")(host);
        var found = package.Templates.Count(template => System.Text.Encoding.UTF8.GetString(template.GpuPrograms).Contains("\"eventSpawn\":{", StringComparison.Ordinal));
        if (found != spawns) throw new InvalidOperationException($"{what} in a group: {found} templates have an event spawn, not {spawns}.");
    }

    private static void Expect(GraphSnapshot graph, params string[] parts)
    {
        try { SpawnableGroupPackage.Compile(graph); }
        catch (InvalidDataException error)
        {
            if (parts.All(part => error.Message.Contains(part, StringComparison.Ordinal))) return;
            throw new InvalidOperationException($"The message must contain {string.Join(" + ", parts)}: {error.Message}");
        }
        throw new InvalidOperationException("Expected a compile error containing: " + string.Join(" + ", parts));
    }

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Create(byte[] data, ulong bytes, uint active, ulong budget, uint events, uint instructions, out ulong host);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Release(ulong host);
}
