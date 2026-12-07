using System.Text.Json;
using Avalonia.Controls;
using Avalonia.LogicalTree;
using Avalonia.Threading;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Compilation;
using LiberaFx.Services.Gpu;
using LiberaFx.ViewModels.Graph;
using LiberaFx.Views.Graph;

namespace LiberaFx.Tests;

// Local Field (ui-root-cards §3): scopes = root + Spawnable Groups; a scope reads its own and
// its ancestors' fluids, never a sibling's; packages name the ancestor fluids a scope reads.
internal static class LocalFieldTests
{
    public static void Run()
    {
        var factory = new GraphWorkspaceViewModel(new UndoRedoManager());
        var rootFluid = Snapshot(factory, GpuParticleEditorService.CreateFluid(factory).Id) with { Name = "Root fluid" };
        var aFluid = Snapshot(factory, GpuParticleEditorService.CreateFluid(factory).Id) with { Name = "A fluid" };
        var cFluid = Snapshot(factory, GpuParticleEditorService.CreateFluid(factory).Id) with { Name = "C fluid" };
        var consumer = Consumer(factory, (rootFluid.Id, "rootVelocity"), (aFluid.Id, "aVelocity"));

        var groupB = Spawnable("B", new GraphSnapshot([consumer], []));
        var groupA = Spawnable("A", new GraphSnapshot([aFluid, groupB], []));
        var groupC = Spawnable("C", new GraphSnapshot([cFluid], []));
        var spawn = Node(GraphNodeKind.InputSignal, null) with
        {
            Parameters = [new NodeParameterSnapshot("name", "string", JsonSerializer.SerializeToElement("spawn"))]
        };
        var spawnC = spawn with { Id = Guid.NewGuid(), Parameters = [new NodeParameterSnapshot("name", "string", JsonSerializer.SerializeToElement("spawnC"))] };
        var document = new GraphSnapshot([spawn, spawnC, rootFluid, groupA, groupC],
            [new(spawn.Id, groupA.Id, "spawn", "then"), new(spawnC.Id, groupC.Id, "spawn", "then")]) { AutoDestroyWhenIdle = false };

        var tree = LocalFieldScopes.Build(document, "Root");
        var a = tree.Children.Single(scope => scope.GroupId == groupA.Id);
        var b = a.Children.Single();
        Require(tree.Fields.Single().Node.Id == rootFluid.Id && tree.Children.Count == 2 && a.Fields.Single().Node.Id == aFluid.Id &&
            b.GroupId == groupB.Id && b.Fields.Count == 0 && b.Depth == 2, "Scopes are root › A › B and root › C, each with its own fluids.");
        Require(LocalFieldScopes.ScopeOf(tree, document, consumer.Id) == b &&
            b.VisibleFields().Select(item => item.Field.Node.Id).SequenceEqual([aFluid.Id, rootFluid.Id]),
            "B sees A's fluid and the root fluid, nearest first, and not C's.");

        var package = SpawnableGroupPackage.Compile(document);
        var template = package.Templates.Single(item => item.ContainerId == groupB.Id);
        using (var payload = JsonDocument.Parse(template.GpuPrograms))
        {
            var ancestors = payload.RootElement.GetProperty("ancestorProducers").EnumerateArray()
                .ToDictionary(item => item.GetProperty("nodeId").GetGuid());
            Require(ancestors.Count == 2 && ancestors[rootFluid.Id].GetProperty("containerId").ValueKind == JsonValueKind.Null &&
                ancestors[aFluid.Id].GetProperty("containerId").GetGuid() == groupA.Id &&
                ancestors[aFluid.Id].GetProperty("kind").GetString() == "Fluid2D",
                "B's package names the root fluid (no container) and A's fluid (container A).");
            var parents = payload.RootElement.GetProperty("parentScopes").EnumerateArray().ToArray();
            Require(parents.Length == 2 && parents[0].GetGuid() == groupA.Id && parents[1].ValueKind == JsonValueKind.Null,
                "B's package lists the scopes above it, nearest first: A, then the root.");
        }
        using (var payload = JsonDocument.Parse(package.Templates.Single(item => item.ContainerId == groupA.Id).GpuPrograms))
            Require(!payload.RootElement.TryGetProperty("ancestorProducers", out _), "A reads no ancestor fluid, so it names none.");

        var sibling = Consumer(factory, (cFluid.Id, "cVelocity"));
        var wrong = document with
        {
            Nodes = document.Nodes.Select(node => node.Id == groupA.Id
                ? node with { ChildGraph = new GraphSnapshot([aFluid, groupB with { ChildGraph = new GraphSnapshot([sibling], []) }], []) }
                : node).ToArray()
        };
        Require(Throws(() => SpawnableGroupPackage.Compile(wrong)), "B cannot read the fluid of its parent's sibling C.");
        var parentReadsChild = document with
        {
            Nodes = [.. document.Nodes, Consumer(factory, (aFluid.Id, "aVelocity"))]
        };
        Require(Throws(() => SpawnableGroupPackage.Compile(parentReadsChild)), "The root cannot read a child scope's fluid.");

        VerifyScreen(document, consumer.Id, groupC.Id);
        Console.WriteLine("Local Field: scopes, ancestor visibility, ancestor producers in packages, sibling/child rejection and the Local Field screen passed.");
    }

