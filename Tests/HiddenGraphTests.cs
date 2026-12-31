using System.Text.Json;
using Avalonia;
using Avalonia.Controls;
using Avalonia.VisualTree;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Project;
using LiberaFx.Services.Settings;
using LiberaFx.Services.Sprite;
using LiberaFx.ViewModels.Graph;
using LiberaFx.ViewModels.Main;
using LiberaFx.Views.Graph;

/// <summary>#603/#604: no canvas shows a scope's Field, Topology and Attribute graphs or a particle's Connect cards. An edit of the canvas
/// keeps them, a faulty edit that would lose one while its owner stays is refused, and meant removals still work.</summary>
internal static class HiddenGraphTests
{
    public static void Run()
    {
        EditsKeepThem();
        BakesKeepThem();
        WhatIsRemovedStaysRemoved();
        DragIntoAGroup();
        FaultyEditIsRefused();
        ChangeElsewhereIsRefused();
        FaultyOrdinaryEditIsRefused();
        FormulasAreNotRefused();
        MeantRemovalsWork();
        UndoAndRedoAreNotChecked();
        HiddenGraphWorkTests.Run();
        Console.WriteLine("Hidden graphs: kept by edits, bakes and a drag, refused when lost on fault, and gone when meant.");
    }

    private static readonly GraphLayer[] Layers = [GraphLayer.Field, GraphLayer.Topology, GraphLayer.Attribute];

    /// <summary>All five graphs of the root with a node each, and a particle with a Topology and a Constraint card.</summary>
    private static Guid Fill(GraphWorkspaceViewModel graph)
    {
        foreach (var (layer, kind) in Layers.Zip(["WorldFieldProcedural", "TopologySource", "PointSetOutput"]))
        {
            Require(graph.EnterLayer(layer), $"{layer} opens.");
            graph.CreateNode(new GraphNodeKind(kind));
        }
        Require(graph.EnterLocalFieldGraph([]), "The Local Field graph opens.");
        graph.CreateNode(new GraphNodeKind("WorldFieldProcedural"));
        Require(graph.EnterLocalTopologyGraph([]), "The Local Topology graph opens.");
        graph.CreateNode(new GraphNodeKind("TopologySource"));
        graph.EnterLayer(GraphLayer.Effect);
        var particle = graph.CreateNode(new GraphNodeKind("CpuParticle")).Id;
        graph.AddConnectCard([], particle, GraphLayers.ParticleTopologyKind);
        graph.AddConnectCard([], particle, GraphLayers.ParticleConstraintKind);
        Require(Hidden(graph).Count == 5 + 3, "Five graphs of the root, the Connect of the particle and its two cards: " + string.Join(", ", Hidden(graph)));
        return particle;
    }

    /// <summary>Each hidden graph of the document with the nodes in it.</summary>
    private static List<string> Hidden(GraphWorkspaceViewModel graph)
    {
        var found = new List<string>();
        void Read(GraphSnapshot level)
        {
            foreach (var node in level.Nodes)
            {
                if (GraphLayers.IsHidden(node.Kind)) found.Add($"{node.Kind.Value} {node.Id}: {string.Join(" ", (node.ChildGraph?.Nodes ?? []).Select(item => item.Id).Order())}");
                if (node.ChildGraph is { } child) Read(child);
            }
        }
        Read(graph.CreateSnapshot());
        found.Sort(StringComparer.Ordinal);
        return found;
    }

    private static void Same(List<string> before, GraphWorkspaceViewModel graph, string edit)
    {
        var lost = before.Except(Hidden(graph)).ToArray();
        var added = Hidden(graph).Except(before).ToArray();
        Require(lost.Length == 0 && added.Length == 0, $"{edit}: lost {string.Join(", ", lost)}; new {string.Join(", ", added)}");
    }

    private static void Plan(GraphWorkspaceViewModel graph, string name = "Planned") => Plan(graph, GraphNodeKind.Float, name, "value", 3);
    private static void PlanInParticle(GraphWorkspaceViewModel graph) => Plan(graph, new GraphNodeKind("CpuParticleRibbonRenderer"), "Trail", "width", .7);
    private static void Plan(GraphWorkspaceViewModel graph, GraphNodeKind kind, string name, string parameter, double value) =>
        graph.ApplyPlan(new([new("node", kind, name, 0, 0) { Values = new Dictionary<string, JsonElement> { [parameter] = JsonSerializer.SerializeToElement(value) } }], [], GraphLayoutMode.Flow));

    // An edit, its Undo and its Redo keep every hidden graph.
    private static void Keeps(GraphWorkspaceViewModel graph, string name, Action edit)
    {
        var before = Hidden(graph);
        edit();
        Same(before, graph, name);
        Require(graph.History.Undo(), $"{name} is an edit.");
        Same(before, graph, "Undo of " + name);
        Require(graph.History.Redo(), $"{name} can be done again.");
        Same(before, graph, "Redo of " + name);
    }

