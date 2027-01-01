using System.Text.Json;
using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Converter.Cpu;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.Mcp;
using LiberaFx.ViewModels.Graph;

namespace LiberaFx.Tests;

// Local Field kinds (#120, docs/design/field-kinds.md §10): the World Field kinds in a scope's Local Field graph.
// Node places, the editor (Local Field graph, menus, reader names, lag note), the Field table and the CPU package's
// Local Field table, the scope rule, and the native CPU values against the same Fields as World Fields.
internal static partial class WorldFieldTests
{
    public static void LocalKinds()
    {
        LocalPlaces();
        LocalEditor();
        LocalTableAndPackage();
        LocalScopeRule();
        LocalValues();
        LocalGpu();
    }

    private static void LocalPlaces()
    {
        foreach (var kind in new[] { "WorldFieldPublishAttractor", "WorldFieldProcedural", "WorldFieldComposite", WorldFieldTable.SdfKind,
                     WorldFieldTable.SdfShapeKind, "WorldFieldDerived", WorldFieldTable.LineVelocityKind, "WorldFieldCollectParticles" })
            Require(Definition(kind).Places.IsUsable(NodePlace.LocalField) && Definition(kind).Places.IsUsable(NodePlace.Field),
                $"{kind} is shared by the World Field and Local Field graphs.");
        // #202: Collect Libera Particles is Local too (this effect's own sources only); the other collects stay World.
        foreach (var kind in new[] { "WorldFieldCollectFields", "WorldFieldCollectExternal", "WorldFieldCollectFluids",
                     "WorldFieldSceneDepth", "WorldFieldSimulation", "Delay", "CpuParticle" })
            Require(!Definition(kind).Places.IsUsable(NodePlace.LocalField), $"{kind} is not usable in a Local Field graph.");
        Require(Definition(GraphLayers.LocalFieldLayerKind).Places.Usable.SequenceEqual([NodePlace.Effect, NodePlace.Spawnable]),
            "The Local Field graph container sits in the Effect Graph root or a Spawnable Group.");
    }

    private static void LocalEditor()
    {
        var workspace = new GraphWorkspaceViewModel(new UndoRedoManager());
        var spawnable = workspace.CreateNode(GraphNodeKind.SpawnableGroup, 0, 200);
        Require(workspace.EnterLocalFieldGraph([]) && workspace.IsLocalFieldLayer && workspace.IsLayerFlow &&
                workspace.CurrentPlace == NodePlace.LocalField && workspace.CurrentLocalFieldScope?.IsRoot == true,
            "Edit Graph opens the root's Local Field graph in the card flow.");
        var menu = workspace.CreatableNodeKinds();
        Require(menu.Contains(new GraphNodeKind("WorldFieldProcedural")) && menu.Contains(new GraphNodeKind("WorldFieldPublishAttractor")) &&
                menu.Contains(new GraphNodeKind("WorldFieldCollectParticles")) && !menu.Contains(new GraphNodeKind("WorldFieldCollectFields")) &&
                menu.Contains(new GraphNodeKind("Add")) && !menu.Contains(new GraphNodeKind("Delay")) && !menu.Contains(new GraphNodeKind("CpuParticle")),
            "The Local Field menu offers the Local kinds, and the nodes that give numbers: " + string.Join(", ", menu.Select(kind => kind.Value)));
        var swirl = workspace.CreateNode(new GraphNodeKind("WorldFieldProcedural"), 0, 0);
        workspace.SetParameter(swirl, "fieldName", JsonSerializer.SerializeToElement("Swirl"));
        Require(GraphLayers.IsHidden(GraphLayers.LocalFieldKind) && workspace.History.CanUndo, "Adding the Local Field graph and its Field is undoable.");
        workspace.EnterScopeGraph([]);
        Require(workspace.Nodes.All(node => node.BaseDefinition.Kind != GraphLayers.LocalFieldKind),
            "The Effect Graph canvas never shows the Local Field graph container.");
        Require(workspace.NamedNodePresets().Any(preset => preset is { Kind: NamedNodePreset.Field, Name: "Swirl" }),
            "Add Node offers ◇ Swirl, the root's Local Field, to the root scope's readers.");
        var tree = workspace.LocalFieldScopeTree();
        Require(tree.Kinds.Select(GraphWorkspaceViewModel.FieldName).SequenceEqual(["Swirl"]) && workspace.LocalFieldProviderCount == 1,
            "The Local Field screen lists the root's Local Field graph.");
        // A Spawnable Group's own Local Field graph: its readers see it and the root's; the root does not see it.
        Require(workspace.EnterLocalFieldGraph([spawnable.Id]) && workspace.CurrentLocalFieldScope?.GroupId == spawnable.Id,
            "A Spawnable Group gets its own Local Field graph.");
        var boom = workspace.CreateNode(new GraphNodeKind("WorldFieldPublishAttractor"), 0, 0);
        workspace.SetParameter(boom, "fieldName", JsonSerializer.SerializeToElement("Boom"));
        workspace.EnterScopeGraph([spawnable.Id]);
        Require(workspace.VisibleLocalFieldNames().SequenceEqual(["Boom", "Swirl"]), "A child scope reads its own and its parent's Local Fields: " +
            string.Join(", ", workspace.VisibleLocalFieldNames()));
        workspace.EnterScopeGraph([]);
        Require(workspace.VisibleLocalFieldNames().SequenceEqual(["Swirl"]), "The root does not read a child's Local Fields.");
        Require(workspace.ReadableFieldNames(spawnable.Id).SequenceEqual(["Swirl"]), "A reader's names come from its own scope.");
        // MCP: libera_graph_enter "localField" opens the current scope's Local Field graph.
        workspace.EnterScopeGraph([spawnable.Id]);
        var enter = LiberaFxMcpTools.EnterGraph(new ActiveGraphProvider(workspace), "localField");
        Avalonia.Threading.Dispatcher.UIThread.RunJobs();
        Require(enter.GetAwaiter().GetResult().Contains("Boom", StringComparison.Ordinal) && workspace.CurrentLocalFieldScope?.GroupId == spawnable.Id,
            "MCP enters the Spawnable Group's Local Field graph.");
        workspace.EnterScopeGraph([]);
    }

