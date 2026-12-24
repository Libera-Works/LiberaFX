using System.Text.Json;
using Avalonia.Controls;
using Avalonia.LogicalTree;
using Avalonia.Threading;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Converter.Cpu;
using LiberaFx.Services.Gpu;
using LiberaFx.ViewModels.Graph;
using LiberaFx.Views.Graph;

namespace LiberaFx.Tests;

// Local Field (ui-root-cards §3): scopes = root + Spawnable Groups; a scope reads its own and
// its ancestors' fluids, never a sibling's; packages name the ancestor fluids a scope reads.
// #183: fluids and Flow Map Fields are stored in their scope's Local Field graph (LocalFieldTestGraphs.Container).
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
        var groupA = Spawnable("A", new GraphSnapshot([LocalFieldTestGraphs.Container(aFluid), groupB], []));
        var groupC = Spawnable("C", new GraphSnapshot([LocalFieldTestGraphs.Container(cFluid)], []));
        var spawn = Node(GraphNodeKind.InputSignal, null) with
        {
            Parameters = [new NodeParameterSnapshot("name", "string", JsonSerializer.SerializeToElement("spawn"))]
        };
        var spawnC = spawn with { Id = Guid.NewGuid(), Parameters = [new NodeParameterSnapshot("name", "string", JsonSerializer.SerializeToElement("spawnC"))] };
        var document = new GraphSnapshot([spawn, spawnC, LocalFieldTestGraphs.Container(rootFluid), groupA, groupC],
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
                ? node with { ChildGraph = new GraphSnapshot([LocalFieldTestGraphs.Container(aFluid), groupB with { ChildGraph = new GraphSnapshot([sibling], []) }], []) }
                : node).ToArray()
        };
        Require(Throws(() => SpawnableGroupPackage.Compile(wrong)), "B cannot read the fluid of its parent's sibling C.");
        var parentReadsChild = document with
        {
            Nodes = [.. document.Nodes, Consumer(factory, (aFluid.Id, "aVelocity"))]
        };
        Require(Throws(() => SpawnableGroupPackage.Compile(parentReadsChild)), "The root cannot read a child scope's fluid.");

        VerifyStorage(document, rootFluid, consumer.Id);
        VerifyPasteDocument();
        VerifyScreen(document, consumer.Id, groupC.Id);
        VerifyFlowMap(factory, spawn);
        Console.WriteLine("Local Field: scopes, ancestor visibility, ancestor producers in packages, sibling/child rejection, storage in the Local Field graph (save/load, undo/redo, compile), Flow Map Field lowering and the Local Field screen passed.");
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
        var groupA = Spawnable("A", new GraphSnapshot([LocalFieldTestGraphs.Container(aFluid), startB, groupB], [new(startB.Id, groupB.Id, "spawn", "then")]) { AutoDestroyWhenIdle = false });
        var startA = Node(onStart, null);
        var document = new GraphSnapshot([startA, LocalFieldTestGraphs.Container(rootFluid), groupA], [new(startA.Id, groupA.Id, "spawn", "then")]) { AutoDestroyWhenIdle = false };
        var package = SpawnableGroupPackage.Compile(document);
        using (var payload = JsonDocument.Parse(package.Templates.Single(item => item.ContainerId == groupB.Id).GpuPrograms))
            Require(payload.RootElement.GetProperty("ancestorProducers").GetArrayLength() == 2, "The nested fixture names both ancestor fluids.");
        File.WriteAllBytes(Path.Combine(directory, "local-field-nested.lfxp"), SpawnableGroupPackageBinary.Serialize(package));
        // B's GPU programs payload: engine tests bind its consumer by node id and renderer material.
        File.WriteAllBytes(Path.Combine(directory, "local-field-nested.json"), package.Templates.Single(item => item.ContainerId == groupB.Id).GpuPrograms);
    }

    // #183: a fluid is stored in its scope's Local Field graph. Saving and loading keeps it there, the compiler runs it as the
    // scope's GPU work, a fluid left in the Effect Graph is refused (no old-format reader), and an Owner Matrix in the Local
    // Field graph places it.
    private static void VerifyStorage(GraphSnapshot document, GraphNodeSnapshot rootFluid, Guid consumerId)
    {
        var history = new UndoRedoManager();
        var graph = new GraphWorkspaceViewModel(history);
        graph.InitializeFromSnapshot(document);
        using var stream = new MemoryStream();
        new LiberaFx.Services.Project.ProjectFileService().SaveAsync(stream, graph).GetAwaiter().GetResult();
        stream.Position = 0;
        var loaded = LiberaFx.Services.Project.ProjectDocumentReader.LoadAsync(stream).GetAwaiter().GetResult().Graph;
        Require(LocalFieldTestGraphs.LocalGraph(loaded)?.Nodes.Any(node => node.Id == rootFluid.Id) == true &&
            loaded.Nodes.All(node => node.Id != rootFluid.Id),
            "A saved and loaded document keeps the root fluid in the root's Local Field graph.");
        var package = SpawnableGroupPackage.Compile(loaded);
        Require(package.RootGpuContainers.Any(node => node.Id == rootFluid.Id),
            "The compiler runs a Local Field graph's fluid as GPU work of its scope.");

        var old = document with { Nodes = [.. document.Nodes.Where(node => node.Kind != GraphLayers.LocalFieldKind), rootFluid] };
        Require(ThrowsWith(() => SpawnableGroupPackage.Compile(old), "Fluid 2D"),
            "A fluid left directly in the Effect Graph is refused and named (no old-format reader).");
        graph.EnterScopeGraph([]);
        Require(!graph.CanCreateNode(GpuParticleEditorService.FluidKind, out _) && !graph.CanCreateNode(FlowMapFieldSchema.Kind, out _),
            "Add Node in the Effect Graph does not offer a fluid or a Flow Map Field.");
        graph.EnterLocalFieldGraph([]);
        Require(graph.CanCreateNode(GpuParticleEditorService.Fluid3DKind, out _) && graph.CanCreateNode(FlowMapFieldSchema.Kind, out _) &&
            graph.CanCreateNode(new GraphNodeKind(OwnerMatrixLowering.KindName), out _) && !graph.CanCreateNode(GpuParticleEditorService.Kind, out _),
            "The Local Field graph offers fluids, Flow Map Fields and Owner Matrix, not GPU particles.");
        graph.EnterScopeGraph([]);

        var owner = Node(new GraphNodeKind(OwnerMatrixLowering.KindName), null);
        var placed = document with
        {
            Nodes = document.Nodes.Select(node => node.Kind == GraphLayers.LocalFieldKind
                ? LocalFieldTestGraphs.Container([rootFluid, owner], [new(owner.Id, rootFluid.Id, "drawMatrix", "value")]) with { Id = node.Id }
                : node).ToArray()
        };
        Require(SpawnableGroupPackage.Compile(placed).RootGpuContainers.Any(node => node.Id == rootFluid.Id),
            "An Owner Matrix in the Local Field graph places the fluid and compiles.");
        var crossing = placed with
        {
            Nodes = placed.Nodes.Select(node => node.Kind == GraphLayers.LocalFieldKind
                ? node with { ChildGraph = node.ChildGraph! with { Nodes = [.. node.ChildGraph.Nodes, Primitive("Push")],
                    Connections = [.. node.ChildGraph.Connections] } }
                : node).ToArray()
        };
        Require(SpawnableGroupPackage.Compile(crossing).RootGpuContainers.Any(node => node.Id == rootFluid.Id),
            "A fluid and a Primitive Field share one Local Field graph.");

        // Undo / redo of adding a fluid to the root's Local Field graph.
        var before = graph.CreateSnapshot();
        graph.EnterLocalFieldGraph([]);
        var added = graph.CreateNode(GpuParticleEditorService.FluidKind, 80, 80);
        Require(graph.IsLocalFieldLayer && LocalFieldTestGraphs.LocalGraph(graph.Document.CreateSnapshot())!.Nodes.Any(node => node.Id == added.Id),
            "Add Node ▸ Fluid 2D in the Local Field graph adds the fluid there.");
        var after = graph.Document.CreateSnapshot();
        Require(history.Undo() && GraphSnapshot.ContentEquals(before, graph.Document.CreateSnapshot()), "Undo removes the added fluid.");
        Require(history.Redo() && GraphSnapshot.ContentEquals(after, graph.Document.CreateSnapshot()), "Redo adds it back.");
        Require(graph.VisibleLocalFields(consumerId).Count == 3, "The consumer sees the added root fluid next to the root and A fluids.");
    }

    // A sample pasted into a document (MCP create_particle_sample) keeps its GPU particle reading its own fluid: the
    // fluid in the Local Field graph and the particle in the Effect Graph take new ids together.
    private static void VerifyPasteDocument()
    {
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        for (var copy = 0; copy < 2; copy++)
            graph.PasteDocument(LiberaFx.Services.Samples.ParticleSamples.Create("GpuFluidVelocity"), 40 + copy * 600, 40);
        var document = graph.CreateSnapshot();
        var fluids = LocalFieldTestGraphs.LocalGraph(document)!.Nodes.Where(node => node.Kind == GpuParticleEditorService.FluidKind).ToArray();
        var readers = document.Nodes.Where(node => node.Kind == GpuParticleEditorService.Kind).ToArray();
        var providers = readers.SelectMany(node => GpuParticleEditorService.ReadState(node).Program.Fields ?? [])
            .Select(field => field.Provider!.ProducerNodeId).Distinct().ToArray();
        Require(fluids.Length == 2 && readers.Length == 2 && providers.Length == 2 && providers.All(id => fluids.Any(fluid => fluid.Id == id)),
            "Two pasted copies of a fluid sample share one Local Field graph, and each particle reads its own copy of the fluid.");
        Require(SpawnableGroupPackage.Compile(document).RootGpuContainers.Count(node => GpuParticleEditorService.IsFluid(node.Kind)) == 2,
            "The pasted document compiles with both fluids.");
    }

    private static GraphNodeSnapshot Primitive(string name) => Node(new GraphNodeKind("WorldFieldPublishAttractor"), null) with
    {
        Name = name,
        Parameters = [new NodeParameterSnapshot("fieldName", "string", JsonSerializer.SerializeToElement(name))]
    };

    private static bool ThrowsWith(Action action, string text)
    {
        try { action(); return false; }
        catch (Exception ex) when (ex is InvalidDataException or InvalidOperationException) { return ex.Message.Contains(text, StringComparison.Ordinal); }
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
            graph.EnterLocalFieldGraph([groupC]);
            graph.CreateNode(GpuParticleEditorService.Fluid3DKind, 80, 80);
            Pump(window);
            var c = LocalFieldScopes.Build(graph.CreateSnapshot(), "Root").Children.Single(scope => scope.GroupId == groupC);
            Require(graph.IsLocalFieldLayer && c.Fields.Count == 2 && c.Fields.Any(field => GpuParticleEditorService.IsFluid3D(field.Node.Kind)) &&
                c.Fields.All(field => field.ParentPath.SequenceEqual([groupC, c.Container!.Id])) &&
                window.GetLogicalDescendants().OfType<LayerFlowView>().Single().GetLogicalDescendants().OfType<Border>()
                    .Count(card => card.Tag is GraphNodeViewModel { Definition.Kind.Value: "Fluid2D" or "Fluid3D" }) == 2,
                "A fluid added in C's Local Field graph is stored there and shown as a card next to C's fluid.");
            Require(history.Undo() && GraphSnapshot.ContentEquals(before, graph.CreateSnapshot()), "Undo removes the added fluid.");
            graph.ShowLocalFieldOverview();
            graph.ShowRootOverview();
            Require(graph.IsRootOverview && !graph.IsLocalFieldOverview, "The document crumb returns to the overview cards.");
            graph.NavigateBack();
            Require(graph.IsLocalFieldOverview, "Back returns to the Local Field screen.");
        }
        finally { window.Close(); }
    }

    // Flow Map Field: a Field like the others. For the engines it is a Fluid 2D that stands still, filled once from the texture (#455).
    private static void VerifyFlowMap(GraphWorkspaceViewModel factory, GraphNodeSnapshot spawn)
    {
        const string path = "Game/Textures/Wind";
        GraphNodeSnapshot FlowMap(string texture, params NodeParameterSnapshot[] more) => Node(FlowMapFieldSchema.Kind, null) with
        {
            Name = "Wind map",
            Parameters =
            [
                new NodeParameterSnapshot("assetPath", "string", JsonSerializer.SerializeToElement(texture)),
                new NodeParameterSnapshot("worldMinimum", "vector2", JsonSerializer.SerializeToElement(new[] { -5.0, -1.0 })),
                new NodeParameterSnapshot("worldMaximum", "vector2", JsonSerializer.SerializeToElement(new[] { 5.0, 3.0 })), .. more
            ]
        };
        var flow = FlowMap(path);
        var consumer = Reader(factory, "@Velocity = worldField(\"Wind map:velocity\", @Position);");
        var groupId = Guid.NewGuid();
        GraphSnapshot Document(GraphNodeSnapshot map, GraphNodeSnapshot reader) =>
            new GraphSnapshot([spawn, LocalFieldTestGraphs.Container(map), Spawnable("A", new GraphSnapshot([reader], [])) with { Id = groupId }],
                [new(spawn.Id, groupId, "spawn", "then")]) { AutoDestroyWhenIdle = false };
        var document = Document(flow, consumer);

        var tree = LocalFieldScopes.Build(document, "Root");
        Require(tree.Fields.Single().Node.Id == flow.Id, "A Flow Map Field is a Local Field of its scope.");
        var package = SpawnableGroupPackage.Compile(document);
        var lowered = GpuParticleEditorService.ReadState(package.Templates.Single().GpuContainers.Single());
        Require(lowered.Program.Resources.Count == 0 && lowered.Program.Fields is null, "The reader of a Flow Map takes no texture slot.");
        JsonElement Only(GraphSnapshot graph)
        {
            using var payload = JsonDocument.Parse(SpawnableGroupPackage.Compile(graph).RootGpuPrograms);
            var fluids = payload.RootElement.GetProperty("fluidPrograms");
            Require(fluids.GetArrayLength() == 1, "A Flow Map that is read makes one fluid.");
            return fluids[0].Clone();
        }
        var fluid = Only(document);
        Require(fluid.GetProperty("settings").GetProperty("model").GetString() == "FlowMap" && fluid.GetProperty("texture").GetString() == path &&
            fluid.GetProperty("settings").GetProperty("width").GetInt32() == FlowMapFluid.DefaultCells && fluid.GetProperty("settings").GetProperty("domainWidth").GetDouble() == 10 &&
            fluid.GetProperty("settings").GetProperty("domainHeight").GetDouble() == 4 && fluid.GetProperty("settings").GetProperty("sourceVelocityX").GetDouble() == 1 &&
            fluid.TryGetProperty("fieldGrid", out _), "It has the texture, its rectangle and a grid for its readers.");
        fluid = Only(Document(FlowMap(path, new NodeParameterSnapshot("scale", "float", JsonSerializer.SerializeToElement(2.5)),
            new NodeParameterSnapshot("cells", "int", JsonSerializer.SerializeToElement(64))), consumer));
        Require(fluid.GetProperty("settings").GetProperty("sourceVelocityX").GetDouble() == 2.5 && fluid.GetProperty("settings").GetProperty("sourceVelocityY").GetDouble() == 2.5 &&
            fluid.GetProperty("settings").GetProperty("width").GetInt32() == 64, "Scale is the speed that full red or green means, and Cells the size of the grid.");
        var idle = Reader(factory, "@Velocity = float3(0,1,0);");
        using (var payload = JsonDocument.Parse(SpawnableGroupPackage.Compile(Document(FlowMap(""), idle)) is { RootGpuPrograms.Length: > 0 } unread
            ? unread.RootGpuPrograms : "{}"u8.ToArray()))
            Require(!payload.RootElement.TryGetProperty("fluidPrograms", out var none) || none.GetArrayLength() == 0,
                "A Flow Map that nobody reads costs nothing and needs no texture.");
        Require(Throws(() => SpawnableGroupPackage.Compile(Document(FlowMap(""), consumer))), "A Flow Map Field that is read needs a texture.");
        var rootReadsChild = new GraphSnapshot([spawn, consumer, Spawnable("A", new GraphSnapshot([LocalFieldTestGraphs.Container(flow)], []))], [])
        { AutoDestroyWhenIdle = false };
        Require(Throws(() => SpawnableGroupPackage.Compile(rootReadsChild)), "The root cannot read a child scope's Flow Map Field.");

        var history = new UndoRedoManager();
        var graph = new GraphWorkspaceViewModel(history);
        graph.InitializeFromSnapshot(document);
        var groupPath = new[] { groupId };
        graph.EnterLocalFieldGraph(groupPath);
        var added = graph.CreateNode(FlowMapFieldSchema.Kind, 80, 80);
        Require(graph.LocalFieldScopeTree().Children.Single().Fields.Any(field => field.Node.Id == added.Id),
            "Add Node ▸ Flow Map Field in A's Local Field graph adds it to that scope.");
        history.Undo();
        Require(graph.LocalFieldScopeTree().Children.Single().Fields.Count == 0, "Undo removes the Flow Map Field.");
    }

    private static GraphNodeSnapshot Snapshot(GraphWorkspaceViewModel graph, Guid id) => LocalFieldTestGraphs.Find(graph, id);

    private static GraphNodeSnapshot Reader(GraphWorkspaceViewModel graph, string update)
    {
        graph.EnterScopeGraph([]);
        var reader = GpuParticleEditorService.Create(graph, 420, 80);
        GpuParticleEditorService.Apply(graph, reader.Id, [new() { Action = "capacity", Capacity = 1 },
            new() { Action = "text", KernelId = "spawn", Text =
                "@Position = float3(0,0,0); @Velocity = float3(0,0,0); @Lifetime = 100; @Size = float2(.1,.1); @Color = float4(1,1,1,1);" },
            new() { Action = "text", KernelId = "update", Text = update }], requireValid: false);
        return Snapshot(graph, reader.Id);
    }

    private static GraphNodeSnapshot Consumer(GraphWorkspaceViewModel graph, params (Guid Producer, string Name)[] fields) =>
        Consumer(graph, LiberaFx.Converter.Gpu.Fields.FieldProviders.Fluid2D[0], fields);

    private static GraphNodeSnapshot Consumer(GraphWorkspaceViewModel graph, LiberaFx.Converter.Gpu.Fields.FieldProviderOutput output,
        params (Guid Producer, string Name)[] fields)
    {
        graph.EnterScopeGraph([]);
        var consumer = GpuParticleEditorService.Create(graph, 420, 80);
        var edits = new List<GpuEdit> { new() { Action = "capacity", Capacity = 1 } };
        foreach (var (producer, name) in fields)
            edits.Add(new() { Action = "field-add", Field = LiberaFx.Converter.Gpu.Fields.FieldProviders.Describe(output, producer, name) });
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
        catch (Exception ex) when (ex is InvalidDataException or LiberaFx.Converter.Gpu.GpuValidationException or ArgumentException) { return true; }
    }

    private static void Pump(Window window) { Dispatcher.UIThread.RunJobs(); window.UpdateLayout(); Dispatcher.UIThread.RunJobs(); }

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }
}