    private static void EditsKeepThem()
    {
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        var particle = Fill(graph);
        var group = graph.CreateNode(GraphNodeKind.GraphGroup).Id;
        Keeps(graph, "A plan with values at the root", () => Plan(graph));
        var number = graph.CreateNode(GraphNodeKind.Float).Id;
        Keeps(graph, "Moving a node into a group", () => Require(graph.MoveNodesIntoGraph([graph.GetNode(number)], graph.GetNode(group)), "The node moves."));
        Require(graph.EnterGraph(graph.GetNode(particle)), "The particle opens.");
        Keeps(graph, "A plan with values in the particle", () => PlanInParticle(graph));
    }

    private static void BakesKeepThem()
    {
        // A bake plays the whole effect: these hidden graphs compile as they are.
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        Require(graph.EnterLocalTopologyGraph([]) && graph.EnterLayer(GraphLayer.Attribute) && graph.EnterLayer(GraphLayer.Effect), "The hidden graphs open.");
        graph.AddConnectCard([], graph.CreateNode(new GraphNodeKind("CpuParticle")).Id, GraphLayers.ParticleTopologyKind);
        void Set(GraphNodeViewModel node, params (string Id, object Value)[] values)
        {
            foreach (var (id, value) in values) graph.SetParameter(node, id, JsonSerializer.SerializeToElement(value));
        }
        void Bake(string name, Func<Task> bake) => Keeps(graph, name, () => GodotPackagePreviewTests.RunWithDispatcher(bake()));
        graph.EnterLayer(GraphLayer.Field);
        var push = graph.CreateNode(new GraphNodeKind("WorldFieldProcedural"));
        Set(push, ("fieldName", "Push"), ("mode", 1), ("offset", new[] { -100d, 0, 0 }), ("end", new[] { .001, 0, 0 }), ("strength", 4d));
        var air = graph.CreateNode(new GraphNodeKind("WorldFieldSimulation"));
        Set(air, ("fieldName", "Air"), ("extent", new[] { 4d, 2, 2 }), ("bakeSeconds", 1d));
        Require(graph.TryConnectNodes(push, air, out var error, "source"), "The push drives the air: " + error);
        var id = air.Id;
        Bake("Baking a Field", () => graph.BakeFieldAsync(graph.GetNode(id)));
        Require(graph.GetNode(id).Parameters!.Any(item => item.Id == "bakedData" && item.Value.GetString() is { Length: > 0 }), "The Field is baked.");
        Keeps(graph, "Clearing a bake", () => graph.ClearFieldBake(graph.GetNode(id)));
        graph.EnterLocalFieldGraph([]);
        var map = graph.CreateNode(LiberaFx.Models.Graph.FlowMapFieldSchema.Kind);
        Set(map, ("bakeField", "Push"), ("bakeResolution", 8));
        id = map.Id;
        var folder = Path.Combine(Environment.GetEnvironmentVariable("LIBERAFX_DATA_ROOT")!, "hidden-graphs-" + Guid.NewGuid().ToString("N"));
        Bake("Baking a Flow Map", () => graph.BakeFlowMapAsync(graph.GetNode(id), folder));
        Require(Directory.GetFiles(folder, "*.png").Length == 1, "The Flow Map is baked.");
    }