    // Root: Local Field "Swirl" (Procedural) and a Leaf reading it; Child (Spawnable Group): Local "Boom" (Primitive) and a
    // Leaf reading Boom and Swirl; Other (sibling Spawnable Group): optionally a reader of Boom.
    private static GraphSnapshot ScopedDocument(string? otherReads = null, string? rootReads = null)
    {
        var builder = new GraphWorkspaceViewModel(new UndoRedoManager());
        var child = builder.CreateNode(GraphNodeKind.SpawnableGroup, 0, 200);
        child.Name = "Child";
        var other = builder.CreateNode(GraphNodeKind.SpawnableGroup, 300, 200);
        other.Name = "Other";
        var root = builder.CreateSnapshot();
        var swirl = Kind("WorldFieldProcedural", "Swirl", ("mode", 2d), ("radius", 4d), ("strength", 4d));
        var boom = Kind("WorldFieldPublishAttractor", "Boom", ("radius", 2d), ("strength", 3d));
        root = WithLocal(root, [], [swirl]);
        root = WithLocal(root, [child.Id], [boom]);
        root = root with { Nodes = [.. root.Nodes, ReaderSystem("Leaf", rootReads ?? "Swirl")] };
        root = AddTo(root, child.Id, ReaderSystem("ChildLeaf", "Boom"), ReaderSystem("ChildSwirl", "Swirl"));
        if (otherReads is not null) root = AddTo(root, other.Id, ReaderSystem("OtherLeaf", otherReads));
        return root;
    }

    private static GraphNodeSnapshot ReaderSystem(string name, string field) =>
        Reader(name, new GraphSnapshot([], []), field, ("force", "x"), ("force", "y"), ("influence", null), ("count", null)).Nodes.Single();

    private static GraphSnapshot WithLocal(GraphSnapshot root, IReadOnlyList<Guid> scope, GraphNodeSnapshot[] nodes,
        params GraphConnectionSnapshot[] wires)
    {
        if (scope.Count == 0)
        {
            root = GraphLayers.EnsureLocalField(root, out var container);
            return root with
            {
                Nodes = root.Nodes.Select(node => node.Id == container.Id ? node with { ChildGraph = new GraphSnapshot(nodes, wires) } : node).ToArray()
            };
        }
        return root with
        {
            Nodes = root.Nodes.Select(node => node.Id == scope[0] && node.ChildGraph is { } child
                ? node with { ChildGraph = WithLocal(child, scope.Skip(1).ToArray(), nodes, wires) } : node).ToArray()
        };
    }

    private static GraphSnapshot AddTo(GraphSnapshot root, Guid group, params GraphNodeSnapshot[] nodes) => root with
    {
        Nodes = root.Nodes.Select(node => node.Id == group && node.ChildGraph is { } child
            ? node with { ChildGraph = child with { Nodes = [.. child.Nodes, .. nodes] } } : node).ToArray()
    };

