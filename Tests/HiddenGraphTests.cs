using System.Text.Json;
using Avalonia;
using Avalonia.Controls;
using Avalonia.VisualTree;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.ViewModels.Graph;
using LiberaFx.ViewModels.Main;
using LiberaFx.Views.Graph;

/// <summary>#603: no canvas shows a scope's Field, Topology and Attribute graphs or a particle's Connect cards. An edit of the canvas
/// keeps them, and one that somebody took away stays away.</summary>
internal static class HiddenGraphTests
{
    public static void Run()
    {
        EditsKeepThem();
        BakesKeepThem();
        WhatIsRemovedStaysRemoved();
        DragIntoAGroup();
        Console.WriteLine("Hidden graphs: kept by edits, bakes and a drag, and gone when they are removed.");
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

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }
}
