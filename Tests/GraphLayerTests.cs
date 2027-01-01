using System.Text.Json;
using Avalonia.Automation.Peers;
using Avalonia.Automation.Provider;
using Avalonia.Controls;
using Avalonia.Controls.Primitives;
using Avalonia.Threading;
using Avalonia.VisualTree;
using LiberaFx.Views.Graph;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Converter.Cpu;
using LiberaFx.Services.Project;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;

namespace LiberaFx.Tests;

// Three graphs per document (world-layers.md W1): hidden Field / Topology
// containers, per-layer placement, tags, undo, save / load and compilation.
internal static class GraphLayerTests
{
    public static void Run()
    {
        VerifyModel();
        VerifyWorkspace();
        VerifyView();
        Console.WriteLine("Graph layers: containers, placement, tags, undo, save/load and compilation passed.");
    }

    private static void VerifyModel()
    {
        var comment = Definition("Comment");
        var multiply = Definition("Multiply");
        var particle = Definition("CpuParticleId");
        Require(GraphLayers.Allows(comment, GraphLayer.Field) && GraphLayers.Allows(Definition("GraphGroup"), GraphLayer.Topology) &&
            GraphLayers.Allows(multiply, GraphLayer.Field) && !GraphLayers.Allows(particle, GraphLayer.Field) && !GraphLayers.Allows(Definition("Delay"), GraphLayer.Field) &&
            GraphLayers.Allows(multiply, GraphLayer.Effect), "Definitions declare their layers.");
        Require(string.Join(", ", GraphNodeDefinition.AuthoringCore.Where(item => GraphLayers.IsHidden(item.Kind)).Select(item => item.TypeName)) is var offered && offered.Length == 0,
            $"Add Node offers containers that no canvas shows: {offered}.");
        Require(GraphLayers.PlacementError(particle.Kind, GraphLayer.Field) is { } message && message.Contains("Effect Graph", StringComparison.Ordinal),
            "Placing an Effect node in the Field Graph explains where it belongs.");

        var root = new GraphSnapshot([Node(multiply)], []);
        var layered = GraphLayers.Ensure(GraphLayers.Ensure(root, GraphLayer.Field, out var field), GraphLayer.Topology, out _);
        Require(ReferenceEquals(GraphLayers.Ensure(layered, GraphLayer.Field, out var again), layered) && again.Id == field.Id, "Ensure is idempotent.");
        GraphValidator.ValidateDocument(layered);
        Require(GraphLayers.StripLayers(layered).Nodes.Count == 1, "Stripping removes only the containers.");
        Require(GraphLayers.LayerOf(layered, [field.Id]) == GraphLayer.Field && GraphLayers.LayerOf(layered, []) == GraphLayer.Effect, "Paths map to layers.");

        Reject(layered with { Nodes = [.. layered.Nodes, field with { Id = Guid.NewGuid() }] }, "at most one");
        GraphValidator.ValidateDocument(WithChild(layered, GraphLayer.Field, Node(multiply))); // gives a number of a Field
        Reject(WithChild(layered, GraphLayer.Field, Node(particle)), "cannot be placed in the field graph");
        var group = Node(Definition("GraphGroup")) with { ChildGraph = new GraphSnapshot([Node(particle)], []) };
        Reject(WithChild(layered, GraphLayer.Field, group), "cannot be placed in the field graph");
        Reject(WithChild(layered, GraphLayer.Field, field with { Id = Guid.NewGuid() }), "directly in the document root");
        GraphValidator.ValidateDocument(WithChild(layered, GraphLayer.Field, Node(comment)));

        // The Attribute Graph (point-sets-attributes.md): Point Set Outputs and Procedural Models live there.
        var output = Definition("PointSetOutput");
        Require(GraphLayers.Allows(output, GraphLayer.Attribute) && !GraphLayers.Allows(output, GraphLayer.Effect) &&
            GraphLayers.Allows(Definition("ProceduralModel"), GraphLayer.Attribute) && GraphLayers.Allows(comment, GraphLayer.Attribute) &&
            !GraphLayers.Allows(multiply, GraphLayer.Attribute), "Attribute Graph placement.");
        var attributed = GraphLayers.Ensure(layered, GraphLayer.Attribute, out var attribute);
        GraphValidator.ValidateDocument(WithChild(attributed, GraphLayer.Attribute, Node(output)));
        Require(GraphLayers.LayerOf(attributed, [attribute.Id]) == GraphLayer.Attribute && GraphLayers.StripLayers(attributed).Nodes.Count == 1,
            "The Attribute Graph is a layer like the others.");
        Reject(WithChild(attributed, GraphLayer.Attribute, Node(multiply)), "cannot be placed in the attribute graph");
        Reject(new GraphSnapshot([Node(output)], []), "cannot be placed in the effect graph");
        Require(GraphLayers.PlacementError(output.Kind, GraphLayer.Effect) is { } where && where.Contains("Attribute", StringComparison.Ordinal),
            "Placing a Point Set Output in the Effect Graph explains where it belongs.");
        Require(GraphLayers.ContainsPointSets(attributed) && !GraphLayers.ContainsPointSets(layered),
            "Point Set nodes are found in the Attribute Graph only.");

        // Tags are format-checked parameters; unknown-but-well-formed tags are kept.
        var tagged = GraphLayers.WithTags(null, ["Ki.Blue", "Ki.Blue", "Team.Ally"])!;
        Require(GraphLayers.ReadTags(Node(multiply) with { Parameters = tagged }).SequenceEqual(["Ki.Blue", "Team.Ally"]), "Tags are sorted and deduplicated.");
        Require(GraphLayers.WithTags(tagged, []) is null, "Clearing tags removes the parameter.");
        try { GraphLayers.WithTags(null, ["Ki Blue"]); throw new InvalidOperationException("A tag with a space was stored."); }
        catch (ArgumentException) { }
        GraphValidator.ValidateDocument(new GraphSnapshot([Node(multiply) with { Parameters = tagged }], []));
        var badTags = new NodeParameterSnapshot(GraphLayers.TagsParameterId, GraphLayers.TagsParameterType, JsonSerializer.SerializeToElement(new[] { "Ki..Blue" }));
        Reject(new GraphSnapshot([Node(multiply) with { Parameters = [badTags] }], []), "invalid node parameters");
        // #445: the message names the node, the parameter and its value.
        var wrongNode = Node(multiply) with { Name = "Blue part", Parameters = [badTags] };
        Reject(new GraphSnapshot([wrongNode], []), $"'Blue part' ({multiply.Kind.Value}, {wrongNode.Id:D}) has the value [\"Ki..Blue\"] for '{GraphLayers.TagsParameterId}'");
        Reject(new GraphSnapshot([wrongNode with { Parameters = [.. tagged, .. tagged] }], []), $"has the parameter '{GraphLayers.TagsParameterId}' twice");

        // The Effect runtime ignores the Field and Topology graphs.
        var sample = RouteFixtures.RibbonGlow();
        var withLayers = GraphLayers.Ensure(GraphLayers.Ensure(sample, GraphLayer.Field, out _), GraphLayer.Topology, out _);
        Require(SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(withLayers))
            .SequenceEqual(SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(sample))), "Layer containers do not change the compiled package.");
    }

    private static void VerifyWorkspace()
    {
        var history = new UndoRedoManager();
        var graph = new GraphWorkspaceViewModel(history);
        var effectNode = graph.CreateNode(Definition("Multiply").Kind);
        Require(graph.IsEffectLayer && !graph.HasLayer(GraphLayer.Field), "A new document starts in the Effect Graph without layers.");

        Require(graph.EnterLayer(GraphLayer.Field) && graph.IsFieldLayer && graph.HasLayer(GraphLayer.Field), "Entering the Field Graph creates it.");
        Require(graph.Nodes.Count == 0, "The Field Graph starts empty.");
        Require(graph.CanCreateNode(Definition("Multiply").Kind, out _) && !graph.CanCreateNode(Definition("CpuParticleId").Kind, out var reason) && reason!.Contains("Field", StringComparison.Ordinal),
            "Add Node has the nodes that give numbers in the Field Graph, and refuses those of particles.");
        Require(graph.CanCreateNode(Definition("Comment").Kind, out _), "Comments are allowed in every graph.");
        graph.CreateNode(Definition("Comment").Kind);
        graph.SetEffectTags(["Ki.Blue", "Team.Ally"]);
        Require(graph.EffectTags.SequenceEqual(["Ki.Blue", "Team.Ally"]), "Effect tags are stored on the Field Graph.");

        Require(graph.EnterLayer(GraphLayer.Effect) && graph.IsEffectLayer, "Back to the Effect Graph.");
        Require(graph.Nodes.Count == 1 && graph.Nodes[0].Id == effectNode.Id, "The Effect canvas never shows the layer containers.");
        graph.SetNodeTags(effectNode.Id, ["Ki"]);
        var snapshot = graph.CreateSnapshot();
        var field = GraphLayers.Find(snapshot, GraphLayer.Field)!;
        Require(field.ChildGraph!.Nodes.Count == 1 && GraphLayers.ReadTags(snapshot.Nodes.Single(node => node.Id == effectNode.Id)).SequenceEqual(["Ki"]),
            "The document keeps the Field Graph and node tags.");

        // Save / load round-trips the layers.
        using var stream = new MemoryStream();
        new ProjectFileService().SaveAsync(stream, graph).GetAwaiter().GetResult();
        stream.Position = 0;
        var loaded = ProjectDocumentReader.LoadAsync(stream).GetAwaiter().GetResult();
        Require(SavedGraph.Same(loaded.Graph, snapshot), "Save and load keep the Field Graph, effect tags and node tags.");
        var reopened = new GraphWorkspaceViewModel(new UndoRedoManager());
        reopened.InitializeFromSnapshot(loaded.Graph);
        Require(reopened.Nodes.Count == 1 && reopened.EnterLayer(GraphLayer.Field) && reopened.Nodes.Count == 1, "A reopened document shows each graph's nodes.");

        // Undo walks back node tags, effect tags, the comment and the layer itself.
        history.Undo();
        Require(GraphLayers.ReadTags(graph.CreateSnapshot().Nodes.Single(node => node.Id == effectNode.Id)).Count == 0, "Undo removes node tags.");
        history.Undo();
        Require(graph.EffectTags.Count == 0, "Undo removes effect tags.");
        history.Undo();
        history.Undo();
        Require(!graph.HasLayer(GraphLayer.Field) && graph.IsEffectLayer, "Undo removes the Field Graph and returns to the Effect Graph.");
        history.Redo();
        Require(graph.HasLayer(GraphLayer.Field), "Redo restores the Field Graph.");
    }

    // The root overview cards and the breadcrumb drive layer navigation; there are no tabs.
    private static void VerifyView()
    {
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        graph.StartAtRootOverview();
        var view = new GraphEditorView { DataContext = graph };
        var window = new Window { Width = 1280, Height = 800, Content = view };
        window.Show();
        try
        {
            Pump(window);
            Require(!view.GetVisualDescendants().OfType<StackPanel>().Any(item => item.Name == "LayerTabs"), "The graph tabs are gone.");
            var overview = view.GetVisualDescendants().OfType<EffectOverviewView>().Single();
            Require(graph.IsRootOverview && overview.IsVisible, "A file opens on the root overview cards.");
            var buttons = overview.GetVisualDescendants().OfType<Button>().Where(item => item.Tag is string).ToArray();
            // #202: five cards — Attribute; World Graph | Effect | Local Graph (Field, Topology and, #193, Constraint tiles); Draw.
            // #245: the Field / Topology buttons are the triangle tiles' Edit buttons.
            // #628: Effect has two, its Edit Graph button and the drawing of the graph.
            Require(buttons.Select(item => item.Tag).SequenceEqual(new object[] { "Attribute", "Field", "Topology", "WorldConstraint", "Effect", "Effect", "LocalField", "LocalTopology", "LocalConstraint", "DrawOrder", "QualityLod" }),
                "The cards are Attribute, World (World Field, World Topology, Constraint), Effect, Local (Local Field, Local Topology, Constraint) and Draw (Draw Order, Quality and LOD): " +
                string.Join(", ", buttons.Select(item => item.Tag)));
            new ButtonAutomationPeer(buttons[2]).GetProvider<IInvokeProvider>()!.Invoke();
            Pump(window);
            Require(!overview.IsVisible && graph.IsTopologyLayer, "Edit Graph opens that graph and hides the cards.");
            Require(graph.Breadcrumbs.Count == 2 && graph.Breadcrumbs[0].IsOverview && graph.Breadcrumbs[1].IsLayer,
                "The breadcrumb is document › World Topology.");
            graph.ShowRootOverview();
            Pump(window);
            Require(overview.IsVisible && graph.IsRootGraph && graph.Breadcrumbs.Count == 1, "The document crumb returns to the cards.");
            // #106: the Attribute Graph is the top-to-bottom card flow, like World Field and World Topology.
            new ButtonAutomationPeer(buttons[0]).GetProvider<IInvokeProvider>()!.Invoke();
            Pump(window);
            Require(graph.IsAttributeLayer && graph.IsLayerFlow && graph.HasLayer(GraphLayer.Attribute) &&
                graph.Breadcrumbs.Count == 2 && graph.Breadcrumbs[1].IsLayer, "Edit Graph opens the Attribute Graph as a card flow.");
            // A Point Attributes card holds a per-point graph: a node canvas with Point Set Point, which is refused outside it.
            var attributesCard = graph.CreateNode(new GraphNodeKind(PointSetTable.AttributesKind), 0, 0);
            Pump(window);
            var flow = view.GetVisualDescendants().OfType<LayerFlowView>().Single();
            Require(flow.IsVisible && flow.GetVisualDescendants().OfType<Button>().Any(button =>
                    button.Content as string == LocalizationService.Shared.Get("Cpu.RenderGraph.Open")),
                "The Point Attributes card shows Edit Graph.");
            var refused = false;
            try { graph.CreateNode(new GraphNodeKind(PointAttributeCompilation.PointKind), 0, 0); }
            catch (InvalidOperationException) { refused = true; }
            Require(refused, "Point Set Point is refused outside a Point Attributes card.");
            graph.EnterGraph(attributesCard);
            Pump(window);
            Require(!graph.IsLayerFlow && graph.Nodes.Any(node => node.Definition.Kind.Value == PointAttributeCompilation.PointKind) &&
                graph.Nodes.Any(node => node.Definition.Kind.Value == PointAttributeCompilation.NoiseKind),
                "Edit Graph opens the per-point graph as a node canvas with Point Set Point and Point Noise.");
            graph.CreateNode(new GraphNodeKind(PointAttributeCompilation.NoiseKind), 200, 400);
            graph.ShowRootOverview();
            Pump(window);
            new ButtonAutomationPeer(buttons.Single(item => item.Name == "EditEffect")).GetProvider<IInvokeProvider>()!.Invoke();
            Pump(window);
            Require(graph.IsEffectLayer && !graph.IsRootOverview && graph.Breadcrumbs.Count == 2 && graph.Breadcrumbs[1].IsLayer,
                "The Effect card opens the Effect Graph (document › Effect Graph).");
            graph.NavigateBack();
            Pump(window);
            Require(graph.IsRootOverview, "Back returns to the cards.");
        }
        finally { window.Close(); }
    }

    private static void Pump(Window window)
    {
        Dispatcher.UIThread.RunJobs();
        window.UpdateLayout();
        Dispatcher.UIThread.RunJobs();
    }

    private static GraphSnapshot WithChild(GraphSnapshot root, GraphLayer layer, GraphNodeSnapshot child) => root with
    {
        Nodes = root.Nodes.Select(node => node.Kind == GraphLayers.KindOf(layer)
            ? node with { ChildGraph = node.ChildGraph! with { Nodes = [.. node.ChildGraph.Nodes, child] } } : node).ToArray()
    };

    private static void Reject(GraphSnapshot snapshot, string expected)
    {
        try { GraphValidator.ValidateDocument(snapshot); }
        catch (InvalidDataException error) when (error.Message.Contains(expected, StringComparison.OrdinalIgnoreCase)) { return; }
        throw new InvalidOperationException("Expected a validation error containing: " + expected);
    }

    private static GraphNodeDefinition Definition(string name) => GraphNodeDefinition.All.Single(item => item.TypeName == name);

    private static GraphNodeSnapshot Node(GraphNodeDefinition definition) =>
        new(Guid.NewGuid(), definition.Kind, definition.Name, 0, 0, definition.PortType, definition.PortCategory,
            ChildGraph: definition.Kind == GraphNodeKind.GraphGroup ? new GraphSnapshot([], []) : null);

    private static void Require(bool valid, string message) { if (!valid) throw new InvalidOperationException(message); }
}