    private static void LocalTableAndPackage()
    {
        var document = ScopedDocument();
        GraphLayers.Validate(document);
        var table = WorldFieldTable.Extract(document);
        var swirl = table.Fields[table.Find("Swirl")];
        var boom = table.Fields[table.Find("Boom")];
        var child = document.Nodes.Single(node => node.Name == "Child");
        Require(swirl.IsLocal && swirl.LocalScope == Guid.Empty && boom.IsLocal && boom.LocalScope == child.Id && boom.PublishTags.Count == 0,
            "Local Field rows record their node and scope and publish nothing.");
        Require(!table.NeedsWorld, "A Local Primitive alone does not make every scope carry a CPU world.");
        var package = SpawnableGroupPackage.Compile(document);
        // The CPU package ends with the Local Field table: count, then (row, node id, depth) per Local Field.
        (int Row, byte Depth)[] Tail(byte[] payload)
        {
            var count = 2;
            var start = payload.Length - (4 + count * 21);
            Require(BitConverter.ToUInt32(payload, start) == count, "The CPU package ends with the Local Field table.");
            return Enumerable.Range(0, count).Select(index => ((int)BitConverter.ToUInt32(payload, start + 4 + index * 21),
                payload[start + 4 + index * 21 + 20])).ToArray();
        }
        var rootRows = Tail(package.CpuPrograms);
        var childRows = Tail(package.Templates.Single(template => template.ContainerId == child.Id).CpuPrograms);
        Require(rootRows.SequenceEqual([(table.Find("Swirl"), (byte)0), (table.Find("Boom"), WorldFieldTable.LocalHidden)]),
            "The root's package: Swirl is its own (depth 0), Boom (the child's) is hidden: " + string.Join(", ", rootRows));
        Require(childRows.SequenceEqual([(table.Find("Swirl"), (byte)1), (table.Find("Boom"), (byte)0)]),
            "The child's package: Swirl is one scope up, Boom is its own: " + string.Join(", ", childRows));

        // Rules: unique names across World and Local; no physics or lingering wind; no Collect nodes; Derived of its own scope.
        static void Fails(GraphSnapshot document, string expected)
        {
            try { SpawnableGroupPackage.Compile(document); }
            catch (InvalidDataException error) when (error.Message.Contains(expected, StringComparison.Ordinal)) { return; }
            throw new InvalidOperationException($"Expected a compile error containing '{expected}'.");
        }
        var world = GraphLayers.Ensure(ScopedDocument(), GraphLayer.Field, out var container);
        world = world with { Nodes = world.Nodes.Select(node => node.Id == container.Id
            ? node with { ChildGraph = new GraphSnapshot([Kind("WorldFieldProcedural", "Swirl")], []) } : node).ToArray() };
        Fails(world, "Two Field nodes are named 'Swirl'");
        Fails(WithLocal(ScopedDocument(), [], [Kind("WorldFieldPublishAttractor", "Swirl", ("physics", true))]), "turn off Physics");
        Fails(WithLocal(ScopedDocument(), [], [Kind("WorldFieldDerived", "Swirl", ("system", "ChildLeaf"))]), "which is not in Root");
        var collect = Kind("WorldFieldCollectFields", "Swirl");
        Fails(WithLocal(ScopedDocument(), [], [collect]), "is not usable in a Local Field graph");
    }

    private static void LocalScopeRule()
    {
        static void Rejects(GraphSnapshot document, string reader)
        {
            try { SpawnableGroupPackage.Compile(document); }
            catch (InvalidDataException error) when (error.Message.Contains($"'{reader}'", StringComparison.Ordinal) &&
                                                     error.Message.Contains("reads Local Field 'Boom' of Child", StringComparison.Ordinal)) { return; }
            throw new InvalidOperationException($"'{reader}' must not read the child's Local Field.");
        }
        Rejects(ScopedDocument(otherReads: "Boom"), "OtherLeaf");
        Rejects(ScopedDocument(rootReads: "Boom"), "Leaf");
        Require(SpawnableGroupPackage.Compile(ScopedDocument()).Templates.Count >= 2, "A child reads its own and its parent's Local Fields.");
    }