    // Engine fixture: root fluid; OnStart spawns A (its own fluid), whose OnStart spawns B; B's
    // particles read both the root's and A's velocity. Engines resolve them through the parent chain.
    public static void WriteFixture(string directory)
    {
        var factory = new GraphWorkspaceViewModel(new UndoRedoManager());
        // The engines' fluid fixture settings (24 x 40, warm colour) so their colour checks apply.
        GraphNodeSnapshot Fluid(string name)
        {
            var node = GpuParticleEditorService.CreateFluid(factory);
            GpuParticleEditorService.Apply(factory, node.Id, [new()
            {
                Action = "fluid-settings",
                Fluid2D = new() { Width = 24, Height = 40, PressureIterations = 39, ColorG = 0.25f, ColorB = 0.1f }
            }], requireValid: true);
            return Snapshot(factory, node.Id) with { Name = name };
        }
        var rootFluid = Fluid("Root fluid");
        var aFluid = Fluid("A fluid");
        var consumer = Consumer(factory, (rootFluid.Id, "rootVelocity"), (aFluid.Id, "aVelocity"));
        var onStart = GraphNodeDefinition.Core.Single(item => item.TypeName == "OnStart").Kind;
        var startB = Node(onStart, null);
        var groupB = Spawnable("B", new GraphSnapshot([consumer], []) { AutoDestroyWhenIdle = false });
        var groupA = Spawnable("A", new GraphSnapshot([aFluid, startB, groupB], [new(startB.Id, groupB.Id, "spawn", "then")]) { AutoDestroyWhenIdle = false });
        var startA = Node(onStart, null);
        var document = new GraphSnapshot([startA, rootFluid, groupA], [new(startA.Id, groupA.Id, "spawn", "then")]) { AutoDestroyWhenIdle = false };
        var package = SpawnableGroupPackage.Compile(document);
        using (var payload = JsonDocument.Parse(package.Templates.Single(item => item.ContainerId == groupB.Id).GpuPrograms))
            Require(payload.RootElement.GetProperty("ancestorProducers").GetArrayLength() == 2, "The nested fixture names both ancestor fluids.");
        File.WriteAllBytes(Path.Combine(directory, "local-field-nested.lfxp"), SpawnableGroupPackageBinary.Serialize(package));
        // B's GPU programs payload: engine tests bind its consumer by node id and renderer material.
        File.WriteAllBytes(Path.Combine(directory, "local-field-nested.json"), package.Templates.Single(item => item.ContainerId == groupB.Id).GpuPrograms);
    }