    // The other direction: keeping what the canvas does not show must not bring back what somebody took away.
    private static void WhatIsRemovedStaysRemoved()
    {
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        var particle = Fill(graph);
        var all = Hidden(graph);
        var card = ParticleConnect.Topologies(graph.ParticleAt([], particle)!).Single().Id;
        graph.RemoveConnectCard([], particle, card);
        var fewer = Hidden(graph);
        Require(fewer.Count < all.Count && fewer.All(line => !line.Contains($" {card}:", StringComparison.Ordinal)), "The Topology card is gone.");
        Keeps(graph, "A plan after a card was removed", () => Plan(graph));
        Require(graph.History.Undo() && graph.History.Undo(), "Undo the plan and the removal.");
        Same(all, graph, "Undo of the removal");
        Require(graph.History.Redo(), "Redo the removal.");
        Same(fewer, graph, "Redo of the removal");
        Require(graph.History.Redo(), "Redo the plan.");
        Same(fewer, graph, "Redo of the plan after the removal");
        Require(graph.EnterGraph(graph.GetNode(particle)), "The particle opens.");
        Keeps(graph, "A plan in the particle after its card was removed", () => PlanInParticle(graph));
        graph.EnterLayer(GraphLayer.Effect);

        // A particle takes its Connect with it; a node that is deleted in a hidden graph stays deleted.
        graph.DeleteNode(graph.GetNode(particle));
        var rootOnly = Hidden(graph);
        Require(rootOnly.Count == 5, "Only the graphs of the root are left.");
        Keeps(graph, "A plan after the particle was deleted", () => Plan(graph, "Later"));
        graph.EnterLayer(GraphLayer.Topology);
        graph.DeleteNode(graph.Nodes.Single());
        graph.EnterLayer(GraphLayer.Effect);
        var emptied = Hidden(graph);
        Require(!emptied.SequenceEqual(rootOnly), "The World Topology graph is empty.");
        Keeps(graph, "A plan after a hidden graph was emptied", () => Plan(graph, "Last"));

        // Undo of the edit that made a hidden graph takes it away; the next edit does not bring it back.
        var fresh = new GraphWorkspaceViewModel(new UndoRedoManager());
        fresh.EnterLayer(GraphLayer.Effect);
        fresh.EnterLocalTopologyGraph([]);
        Require(Hidden(fresh).Any(line => line.StartsWith(GraphLayers.LocalTopologyKind.Value, StringComparison.Ordinal)), "The Local Topology graph is there.");
        Require(fresh.History.Undo(), "Making it is an edit.");
        fresh.EnterLayer(GraphLayer.Effect);
        var without = Hidden(fresh);
        Require(without.All(line => !line.StartsWith(GraphLayers.LocalTopologyKind.Value, StringComparison.Ordinal)), "Undo takes the Local Topology graph away.");
        Keeps(fresh, "A plan after the Local Topology graph was undone", () => Plan(fresh));
    }

    // The way of the editor: a node dropped on a group at the effect root.
    private static void DragIntoAGroup()
    {
        var main = new MainViewModel();
        var graph = main.ActiveDocument!.Workspace;
        Fill(graph);
        graph.DeleteNodes(graph.Nodes.ToArray());
        var particle = graph.CreateNode(new GraphNodeKind("CpuParticle"), 700, 400).Id;
        graph.AddConnectCard([], particle, GraphLayers.ParticleTopologyKind);
        var group = graph.CreateNode(GraphNodeKind.GraphGroup, 60, 60).Id;
        var number = graph.CreateNode(GraphNodeKind.Float, 420, 80).Id;
        var editor = new GraphEditorView { DataContext = graph };
        var window = new Window { Title = "LIBERA FX isolated hidden graph verification", Width = 1200, Height = 850, Content = editor };
        try
        {
            window.Show();
            InlineGroupInterfaceTests.Pump(window);
            GraphNodeView View(Guid id) => editor.GetVisualDescendants().OfType<GraphNodeView>().Single(view => view.DataContext is GraphNodeViewModel node && node.Id == id);
            Point Middle(Control control) => control.TranslatePoint(new(control.Bounds.Width / 2, control.Bounds.Height / 2), window)!.Value;
            var before = Hidden(graph);
            var start = new Point(Math.Min(90, View(number).Bounds.Width / 2), 16);
            InlineGroupInterfaceTests.Drag(View(number), window, start, Middle(View(group)) - View(number).TranslatePoint(start, window)!.Value);
            Require(graph.Nodes.All(node => node.Id != number) && graph.GetNode(group).ChildGraph!.Nodes.Any(node => node.Id == number), "The node was dropped into the group.");
            Same(before, graph, "Dragging a node into a group");
            Require(graph.History.Undo() && graph.Nodes.Any(node => node.Id == number), "The drag is one edit.");
            Same(before, graph, "Undo of the drag");
        }
        finally
        {
            window.Close();
            main.DisposeStorageFiles();
        }
    }

    private static GraphSnapshot RemoveNodeById(GraphSnapshot snapshot, Guid id) => snapshot with
    {
        Nodes = snapshot.Nodes
            .Where(node => node.Id != id)
            .Select(node => node.ChildGraph is { } child ? node with { ChildGraph = RemoveNodeById(child, id) } : node)
            .ToArray(),
        Connections = snapshot.Connections
            .Where(edge => edge.SourceNodeId != id && edge.TargetNodeId != id)
            .ToArray()
    };