    // The same Fields as World Fields and as the root's Local Fields give a CPU reader the same values (natively).
    private static void LocalValues()
    {
        static GraphSnapshot ToLocal(GraphSnapshot document)
        {
            var world = GraphLayers.Find(document, GraphLayer.Field)!;
            var stripped = document with { Nodes = document.Nodes.Where(node => node.Id != world.Id).ToArray() };
            return WithLocal(stripped, [], [.. world.ChildGraph!.Nodes], [.. world.ChildGraph.Connections]);
        }
        var fields = WithKindFields(new GraphSnapshot([], []), 1);
        foreach (var name in new[] { "Kinds", "Bounds", "Masked", "Ball", "Line speed" })
        {
            var asWorld = Leaves(Reader("Leaf", fields, name, ("force", "x"), ("force", "y"), ("influence", null), ("count", null)), 3);
            var asLocal = Leaves(Reader("Leaf", ToLocal(fields), name, ("force", "x"), ("force", "y"), ("influence", null), ("count", null)), 3);
            Require(asWorld.One.SequenceEqual(asLocal.One) && asWorld.Two.SequenceEqual(asLocal.Two),
                $"Local '{name}' reads like the World Field: {string.Join(", ", asLocal.One)} vs {string.Join(", ", asWorld.One)}.");
            Require(asLocal.One.Any(value => value != 0), $"Local '{name}' pushes the reader.");
        }
        // Derived from the scope's own particles: the ribbon of the Leaf, read one frame late (the frame-start capture).
        var trail = WithLocal(new GraphSnapshot([], []), [], [Kind("WorldFieldDerived", "Trail", ("system", "Leaf"), ("radius", .5))]);
        var (one, two) = Leaves(Reader("Leaf", trail, "Trail", ("inside", null), ("distance", null), ("along", null), ("count", null)), 3);
        Require(one[0] == 1 && two[0] == 1 && Math.Abs(two[2] - 1) < 1e-6, $"A Local Derived Field follows the scope's own ribbon: {string.Join(", ", one)}");
        var workspace = new GraphWorkspaceViewModel(new UndoRedoManager());
        workspace.InitializeFromSnapshot(Reader("Leaf", trail, "Trail", ("inside", null), ("distance", null), ("along", null), ("count", null)));
        var leaf = workspace.CreateSnapshot().Nodes.Single(node => node.Name == "Leaf");
        var update = leaf.ChildGraph!.Nodes.First(node => node.ChildGraph?.Nodes.Any(item => item.Kind == GraphWorkspaceViewModel.WorldFieldReadKind) == true);
        workspace.EnterScopeGraph([leaf.Id, update.Id]);
        var read = workspace.Nodes.Single(node => node.BaseDefinition.Kind == GraphWorkspaceViewModel.WorldFieldReadKind);
        Require(read.IsFieldCollect && read.FieldReadbackSummary.Contains('1'), "The reader shows its Local Field lag: " + read.FieldReadbackSummary);
    }

    // A GPU particle reads a Local Field with the worldField op: the row is flagged for the GPU pack (WorldField.lsl).
    private static void LocalGpu()
    {
        var spawn = GpuDsl.Compile("@Position = float3(0, 0, 0); @Lifetime = 100;", "spawn", KernelStage.Spawn);
        var update = GpuDsl.Compile("@Velocity = worldField(\"Swirl:force\", @Position);", "update", KernelStage.Update);
        var state = new GpuEditorState();
        state = state with
        {
            ResourceAssetPaths = state.Program.Resources.ToDictionary(r => r.Id, _ => "builtin:white"),
            Program = state.Program with { Capacity = 4, InitialBurst = 1, SpawnRate = 0, Kernels = [spawn, update] }
        };
        var definition = Definition("GpuParticle");
        var id = Guid.NewGuid();
        var gpu = RenderGraphSchema.WithDefault(new GraphNodeSnapshot(id, definition.Kind, "GpuSwirl", 0, 0, definition.PortType, definition.PortCategory,
            Parameters: [new(GpuParticleEditorService.ParameterId, "gpuState", JsonSerializer.SerializeToElement(state, GpuParticleEditorService.Json))],
            ChildGraph: new GraphSnapshot([ParticleEmission.Create(id, 0, 1)], [])));
        var document = ScopedDocument();
        document = document with { Nodes = [.. document.Nodes, gpu] };
        var table = WorldFieldTable.Extract(document);
        var (bound, gpuTable) = GpuWorldFieldBinding.Bind(document, table);
        Require(gpuTable.Fields[gpuTable.Find("Swirl")].Gpu && gpuTable.UsesGpu && !ReferenceEquals(bound, document),
            "A GPU particle reading a Local Field flags its row, so the CPU world packs it for WorldField.lsl.");
        Require(SpawnableGroupPackage.Compile(document).CpuPrograms.Length > 0, "The effect with a GPU Local Field reader compiles.");
        var sibling = ScopedDocument();
        var inChild = AddTo(sibling, sibling.Nodes.Single(node => node.Name == "Other").Id, gpu with
        {
            Parameters = [new(GpuParticleEditorService.ParameterId, "gpuState", JsonSerializer.SerializeToElement(state with
            {
                Program = state.Program with { Kernels = [spawn, GpuDsl.Compile("@Velocity = worldField(\"Boom:force\", @Position);", "update", KernelStage.Update)] }
            }, GpuParticleEditorService.Json))]
        });
        try
        {
            SpawnableGroupPackage.Compile(inChild);
            throw new InvalidOperationException("A GPU particle of a sibling scope must not read the child's Local Field.");
        }
        catch (InvalidDataException error) when (error.Message.Contains("reads Local Field 'Boom'", StringComparison.Ordinal)) { }
    }
}