    private static void VerifyScreen(GraphSnapshot document, Guid consumerId, Guid groupC)
    {
        var history = new UndoRedoManager();
        var graph = new GraphWorkspaceViewModel(history);
        graph.InitializeFromSnapshot(document);
        Require(graph.VisibleLocalFields(consumerId).Count == 2, "The workspace lists the two fluids the particle can read.");
        var window = new Window { Width = 1200, Height = 700, Content = new GraphEditorView { DataContext = graph } };
        window.Show();
        try
        {
            graph.ShowLocalFieldOverview();
            Pump(window);
            Require(graph.IsLocalFieldOverview && graph.Breadcrumbs.Count == 2, "The Local Field screen is document › Local Field.");
            var view = window.GetLogicalDescendants().OfType<LocalFieldView>().Single();
            Require(view.IsEffectivelyVisible, "The Local Field screen covers the canvas.");
            Require(view.GetLogicalDescendants().OfType<StackPanel>().Count(panel => panel.Tag is LocalFieldScope) == 4,
                "Root, A, B and C each have a column.");
            var before = graph.CreateSnapshot();
            graph.AddLocalFieldFluid([groupC], volume: true);
            Pump(window);
            var c = LocalFieldScopes.Build(graph.CreateSnapshot(), "Root").Children.Single(scope => scope.GroupId == groupC);
            Require(graph.IsLocalFieldOverview && c.Fields.Count == 2 && c.Fields.Any(field => GpuParticleEditorService.IsFluid3D(field.Node.Kind)),
                "+ Fluid 3D adds a fluid to C and returns to the Local Field screen.");
            Require(history.Undo() && GraphSnapshot.ContentEquals(before, graph.CreateSnapshot()), "Undo removes the added fluid.");
            graph.ShowRootOverview();
            Require(graph.IsRootOverview && !graph.IsLocalFieldOverview, "The document crumb returns to the overview cards.");
            graph.NavigateBack();
            Require(graph.IsLocalFieldOverview, "Back returns to the Local Field screen.");
        }
        finally { window.Close(); }
    }

    private static GraphNodeSnapshot Snapshot(GraphWorkspaceViewModel graph, Guid id) => graph.CreateSnapshot().Nodes.Single(node => node.Id == id);

    private static GraphNodeSnapshot Consumer(GraphWorkspaceViewModel graph, params (Guid Producer, string Name)[] fields)
    {
        var consumer = GpuParticleEditorService.Create(graph, 420, 80);
        var edits = new List<GpuEdit> { new() { Action = "capacity", Capacity = 1 } };
        foreach (var (producer, name) in fields)
            edits.Add(new() { Action = "field-add", Field = LiberaGpu.Core.Fields.FieldProviders.Describe(LiberaGpu.Core.Fields.FieldProviders.Fluid2D[0], producer, name) });
        edits.Add(new() { Action = "text", KernelId = "spawn", Text =
            "@Position = float3(0,0,0); @Velocity = float3(0,0,0); @Lifetime = 100; @Size = float2(.1,.1); @Color = float4(1,1,1,1);" });
        edits.Add(new() { Action = "text", KernelId = "update", Text = $"@Velocity = sampleField(\"{fields[0].Name}\", @Position);" });
        GpuParticleEditorService.Apply(graph, consumer.Id, edits, requireValid: false);
        return Snapshot(graph, consumer.Id);
    }

    private static GraphNodeSnapshot Spawnable(string name, GraphSnapshot child) =>
        Node(GraphNodeKind.SpawnableGroup, child) with { Name = name };

    private static GraphNodeSnapshot Node(GraphNodeKind kind, GraphSnapshot? child)
    {
        var definition = GraphNodeDefinition.Find(kind) ?? throw new InvalidOperationException($"Missing {kind}.");
        return new(Guid.NewGuid(), kind, definition.Name, 0, 0, definition.PortType, definition.PortCategory, ChildGraph: child, Parameters: []);
    }

    private static bool Throws(Action action)
    {
        try { action(); return false; }
        catch (Exception ex) when (ex is InvalidDataException or LiberaGpu.Core.GpuValidationException or ArgumentException) { return true; }
    }

    private static void Pump(Window window) { Dispatcher.UIThread.RunJobs(); window.UpdateLayout(); Dispatcher.UIThread.RunJobs(); }

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }
}