    private static void FaultyEditIsRefused()
    {
        var localization = LocalizationService.Shared;
        var originalLanguage = localization.SelectedLanguage;
        try
        {
            foreach (var (languageId, expectedText) in new[] { ("en", "would be lost"), ("ja", "が失われるため") })
            {
                localization.SelectedLanguage = localization.Languages.Single(item => item.Id == languageId);
                var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
                var particleId = Fill(graph);
                Require(graph.UsePreviewMotionGraph(), "Motion graph is created.");
                var spawnableId = graph.CreateNode(GraphNodeKind.SpawnableGroup).Id;
                Require(graph.EnterLocalFieldGraph([spawnableId]), "Spawnable Local Field opens.");
                Require(graph.EnterLocalTopologyGraph([spawnableId]), "Spawnable Local Topology opens.");
                graph.EnterLayer(GraphLayer.Effect);

                var floatNode = graph.CreateNode(GraphNodeKind.Float);
                var addNode = graph.CreateNode(GraphNodeKind.Add);
                Require(graph.TryConnectNodes(floatNode, addNode, out _), "Nodes connect.");
                var wire = graph.Connections.Single(edge => edge.Source == floatNode && edge.Target == addNode);
                graph.SetSelection([floatNode], [wire]);

                var before = graph.CreateSnapshot();
                var spawnable = before.Nodes.Single(node => node.Id == spawnableId);
                var particle = graph.ParticleAt([], particleId)!;
                var connectStage = ParticleConnect.Stage(particle)!;
                var topoCard = ParticleConnect.Topologies(particle).Single();
                var constraintCard = ParticleConnect.Constraints(particle).Single();
                var motionLabel = localization.Get("Layers.PreviewMotion");

                var targets = new (Guid Id, string ExpectedName)[]
                {
                    (GraphLayers.Find(before, GraphLayer.Field)!.Id, "World Field"),
                    (GraphLayers.Find(before, GraphLayer.Topology)!.Id, "World Topology"),
                    (GraphLayers.Find(before, GraphLayer.Attribute)!.Id, "Attribute Graph"),
                    (GraphLayers.LocalField(before)!.Id, "Local Field"),
                    (GraphLayers.LocalTopology(before)!.Id, "Local Topology"),
                    (PreviewMotionGraph.Find(before)!.Id, motionLabel),
                    (GraphLayers.LocalField(spawnable.ChildGraph!)!.Id, "Local Field"),
                    (GraphLayers.LocalTopology(spawnable.ChildGraph!)!.Id, "Local Topology"),
                    (connectStage.Id, "Connect"),
                    (topoCard.Id, "Topology Graph"),
                    (constraintCard.Id, "Constraint")
                };

                var historyBeforeId = graph.History.CurrentNodeId;
                var historyCount = graph.History.GetItems().Count;
                var canUndo = graph.History.CanUndo;
                var canRedo = graph.History.CanRedo;
                var nodeCount = graph.Nodes.Count;
                var wireCount = graph.Connections.Count;

                foreach (var (id, expectedName) in targets)
                {
                    var faulty = RemoveNodeById(before, id);
                    InvalidOperationException? thrown = null;
                    try
                    {
                        graph.ExecuteEdit(new ReplaceGraphSnapshotCommand(graph, before, faulty, "Faulty edit"));
                    }
                    catch (InvalidOperationException ex)
                    {
                        thrown = ex;
                    }
                    Require(thrown is not null, $"Removing {expectedName} ({languageId}) should be refused.");
                    Require(thrown!.Message.Contains(expectedName, StringComparison.Ordinal) &&
                        thrown.Message.Contains(expectedText, StringComparison.Ordinal),
                        $"Unexpected message ({languageId}) for {expectedName}: {thrown.Message}");
                    Require(graph.ConnectionStatus == thrown.Message,
                        $"Status bar should show refused message ({languageId}): '{graph.ConnectionStatus}' vs '{thrown.Message}'");
                    Require(GraphSnapshot.ContentEquals(before, graph.CreateSnapshot()),
                        $"Document changed after refused removal of {expectedName}.");
                    Require(graph.Nodes.Count == nodeCount && graph.Connections.Count == wireCount,
                        "Visible graph items changed after refusal.");
                    Require(graph.SelectedNodes.Select(node => node.Id).SequenceEqual([floatNode.Id]) &&
                        graph.SelectedConnections.SequenceEqual([wire]),
                        $"Selection changed after refused removal of {expectedName}.");
                    Require(graph.History.CurrentNodeId == historyBeforeId &&
                        graph.History.GetItems().Count == historyCount &&
                        graph.History.CanUndo == canUndo &&
                        graph.History.CanRedo == canRedo,
                        $"History changed after refused removal of {expectedName}.");
                }

                // Direct History.Execute also refuses without mutating document or adding history.
                InvalidOperationException? directThrown = null;
                var faultyRoot = RemoveNodeById(before, GraphLayers.Find(before, GraphLayer.Field)!.Id);
                try { graph.History.Execute(new ReplaceGraphSnapshotCommand(graph, before, faultyRoot, "Direct faulty")); }
                catch (InvalidOperationException ex) { directThrown = ex; }
                Require(directThrown is not null && graph.History.CurrentNodeId == historyBeforeId &&
                    GraphSnapshot.ContentEquals(before, graph.CreateSnapshot()),
                    "Direct ReplaceGraphSnapshotCommand execution also refuses without mutating history.");

                // Deleting the owner along with its hidden containers succeeds.
                var dropParticle = RemoveNodeById(before, particleId);
                graph.ExecuteEdit(new ReplaceGraphSnapshotCommand(graph, before, dropParticle, "Delete particle owner"));
                Require(graph.History.Undo(), "Valid owner deletion can be undone.");
                var dropSpawnable = RemoveNodeById(before, spawnableId);
                graph.ExecuteEdit(new ReplaceGraphSnapshotCommand(graph, before, dropSpawnable, "Delete spawnable owner"));
            }
        }
        finally
        {
            localization.SelectedLanguage = originalLanguage;
        }
    }

