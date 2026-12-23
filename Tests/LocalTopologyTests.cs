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
        VerifyConstraintTile();
        VerifyEffectCounts();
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
            var world = Glow(LiberaFx.Tests.RouteFixtures.PointSetField());
            var local = Glow(ToLocal(LiberaFx.Tests.RouteFixtures.PointSetField()));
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
        // #193: the points decide a Constraint's side; its arrows need the ◆ topology on the same side.
        var band = ParticleSamples.Create(ParticleSamples.RubberBandName);
        var across = RootFlow.Build(band);
        Require(across.Constraints is [{ PointSet: ParticleSamples.RubberBandSet, World: false }] && across.World.Constraints == 0 &&
                across.Local is { Constraints: 1, TopologyToConstraint: false, ConstraintToTopology: false },
            "A Constraint on this effect's points is Local; its World topology gives the Local triangle no arrow.");
        Require(RootFlow.Build(ToLocal(band)).Local is { Constraints: 1, TopologyToConstraint: true, ConstraintToTopology: true, FieldToConstraint: false },
            "With a Local topology both Topology / Constraint arrows are used.");
        var shared = RootFlow.Build(OnSharedPoints(band));
        Require(shared.Constraints is [{ World: true }] && shared.World is { Constraints: 1, TopologyToConstraint: true, ConstraintToTopology: true } &&
                shared.Local.Constraints == 0, "A Constraint on shared points is World.");
        var empty = RootFlow.Build(new GraphSnapshot([], []));
        Require(empty.PointSets.Count == 0 && !empty.AttributeToWorld && !empty.AttributeToLocal && !empty.AttributeToEffect && !empty.EffectToAttribute &&
                !empty.World.FieldToTopology && !empty.Local.FieldToTopology && empty.Constraints.Count == 0 && !empty.Local.TopologyToConstraint, "An empty effect shows no arrows.");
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
            Require(!Used(named["LocalTopologyToConstraint"].Single()) && !Used(named["LocalConstraintToTopology"].Single()) &&
                    !Used(named["LocalFieldToConstraint"].Single()) && named["EditLocalConstraint"].Single() is Button { IsEnabled: true },
                "The Constraint tile has its arrows, faint while nothing uses them, and an Edit button.");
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

    // The Effect card counts each kind of system, also inside Spawnable Groups in Spawnable Groups; 0 is muted, and an undo counts again.
    private static void VerifyEffectCounts()
    {
        static GraphNodeSnapshot Node(string kind, params GraphNodeSnapshot[] children)
        {
            var definition = GraphNodeDefinition.Find(new GraphNodeKind(kind))!;
            return new(Guid.NewGuid(), definition.Kind, definition.Name, 0, 0, definition.PortType, definition.PortCategory,
                ChildGraph: kind == "SpawnableGroup" ? new GraphSnapshot(children, []) : null);
        }
        Require(RootFlow.Build(new GraphSnapshot([], [])).Effect == new RootEffectCounts(0, 0, 0, 0), "An empty effect has none.");
        var nested = new GraphSnapshot([Node("DirectDraw"), Node("CpuParticle"), Node("SpawnableGroup", Node("CpuParticle"), Node("Fluid2D"),
            Node("SpawnableGroup", Node("CpuParticle"), Node("DirectDraw")))], []);
        Require(RootFlow.Build(nested).Effect == new RootEffectCounts(2, 3, 0, 2), "Nested groups count, a fluid does not: " + RootFlow.Build(nested).Effect);

        var history = new UndoRedoManager();
        var graph = new GraphWorkspaceViewModel(history);
        graph.ShowRootOverview();
        var overview = new EffectOverviewView { DataContext = graph };
        var window = new Window { Width = 1200, Height = 1000, Content = overview };
        window.Show();
        void Shows(string when, params (string Name, int Count)[] expected)
        {
            graph.ShowRootOverview();
            Dispatcher.UIThread.RunJobs();
            window.UpdateLayout();
            var lines = overview.FindControl<StackPanel>("EffectCounts")!.Children.ToArray();
            string[] shown = [.. lines.Select(line => Avalonia.Automation.AutomationProperties.GetName(line) ?? "")];
            Require(shown.SequenceEqual(expected.Select(item => $"{item.Name}: {item.Count}")), $"{when}: {string.Join(", ", shown)}");
            Require(lines.Zip(expected).All(pair => pair.First.Classes.Contains("none") == (pair.Second.Count == 0) &&
                pair.First.GetVisualDescendants().OfType<TextBlock>().Select(text => text.Text).SequenceEqual([pair.Second.Name, pair.Second.Count.ToString(System.Globalization.CultureInfo.InvariantCulture)])),
                when + ": each line has its name and number; only a 0 is muted.");
            var world = overview.FindControl<Border>("WorldCard")!;
            var effect = overview.FindControl<Border>("EffectCard")!;
            Require(effect.Bounds.Height == world.Bounds.Height && effect.Bounds.Width == 280 && ((Control)effect.Child!).DesiredSize.Height <= ((Control)world.Child!).DesiredSize.Height,
                when + ": the lines fit into the card as high as World and Local.");
        }
        try
        {
            Shows("New", ("Direct Draw", 0), ("CPU Particle", 0), ("GPU Particle", 0), ("Spawnable Group", 0));
            graph.EnterLayer(GraphLayer.Effect);
            graph.CreateNode(new GraphNodeKind("GpuParticle"), 0, 0);
            Shows("One GPU Particle", ("Direct Draw", 0), ("CPU Particle", 0), ("GPU Particle", 1), ("Spawnable Group", 0));
            graph.EnterLayer(GraphLayer.Effect);
            graph.CreateNode(GraphNodeKind.SpawnableGroup, 400, 0);
            Shows("A group", ("Direct Draw", 0), ("CPU Particle", 0), ("GPU Particle", 1), ("Spawnable Group", 1));
            graph.AutoDestroyWhenIdle = false;
            Shows("A group and the badge", ("Direct Draw", 0), ("CPU Particle", 0), ("GPU Particle", 1), ("Spawnable Group", 1));
            history.Undo();
            history.Undo();
            Shows("Undo", ("Direct Draw", 0), ("CPU Particle", 0), ("GPU Particle", 1), ("Spawnable Group", 0));
            history.Undo();
            Shows("Undo again", ("Direct Draw", 0), ("CPU Particle", 0), ("GPU Particle", 0), ("Spawnable Group", 0));
            history.Redo();
            Shows("Redo", ("Direct Draw", 0), ("CPU Particle", 0), ("GPU Particle", 1), ("Spawnable Group", 0));
        }
        finally { window.Close(); }
    }

    // #193: the Constraint tile counts the cards, its arrows follow the topology, and Edit opens the Attribute Graph on the
    // card; with several cards it asks which Point Set.
    private static void VerifyConstraintTile()
    {
        static Button Open(GraphSnapshot snapshot, out GraphWorkspaceViewModel graph, out Window window)
        {
            graph = new GraphWorkspaceViewModel(new UndoRedoManager());
            graph.InitializeFromSnapshot(snapshot);
            graph.ShowRootOverview();
            var overview = new EffectOverviewView { DataContext = graph };
            window = new Window { Width = 1200, Height = 900, Content = overview };
            window.Show();
            Dispatcher.UIThread.RunJobs();
            window.UpdateLayout();
            Dispatcher.UIThread.RunJobs();
            var named = overview.GetVisualDescendants().OfType<Control>().Where(item => item.Name is not null).ToLookup(item => item.Name!);
            Require(named["LocalTopologyToConstraint"].Single().Classes.Contains("used") && named["LocalConstraintToTopology"].Single().Classes.Contains("used") &&
                    !named["WorldTopologyToConstraint"].Single().Classes.Contains("used"), "The Local Topology / Constraint arrows are strong.");
            var count = overview.Flow!.Local.Constraints.ToString(System.Globalization.CultureInfo.InvariantCulture);
            Require(named["LocalConstraintTile"].Single().GetVisualDescendants().OfType<TextBlock>().Any(item => item.Text == count), "The tile shows the number of Constraints.");
            return (Button)named["EditLocalConstraint"].Single();
        }
        static void Press(Button button)
        {
            button.RaiseEvent(new Avalonia.Interactivity.RoutedEventArgs(Button.ClickEvent));
            Dispatcher.UIThread.RunJobs();
        }
        var one = ToLocal(ParticleSamples.Create(ParticleSamples.RubberBandName));
        var edit = Open(one, out var single, out var window);
        try
        {
            Press(edit);
            Require(single.IsAttributeLayer && single.SelectedNodes is [{ } card] && card.Id == RootFlow.Build(one).Constraints[0].NodeId,
                "Edit opens the Attribute Graph with the only Constrain Points card selected.");
        }
        finally { window.Close(); }
        var two = WithSecondBand(one);
        var cards = RootFlow.Build(two).Constraints;
        Require(cards.Count == 2, "Two Constrain Points cards are listed.");
        edit = Open(two, out var several, out window);
        try
        {
            Press(edit);
            Require(several.IsRootOverview && Avalonia.Controls.Primitives.FlyoutBase.GetAttachedFlyout(edit) is MenuFlyout, "Several Constraints ask which one first.");
            var items = ((MenuFlyout)Avalonia.Controls.Primitives.FlyoutBase.GetAttachedFlyout(edit)!).Items.OfType<MenuItem>().ToArray();
            Require(items.Select(item => ((TextBlock)item.Header!).Text).SequenceEqual(cards.Select(item => item.PointSet)), "The list names the Point Sets.");
            items[1].RaiseEvent(new Avalonia.Interactivity.RoutedEventArgs(MenuItem.ClickEvent));
            Dispatcher.UIThread.RunJobs();
            Require(several.IsAttributeLayer && several.SelectedNodes is [{ } picked] && picked.Id == cards[1].NodeId, "Picking one opens the Attribute Graph on that card.");
        }
        finally { window.Close(); }
    }

    private static GraphSnapshot InAttribute(GraphSnapshot graph, Func<GraphSnapshot, GraphSnapshot> edit)
    {
        var layer = GraphLayers.Find(graph, GraphLayer.Attribute)!;
        return graph with { Nodes = graph.Nodes.Select(node => node.Id == layer.Id ? node with { ChildGraph = edit(node.ChildGraph!) } : node).ToArray() };
    }

    // The rubber band on an External Points card that reads a shared name, instead of the Disk.
    private static GraphSnapshot OnSharedPoints(GraphSnapshot graph) => InAttribute(graph, attribute =>
    {
        var disk = attribute.Nodes.Single(node => node.Kind.Value.EndsWith("ProceduralModel", StringComparison.Ordinal) || node.Name == "Disk");
        var definition = GraphNodeDefinition.Find(new GraphNodeKind(PointSetTable.ExternalPointsKind))!;
        var points = new GraphNodeSnapshot(Guid.NewGuid(), definition.Kind, "Shared", disk.X, disk.Y, definition.PortType, definition.PortCategory,
            Parameters: [new NodeParameterSnapshot("source", "string", System.Text.Json.JsonSerializer.SerializeToElement("shared"))]);
        return attribute with
        {
            Nodes = attribute.Nodes.Select(node => node.Id == disk.Id ? points : node).ToArray(),
            Connections = attribute.Connections.Select(edge => edge.SourceNodeId == disk.Id ? edge with { SourceNodeId = points.Id, SourcePortId = definition.OutputPorts![0].Id } : edge).ToArray()
        };
    });

    // A second output with its own Constrain Points card on the same source.
    private static GraphSnapshot WithSecondBand(GraphSnapshot graph) => InAttribute(graph, attribute =>
    {
        var card = attribute.Nodes.Single(node => node.Kind.Value == PointSetConstraintCompilation.Kind);
        var output = attribute.Nodes.Single(node => node.Kind.Value == PointSetTable.OutputKind);
        var card2 = card with { Id = Guid.NewGuid() };
        var output2 = output with { Id = Guid.NewGuid(), Parameters = output.Parameters!.Select(item => item.Id == "name"
            ? item with { Value = System.Text.Json.JsonSerializer.SerializeToElement("Second_band") } : item).ToArray() };
        Guid Copy(Guid id) => id == card.Id ? card2.Id : id == output.Id ? output2.Id : id;
        return attribute with
        {
            Nodes = [.. attribute.Nodes, card2, output2],
            Connections = [.. attribute.Connections, .. attribute.Connections.Where(edge => edge.TargetNodeId == card.Id || edge.TargetNodeId == output.Id)
                .Select(edge => edge with { SourceNodeId = Copy(edge.SourceNodeId), TargetNodeId = Copy(edge.TargetNodeId) })]
        };
    });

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
