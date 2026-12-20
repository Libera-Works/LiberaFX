using System.Runtime.InteropServices;
using System.Text.Json;
using Avalonia.Controls;
using Avalonia.Threading;
using Avalonia.VisualTree;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Converter.Cpu;
using LiberaFx.Services.Mcp;
using LiberaFx.Services.Preview;
using LiberaFx.Services.Samples;
using LiberaFx.ViewModels.Graph;
using LiberaFx.Views.Graph;

namespace LiberaFx.Tests;

// #202 (docs/design/local-topology.md): Local Topology per scope, Local Collect of the effect's own tagged Point Sets, the
// Local Field → Local Topology → Topology Points route, and the five root cards (RootFlow).
internal static class LocalTopologyTests
{
    public static void Run()
    {
        VerifyPlaces();
        VerifyHoisting();
        VerifyScopeRule();
        VerifyWorkspace();
        VerifyNative();
        VerifyRootFlow();
        VerifyScreen();
        Console.WriteLine("Local Topology: places, hoisting, the scope rule, enter/undo/MCP, Local Collect and Local Field → Topology Points (native) and the root cards pass.");
    }

    private static void VerifyPlaces()
    {
        var root = new GraphSnapshot([], []);
        var scoped = GraphLayers.EnsureLocalTopology(root, out var container);
        Require(GraphLayers.IsHidden(container.Kind) && GraphLayers.IsScopeContainer(container.Kind) &&
                GraphLayers.IsLocalTopologyPath(scoped, [container.Id]) && GraphLayers.LayerOf(scoped, [container.Id]) == GraphLayer.Topology,
            "The Local Topology container is hidden, belongs to its scope and opens as a topology graph.");
        Require(NodeAvailability.ChildPlace(GraphLayers.LocalTopologyKind, NodePlace.Effect) == NodePlace.Topology, "Inside it, topology cards are usable.");
        Require(GraphLayers.EnsureLocalTopology(scoped, out var again) == scoped && again.Id == container.Id, "Ensure keeps the one container.");
    }