    /// <summary>#604, second step: an edit of one canvas does not change what is inside a hidden graph elsewhere.</summary>
    private static void ChangeElsewhereIsRefused()
    {
        var localization = LocalizationService.Shared;
        var language = localization.SelectedLanguage;
        try
        {
            foreach (var (id, text) in new[] { ("en", "would change"), ("ja", "この画面にない") })
            {
                localization.SelectedLanguage = localization.Languages.Single(item => item.Id == id);
                var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
                var particle = Fill(graph);
                var group = graph.CreateNode(GraphNodeKind.SpawnableGroup).Id;
                Require(graph.EnterLocalFieldGraph([group]), "The group's Local Field opens.");
                graph.EnterLayer(GraphLayer.Effect);
                var before = graph.CreateSnapshot();
                var field = GraphLayers.Find(before, GraphLayer.Field)!.Id;
                var inGroup = GraphLayers.LocalField(before.Nodes.Single(node => node.Id == group).ChildGraph!)!.Id;
                var card = ParticleConnect.Topologies(graph.ParticleAt([], particle)!).Single().Id;
                // canvas, hidden graph that changes, whether that is refused, its name
                foreach (var (canvas, hidden, refused, name) in new (Guid[], Guid, bool, string)[]
                {
                    ([], field, true, "World Field"), ([field], field, false, ""), ([particle], field, true, "World Field"),
                    ([particle], card, true, "Connect"), ([group], card, true, "Connect"), ([group], inGroup, true, "Local Field"),
                    ([group, inGroup], inGroup, false, ""), ([field], inGroup, true, "Local Field"),
                    ([], card, false, ""), ([], inGroup, false, "") // the graphs of a node that the canvas shows are its own
                })
                {
                    var after = ChangeInside(before, hidden);
                    var steps = graph.History.GetItems().Count;
                    InvalidOperationException? thrown = null;
                    try { graph.ExecuteEdit(new ReplaceGraphSnapshotCommand(graph, before, after, "Edit") { Canvas = canvas }); }
                    catch (InvalidOperationException ex) { thrown = ex; }
                    Require(thrown is not null == refused, $"A canvas {canvas.Length} deep, a change in {name} ({hidden}): {thrown?.Message ?? "it went through"}");
                    if (refused)
                        Require(thrown!.Message.Contains(text, StringComparison.Ordinal) && thrown.Message.Contains(name, StringComparison.Ordinal) &&
                            graph.ConnectionStatus == thrown.Message && graph.History.GetItems().Count == steps, "The refusal names the graph: " + thrown.Message);
                    else Require(graph.History.Undo(), "An edit of its own graph is one step.");
                    Require(GraphSnapshot.ContentEquals(before, graph.CreateSnapshot()), "The document is as it was.");
                }
                // Without a canvas an edit is meant for the whole document, as a rename that its readers follow.
                graph.ExecuteEdit(new ReplaceGraphSnapshotCommand(graph, before, ChangeInside(before, field), "Rename"));
                Require(graph.History.Undo(), "Undo of an edit of the whole document.");
            }
        }
        finally { localization.SelectedLanguage = language; }
    }

    // An edit of the canvas itself, as a card that gets another inside: no command of the whole document, the same check.
    private sealed class SetInside(GraphNodeViewModel node, GraphSnapshot? before, GraphSnapshot after) : IUndoableCommand
    {
        public string Description => "Faulty inside";
        public void Execute() => node.SetChildGraphValue(after);
        public void Undo() => node.SetChildGraphValue(before);
    }

    private static void FaultyOrdinaryEditIsRefused()
    {
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        var id = Fill(graph);
        var particle = graph.GetNode(id);
        var inside = particle.ChildGraph!;
        var (before, steps) = (graph.CreateSnapshot(), graph.History.GetItems().Count);
        InvalidOperationException? thrown = null;
        try { graph.ExecuteEdit(new SetInside(particle, inside, RemoveNodeById(inside, ParticleConnect.Stage(graph.ParticleAt([], id)!)!.Id))); }
        catch (InvalidOperationException error) { thrown = error; }
        Require(thrown is not null && thrown.Message.Contains("Connect", StringComparison.Ordinal), "An ordinary edit that loses the Connect is refused: " + thrown?.Message);
        Require(GraphSnapshot.ContentEquals(before, graph.CreateSnapshot()) && graph.History.GetItems().Count == steps && graph.ConnectionStatus == thrown!.Message,
            "After the refusal the document, the canvas and the history are as before, and the status line says why: " + graph.ConnectionStatus);
        Require(graph.GetNode(id).ChildGraph!.Nodes.Any(node => node.Kind == GraphLayers.ParticleConnectKind), "The card has its Connect again.");
        graph.ExecuteEdit(new SetInside(graph.GetNode(id), inside, ChangeInside(inside, ParticleConnect.Topologies(graph.ParticleAt([], id)!).Single().Id)));
        Require(graph.History.Undo(), "A card on the canvas may change its own hidden graphs.");
    }

    private static GraphSnapshot ChangeInside(GraphSnapshot graph, Guid id) => graph with
    {
        Nodes = [.. graph.Nodes.Select(node => node.ChildGraph is not { } child ? node
            : node with { ChildGraph = node.Id == id ? child with { AutoDestroyWhenIdle = !child.AutoDestroyWhenIdle, Nodes = [.. child.Nodes.Select(item => item with { X = item.X + 1 })] }
                : ChangeInside(child, id) })]
    };