    // The CpuPointSetTopology sample with its World Topology moved into the root's Local Topology compiles to the same package.
    private static void VerifyHoisting()
    {
        var world = ParticleSamples.Create("CpuPointSetTopology");
        var local = ToLocal(world);
        Require(GraphLayers.Find(local, GraphLayer.Topology) is null && TopologyLayer.HasLocalTopology(local), "The topology now lives in Local Topology.");
        Require(TopologyLayer.Names(local).Contains(ParticleSamples.PointSetTopologyName), "Its ◆ name is offered.");
        var table = PointSetTable.Extract(TopologyLayer.HoistLocalTopologies(local));
        Require(table.Sets.Count == 2 && table.Sets[1].TopologyRoute is { Rule: "spatial", PointSet: 0 },
            "Topology Points resolve a root Local Topology sourced from a Point Set.");
        var a = SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(world));
        var b = SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(local));
        Require(a.Length == b.Length, $"A root Local Topology compiles like World Topology ({a.Length} / {b.Length} bytes).");
        // The rings without particles, which the docs describe for both.
        var rings = ParticleSamples.Create("DirectPointSetRings");
        var worldRings = SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(rings));
        var localRings = SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(ToLocal(rings)));
        Require(worldRings.Length == localRings.Length, $"Direct Ribbons on a Point Set compile alike from Local and World Topology ({worldRings.Length} / {localRings.Length} bytes).");
        var unused = new GraphSnapshot([], []);
        Require(ReferenceEquals(TopologyLayer.HoistLocalTopologies(unused), unused), "An effect with no Local Topology is left as it is.");
    }

    // A scope reads its own and its ancestors' Local Topologies; a sibling, a parent reading a child, and Topology Points
    // reading a group's topology are errors that say what to do.
    private static void VerifyScopeRule()
    {
        var sample = ParticleSamples.Create("CpuPointSetTopology");
        var topology = GraphLayers.Find(sample, GraphLayer.Topology)!.ChildGraph!;
        // The Direct Draw card that holds the sample's Ribbon renderer (drawing ◆ Web).
        var ribbon = sample.Nodes.Single(node => node.ChildGraph?.Nodes.Any(item => RibbonRendererSchema.Is(item.Kind)) == true);
        GraphSnapshot Group(string name, params GraphNodeSnapshot[] nodes) => new([.. nodes], []);
        GraphNodeSnapshot Spawnable(string name, GraphSnapshot child)
        {
            var definition = GraphNodeDefinition.Find(GraphNodeKind.SpawnableGroup)!;
            return new(Guid.NewGuid(), definition.Kind, name, 0, 0, definition.PortType, definition.PortCategory, ChildGraph: child, Parameters: []);
        }
        GraphNodeSnapshot Container(GraphSnapshot graph)
        {
            GraphLayers.EnsureLocalTopology(new GraphSnapshot([], []), out var made);
            return made with { ChildGraph = graph };
        }
        var plain = new GraphSnapshot([], []);
        var ownGroup = Spawnable("A", Group("A", Container(topology), ribbon with { Id = Guid.NewGuid() }));
        var own = plain with { Nodes = [.. plain.Nodes, ownGroup] };
        TopologyLayer.ValidateLocalReads(own);
        var sibling = plain with { Nodes = [.. plain.Nodes, Spawnable("A", Group("A", Container(topology))), Spawnable("B", Group("B", ribbon with { Id = Guid.NewGuid() }))] };
        Reject(() => TopologyLayer.ValidateLocalReads(sibling), "reads Local Topology 'Web'");
        var parent = plain with { Nodes = [.. plain.Nodes, ribbon with { Id = Guid.NewGuid() }, Spawnable("A", Group("A", Container(topology)))] };
        Reject(() => TopologyLayer.ValidateLocalReads(parent), "move the topology up to a scope both share");
        var child = plain with { Nodes = [.. plain.Nodes, Container(topology), Spawnable("A", Group("A", ribbon with { Id = Guid.NewGuid() }))] };
        TopologyLayer.ValidateLocalReads(child);
        Require(LocalFieldScopes.Build(child, "Root").Children.Single() is var scope &&
                TopologyLayer.VisibleNames(child, scope).Contains(ParticleSamples.PointSetTopologyName),
            "A Spawnable Group sees the root's Local Topology.");
        var pointsFromGroup = ToLocal(sample) is var rooted ? rooted with
        {
            Nodes = rooted.Nodes.Where(node => node.Kind != GraphLayers.LocalTopologyKind)
                .Append(Spawnable("A", Group("A", Container(topology)))).ToArray()
        } : sample;
        Reject(() => TopologyLayer.ValidateLocalReads(pointsFromGroup), "reads Local Topology 'Web'");
    }

    private static void VerifyWorkspace()
    {
        var history = new UndoRedoManager();
        var workspace = new GraphWorkspaceViewModel(history);
        workspace.InitializeFromSnapshot(ParticleSamples.Create("CpuPointSetTopology"));
        var before = workspace.CreateSnapshot();
        Require(workspace.EnterLocalTopologyGraph([]) && workspace.IsLocalTopologyGraph && workspace.CurrentPlace == NodePlace.Topology,
            "Enter adds the root's Local Topology graph and opens it as a topology graph.");
        var source = workspace.CreateNode(TopologyLayer.SourceKind, 100, 100);
        Require(workspace.CurrentLocalTopologyScope is { Depth: 0 } && source is not null, "Cards are added inside the root's Local Topology.");
        var saved = workspace.CreateSnapshot();
        Require(GraphLayers.LocalTopology(saved)?.ChildGraph?.Nodes.Any(node => node.Id == source!.Id) == true, "The card is saved in the container.");
        var reloaded = new GraphWorkspaceViewModel(new UndoRedoManager());
        reloaded.InitializeFromSnapshot(saved);
        Require(GraphSnapshot.ContentEquals(reloaded.CreateSnapshot(), saved), "Save and load keep the Local Topology graph.");
        history.Undo();
        history.Undo();
        Require(GraphSnapshot.ContentEquals(workspace.CreateSnapshot(), before), "Undo removes the card and then the container.");

        var mcp = new GraphWorkspaceViewModel(new UndoRedoManager());
        mcp.InitializeFromSnapshot(ParticleSamples.Create("CpuPointSetTopology"));
        var task = LiberaFxMcpTools.EnterGraph(new ActiveGraphProvider(mcp), "localTopology");
        // The tool runs on the UI thread: pump it until the call finishes.
        for (var waited = 0; !task.IsCompleted && waited < 2000; waited++)
        {
            Dispatcher.UIThread.RunJobs();
            Thread.Sleep(5);
        }
        Require(task.IsCompleted, "MCP libera_graph_enter \"localTopology\" finishes.");
        var text = task.GetAwaiter().GetResult();
        Require(mcp.IsLocalTopologyGraph, "MCP libera_graph_enter \"localTopology\" opens the scope's Local Topology graph: " + text);
    }

    private static void VerifyNative()
    {
        var library = NativeLibrary.Load(PreviewNativeLibrary.ResolveLibraryPath());
        try
        {
            T Export<T>(string name) where T : Delegate => Marshal.GetDelegateForFunctionPointer<T>(NativeLibrary.GetExport(library, name));
            var create = Export<Create>("libera_spawnable_host_create");
            var advance = Export<Advance>("libera_spawnable_host_advance");
            var release = Export<Release>("libera_spawnable_host_release");
            var count = Export<Count>("libera_spawnable_host_cpu_particle_count");
            var particle = Export<Particle>("libera_spawnable_host_cpu_particle_at");
            (double Shell, double Inner) Glow(GraphSnapshot graph)
            {
                var sparks = graph.Nodes.Single(node => node.Name == "Sparks").Id.ToByteArray(true);
                var bytes = SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph));
                Check(create(bytes, (ulong)bytes.Length, 32, 64 * 1024 * 1024, 4096, 10000, out var host));
                var memory = Marshal.AllocHGlobal(CpuParticleSnapshotLayout.Size);
                try
                {
                    for (var step = 0; step <= 12; ++step) Check(advance(host, step * .05, step == 0 ? 0 : .05));
                    Check(count(host, sparks, out var alive));
                    double shell = 0, inner = 0;
                    int shellCount = 0, innerCount = 0;
                    for (uint index = 0; index < alive; ++index)
                    {
                        Check(particle(host, sparks, index, memory));
                        var p = Enumerable.Range(0, 3).Select(lane => CpuParticleSnapshotLayout.Lane(memory, lane)).ToArray();
                        var alpha = CpuParticleSnapshotLayout.Lane(memory, 6);
                        var radius = Math.Sqrt(p.Sum(value => value * value));
                        if (Math.Abs(radius - 1) < .1) { shell += alpha; shellCount++; }
                        else if (radius < .4) { inner += alpha; innerCount++; }
                    }
                    Require(shellCount > 0 && innerCount > 0, $"Sparks reach the shell ({shellCount}) and the inside ({innerCount}).");
                    return (shell / shellCount, inner / innerCount);
                }
                finally { Marshal.FreeHGlobal(memory); Check(release(host)); }
            }
            // Point Set → Local Field: a Local Collect Libera Particles collects the effect's own tagged Point Set.
            var world = Glow(ParticleSamples.Create("CpuPointSetField"));
            var local = Glow(ToLocal(ParticleSamples.Create("CpuPointSetField")));
            Require(local.Shell > 2 * local.Inner && Math.Abs(local.Shell - world.Shell) < 1e-9 && Math.Abs(local.Inner - world.Inner) < 1e-9,
                $"A Local Collect reads the tagged Point Set like the World one: shell {local.Shell:F4} / {world.Shell:F4}, inside {local.Inner:F4} / {world.Inner:F4}.");

            // Local Field (remember) → Local Topology → Topology Points → Emission.
            int Born(GraphSnapshot graph)
            {
                var sparks = graph.Nodes.Single(node => node.Name == "Sparks").Id.ToByteArray(true);
                var bytes = SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph));
                Check(create(bytes, (ulong)bytes.Length, 32, 64 * 1024 * 1024, 4096, 10000, out var host));
                try
                {
                    for (var step = 0; step <= 10; ++step) Check(advance(host, step * .05, step == 0 ? 0 : .05));
                    Check(count(host, sparks, out var alive));
                    return (int)alive;
                }
                finally { Check(release(host)); }
            }
            var chained = ToLocal(ParticleSamples.Create("CpuPointSetFieldTopology"));
            Require(PointSetTable.Extract(TopologyLayer.HoistLocalTopologies(chained)).Sets[1].TopologyRoute is { Rule: "spatial", PointSet: -1 },
                "Topology Points resolve a Local Topology sourced from a remembering Local Field.");
            var bornWorld = Born(ParticleSamples.Create("CpuPointSetFieldTopology"));
            var bornLocal = Born(chained);
            Require(bornLocal > 0 && bornLocal == bornWorld, $"Sparks are born on the Local route's lines as on the World one ({bornLocal} / {bornWorld}).");
        }
        finally { NativeLibrary.Free(library); }
    }

    private static void VerifyRootFlow()
    {
        var topology = RootFlow.Build(ParticleSamples.Create("CpuPointSetTopology"));
        Require(topology.AttributeToWorld && !topology.AttributeToLocal && topology.World.Topologies == 1 && topology.Local.Topologies == 0 &&
                topology.EffectReadsWorld && topology.PointSets.Select(set => (set.Name, set.Origin)).SequenceEqual(
                    [(ParticleSamples.PointSetTopologyShell, PointSetOrigin.Effect), (ParticleSamples.PointSetTopologyLines, PointSetOrigin.Particles)]),
            "World route: Attribute → World, a World topology drawn by the effect, badges Effect and Particles.");
        var local = RootFlow.Build(ToLocal(ParticleSamples.Create("CpuPointSetFieldTopology")));
        Require(local.AttributeToLocal && !local.AttributeToWorld && local.Local is { Fields: 1, Topologies: 1, FieldToTopology: true, TopologyToField: false } &&
                local.World is { Fields: 0, Topologies: 0 } && local.EffectReadsLocal && !local.EffectReadsWorld,
            "Local route: Attribute → Local, Field → Topology in the Local triangle, read by the effect.");
        var empty = RootFlow.Build(new GraphSnapshot([], []));
        Require(empty.PointSets.Count == 0 && !empty.AttributeToWorld && !empty.AttributeToLocal && !empty.AttributeToEffect && !empty.EffectToAttribute &&
                !empty.World.FieldToTopology && !empty.Local.FieldToTopology, "An empty effect shows no arrows.");
    }

    private static void VerifyScreen()
    {
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        graph.InitializeFromSnapshot(ToLocal(ParticleSamples.Create("CpuPointSetFieldTopology")));
        graph.ShowRootOverview();
        var overview = new EffectOverviewView { DataContext = graph };
        var window = new Window { Width = 1200, Height = 900, Content = overview };
        window.Show();
        try
        {
            Dispatcher.UIThread.RunJobs();
            window.UpdateLayout();
            Dispatcher.UIThread.RunJobs();
            var named = overview.GetVisualDescendants().OfType<Control>().Where(item => item.Name is not null).ToLookup(item => item.Name!);
            Require(named["PointSetBadge_" + ParticleSamples.PointSetFieldTopologyTorus].Any() &&
                    named["PointSetBadge_" + ParticleSamples.PointSetFieldTopologyLines].Any(), "The Attribute card shows a badge per Point Set.");
            // #245: every possible arrow shows; only the used ones are strong.
            static bool Used(Control control) => control.Classes.Contains("used");
            Require(named["AttributeToLocalArrow"].Single() is { IsVisible: true } toLocal && Used(toLocal) &&
                    named["AttributeToWorldArrow"].Single() is { IsVisible: true } toWorld && !Used(toWorld) && toWorld.Opacity < 1,
                "Both Attribute arrows show; only Attribute → Local is strong.");
            Require(Used(named["LocalFieldToTopology"].Single()) && !Used(named["WorldFieldToTopology"].Single()) &&
                    !Used(named["LocalTopologyToField"].Single()) && Used(named["LocalReads"].Single()) && !Used(named["WorldReads"].Single()) &&
                    named["WorldWrites"].Single().Opacity < 1,
                "Every triangle and read / write arrow shows; the Local Field → Topology arrow and the Local read line are strong.");
            Require(named["LocalConstraintTile"].Single().Opacity < 1, "The Constraint corner stays empty until #193.");
            Require(named["EditLocalField"].Single() is Button { Tag: "LocalField" } && named["EditLocalTopology"].Single() is Button { Tag: "LocalTopology" } &&
                    named["EditWorldField"].Single() is Button { Tag: "Field" } && named["EditWorldTopology"].Single() is Button { Tag: "Topology" },
                "Each Field and Topology tile holds its Edit button.");
            Require(!named["LocalFieldSummary"].Any(), "The Local card has no separate count line: the tiles show the counts.");
            var path = (Avalonia.Controls.Shapes.Path)named["LocalReads"].Single();
            Require(path.StrokeDashArray is null || path.StrokeDashArray.Count == 0, "A read is a solid line.");
            Require(!named["TopologyOwnerList"].Any(), "The root has no Particle Topology list.");
            Require(named["LocalTopologyTile"].Single().GetVisualDescendants().OfType<Button>().Any(button => Equals(button.Tag, "LocalTopology")),
                "The Local Topology tile has the Edit button for Local Topology.");
        }
        finally { window.Close(); }
    }

    // Moves a sample's World Field and World Topology graphs into the root's Local Field and Local Topology graphs.
    internal static GraphSnapshot ToLocal(GraphSnapshot graph)
    {
        var field = GraphLayers.Find(graph, GraphLayer.Field);
        var topology = GraphLayers.Find(graph, GraphLayer.Topology);
        var result = graph with { Nodes = graph.Nodes.Where(node => node.Id != field?.Id && node.Id != topology?.Id).ToArray() };
        if (field?.ChildGraph is { } fields)
        {
            result = GraphLayers.EnsureLocalField(result, out var container);
            result = result with { Nodes = result.Nodes.Select(node => node.Id == container.Id ? node with { ChildGraph = fields } : node).ToArray() };
        }
        if (topology?.ChildGraph is { } topologies)
        {
            result = GraphLayers.EnsureLocalTopology(result, out var container);
            result = result with { Nodes = result.Nodes.Select(node => node.Id == container.Id ? node with { ChildGraph = topologies } : node).ToArray() };
        }
        return result;
    }

    private static void Reject(Action action, string expected)
    {
        try { action(); }
        catch (InvalidDataException ex) when (ex.Message.Contains(expected, StringComparison.Ordinal)) { return; }
        throw new InvalidOperationException($"Expected an error containing '{expected}'.");
    }

    private static void Require(bool valid, string message) { if (!valid) throw new InvalidOperationException(message); }
    private static void Check(int result) => Require(result == 0, "Native Local Topology operation failed: " + result);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Create(byte[] data, ulong bytes, uint active, ulong budget, uint events, uint instructions, out ulong host);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Advance(ulong host, double time, double delta);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Release(ulong host);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Count(ulong host, byte[] id, out uint count);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Particle(ulong host, byte[] id, uint index, nint output);
}