    private static void MeantRemovalsWork()
    {
        var folder = Path.Combine(AppDataDirectory.Root, "hidden-meant-" + Guid.NewGuid().ToString("N")[..8]);
        Directory.CreateDirectory(folder);
        try
        {
            // 1. RemoveConnectCard: partial card removal, then last card removal (also drops ParticleConnectLayer).
            var connectGraph = new GraphWorkspaceViewModel(new UndoRedoManager());
            var particleId = Fill(connectGraph);
            var topoId = ParticleConnect.Topologies(connectGraph.ParticleAt([], particleId)!).Single().Id;
            var constraintId = ParticleConnect.Constraints(connectGraph.ParticleAt([], particleId)!).Single().Id;
            connectGraph.RemoveConnectCard([], particleId, constraintId);
            Require(ParticleConnect.Cards(connectGraph.ParticleAt([], particleId)!).Count == 1, "Constraint card removed.");
            connectGraph.RemoveConnectCard([], particleId, topoId);
            var afterConnectRemoved = connectGraph.ParticleAt([], particleId)!;
            Require(ParticleConnect.Stage(afterConnectRemoved) is null && ParticleConnect.Cards(afterConnectRemoved).Count == 0,
                "Removing last Connect card removes ParticleConnectLayer while particle remains.");

            // 2. MakeEffectUnique: extracts shape cards from Effect node's AttributeLayer and removes that AttributeLayer.
            var shapeChild = new GraphWorkspaceViewModel(new UndoRedoManager());
            shapeChild.EnterLayer(GraphLayer.Attribute);
            var shapeBefore = shapeChild.CreateSnapshot();
            var orb = ShapeCards.Create("Sphere", "Orb");
            var shapeAttr = GraphLayers.Find(shapeBefore, GraphLayer.Attribute)!;
            var shapeDoc = shapeBefore with
            {
                Nodes = shapeBefore.Nodes.Select(node => node.Id == shapeAttr.Id
                    ? node with { ChildGraph = node.ChildGraph! with { Nodes = [orb] } }
                    : node).ToArray()
            };
            shapeChild.RestoreSnapshotForCommand(shapeDoc);
            var shapePath = Path.Combine(folder, "shape-effect.lfxproj");
            using (var stream = File.Create(shapePath))
                new ProjectFileService().SaveAsync(stream, shapeChild).GetAwaiter().GetResult();

            var hostUnique = new GraphWorkspaceViewModel(new UndoRedoManager());
            Fill(hostUnique);
            var effectNode = hostUnique.AddEffectNode(shapePath, 100, 100);
            Require(GraphLayers.Find(effectNode.ChildGraph!, GraphLayer.Attribute) is not null,
                "Expanded Effect node carries its AttributeLayer.");
            hostUnique.MakeEffectUnique(effectNode.Id);
            var uniqueNode = hostUnique.GetNode(effectNode.Id);
            Require(!uniqueNode.IsEffectNode &&
                GraphLayers.Find(uniqueNode.ChildGraph!, GraphLayer.Attribute) is null &&
                GraphLayers.Find(hostUnique.CreateSnapshot(), GraphLayer.Attribute)!.ChildGraph!.Nodes.Any(node => ShapeCards.Name(node) == "Orb"),
                "MakeEffectUnique moves shapes and removes Effect node AttributeLayer on purpose.");

            // 3. RefreshEffectNodes: child effect file removes a hidden container or goes missing (stripped to interface).
            var childFx = new GraphWorkspaceViewModel(new UndoRedoManager());
            childFx.EnterLocalFieldGraph([]);
            childFx.EnterLayer(GraphLayer.Effect);
            var childParticleId = childFx.CreateNode(new GraphNodeKind("CpuParticle")).Id;
            var childTopoId = childFx.AddConnectCard([], childParticleId, GraphLayers.ParticleTopologyKind);
            var childFxPath = Path.Combine(folder, "connect-child.lfxproj");
            using (var stream = File.Create(childFxPath))
                new ProjectFileService().SaveAsync(stream, childFx).GetAwaiter().GetResult();

            var hostRefresh = new GraphWorkspaceViewModel(new UndoRedoManager());
            Fill(hostRefresh);
            var placedEffect = hostRefresh.AddEffectNode(childFxPath, 100, 100);
            childFx.RemoveConnectCard([], childParticleId, childTopoId);
            using (var stream = File.Create(childFxPath))
                new ProjectFileService().SaveAsync(stream, childFx).GetAwaiter().GetResult();
            hostRefresh.RefreshEffectNodes();
            var refreshed = hostRefresh.CreateSnapshot();
            Require(GraphLayers.Find(refreshed, GraphLayer.Field) is not null &&
                refreshed.Nodes.Single(node => node.Id == placedEffect.Id).ChildGraph!.Nodes.All(node => node.Kind != GraphLayers.ParticleConnectKind),
                "RefreshEffectNodes allows hidden container removal inside refreshed Effect nodes.");

            File.Delete(childFxPath);
            hostRefresh.RefreshEffectNodes();
            var missingRefreshed = hostRefresh.CreateSnapshot();
            Require(GraphLayers.Find(missingRefreshed, GraphLayer.Field) is not null &&
                EffectNodeSchema.Read(missingRefreshed.Nodes.Single(node => node.Id == placedEffect.Id))?.IsExpanded == false,
                "RefreshEffectNodes allows stripping Effect node hidden containers when file is missing.");

            // 4. CommitGroupUpdates: updated linked group clones nodes (new GUIDs for hidden containers inside it).
            var profilesPath = Path.Combine(folder, "profiles.json");
            var libraryDir = Path.Combine(folder, "groups");
            var profiles = new TeamProfilesService(profilesPath);
            Require(profiles.Save(null, "Team Hidden", libraryDir), profiles.Status);
            var groupSource = new GraphWorkspaceViewModel(new UndoRedoManager());
            var groupParticle = groupSource.CreateNode(new GraphNodeKind("CpuParticle")).Id;
            groupSource.AddConnectCard([], groupParticle, GraphLayers.ParticleTopologyKind);
            var library = new GroupAssetLibrary(libraryDir);
            var rev1 = library.Create("Particle Group", groupSource.CreateSnapshot());

            using var catalog = new GroupAssetCatalog(profiles);
            var hostGroup = new GraphWorkspaceViewModel(new UndoRedoManager(), catalog);
            Fill(hostGroup);
            var placedGroup = hostGroup.CreateGroupAssetNode(rev1.Id, 40, 40);
            groupSource.CreateNode(GraphNodeKind.Float);
            var rev2 = library.Save(rev1.Id, rev1.Revision, rev1.Name, groupSource.CreateSnapshot());
            catalog.Refresh();
            var candidates = hostGroup.FindGroupUpdates();
            Require(candidates.Count == 1 && !candidates[0].HasLocalChanges && rev2.Revision == 2,
                "Group update candidate ready.");
            Require(hostGroup.ApplyGroupUpdates(candidates) == 1 &&
                hostGroup.GetNode(placedGroup.Id).GroupAsset?.Revision == 2 &&
                GraphLayers.Find(hostGroup.CreateSnapshot(), GraphLayer.Field) is not null,
                "CommitGroupUpdates replaces cloned group hidden containers with new ids while keeping document layers.");

            // 5. Converted ExecuteEdit callers work normally.
            hostGroup.AddSortGroup(null);
            Require(hostGroup.SetTargetEngine("Unreal", false), "SetTargetEngine executes via ExecuteEdit.");
            var spriteParticleId = hostGroup.CreateNode(new GraphNodeKind("CpuParticle")).Id;
            Require(hostGroup.EnterGraph(hostGroup.GetNode(spriteParticleId)), "Sprite particle opens.");
            var spriteDraw = hostGroup.Nodes.First(node => node.BaseDefinition.Kind.Value == "CpuParticleSpriteDraw");
            hostGroup.SetParameter(spriteDraw, "spriteData", JsonSerializer.SerializeToElement(SharedLibraryTests.Sequence(2, 12)));
            hostGroup.EnterLayer(GraphLayer.Effect);
            var spriteStore = SpriteAnimationLibrary.Store(libraryDir);
            var spriteAsset = ParticleSpriteAuthoring.SaveAsLibrary(hostGroup, hostGroup.GetNode(spriteParticleId), spriteStore, "Spark");
            ParticleSpriteAuthoring.MakeLocal(hostGroup, hostGroup.GetNode(spriteParticleId));
            ParticleSpriteAuthoring.UseLibrary(hostGroup, hostGroup.GetNode(spriteParticleId), spriteAsset);
            ParticleSpriteAuthoring.RefreshCopies(hostGroup, id => spriteStore.Load(id));
        }
        finally
        {
            if (Directory.Exists(folder)) Directory.Delete(folder, recursive: true);
        }
    }

    /// <summary>#621: a formula adds hidden nodes to its own canvas alone, whichever canvas that is.</summary>
    private static void FormulasAreNotRefused()
    {
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        var particle = Fill(graph);
        var before = Hidden(graph);
        void Set(string canvas, bool hidden)
        {
            foreach (var (kind, id) in new[] { ("Clamp", "a"), ("Float", "value"), ("FloatX3", "value") })
            {
                if (!graph.CanCreateNode(new(kind), out _)) continue;
                before = Hidden(graph);
                var node = graph.CreateNode(new(kind));
                var parameter = node.RowParameters.First(item => item.Id == id);
                var with = Hidden(graph);
                graph.SetFormula(node, parameter, kind == "FloatX3" ? "vector3(sin(1), 2, 3)" : "sin(1) * 2");
                node = graph.GetNode(node.Id);
                Require(graph.FormulaOf(node, parameter) is not null, $"{canvas}: the formula of {kind} is set.");
                if (!hidden) Require(Hidden(graph).SequenceEqual(with), $"{canvas}: a formula changes no hidden graph.");
                graph.RemoveFormula(node, parameter, JsonSerializer.SerializeToElement(kind == "FloatX3" ? new[] { 1d, 2, 3 } : (object)1d));
                Require(graph.FormulaOf(graph.GetNode(node.Id), parameter) is null, $"{canvas}: the formula of {kind} is a number again.");
            }
        }
        Set("Effect Graph", hidden: false);
        Require(graph.EnterGraph(graph.GetNode(particle)), "The particle opens.");
        Require(graph.EnterGraph(graph.Nodes.Single(node => CpuParticleSchema.Name(node.BaseDefinition.Kind) == "CpuParticleUpdate")), "Its Update opens.");
        Set("Update", hidden: false);
        Require(graph.EnterLayer(GraphLayer.Attribute), "The Attribute graph opens.");
        Set("Attribute", hidden: true);
        Require(graph.EnterLocalFieldGraph([]), "The Local Field graph opens.");
        Set("Local Field", hidden: true);
        graph.EnterLayer(GraphLayer.Effect);
    }

    private static void UndoAndRedoAreNotChecked()
    {
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        Require(graph.EnterLocalTopologyGraph([]), "Local Topology opens.");
        var snapshotWithLocal = graph.CreateSnapshot();
        var localId = GraphLayers.LocalTopology(snapshotWithLocal)!.Id;
        Require(graph.History.Undo(), "Undo removes newly added Local Topology while root still exists.");
        Require(GraphLayers.LocalTopology(graph.CreateSnapshot()) is null, "Local Topology is removed by Undo.");
        Require(graph.History.Redo(), "Redo brings Local Topology back.");
        Require(GraphLayers.LocalTopology(graph.CreateSnapshot())?.Id == localId, "Local Topology is restored by Redo.");

        var particleId = graph.CreateNode(new GraphNodeKind("CpuParticle")).Id;
        var topoId = graph.AddConnectCard([], particleId, GraphLayers.ParticleTopologyKind);
        graph.RemoveConnectCard([], particleId, topoId);
        Require(graph.History.Undo() && ParticleConnect.Cards(graph.ParticleAt([], particleId)!).Count == 1,
            "Undo restores removed Connect card.");
        Require(graph.History.Redo() && ParticleConnect.Cards(graph.ParticleAt([], particleId)!).Count == 0,
            "Redo removes Connect card again without failure.");

        // Direct ReplaceGraphSnapshotCommand: first execution validates; Undo and Redo are not checked.
        var cmd = new ReplaceGraphSnapshotCommand(graph, snapshotWithLocal, snapshotWithLocal, "Same");
        cmd.Execute();
        var withoutLocal = RemoveNodeById(snapshotWithLocal, localId);
        var addCmd = new ReplaceGraphSnapshotCommand(graph, withoutLocal, snapshotWithLocal, "Add local");
        addCmd.Execute();
        addCmd.Undo();
        addCmd.Execute();
    }

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }
}
