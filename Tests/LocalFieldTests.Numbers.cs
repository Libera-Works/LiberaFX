using System.Text.Json;
using Avalonia.Automation;
using Avalonia.Controls;
using Avalonia.LogicalTree;
using LiberaFx.Converter.Cpu;
using LiberaFx.Converter.Language;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Bake;
using LiberaFx.ViewModels.Graph;
using LiberaFx.Views.Graph;

namespace LiberaFx.Tests;

// The numbers of Field cards in the editor (docs/design/field-inputs.md): the cards, the choice of a number, names, formulas and bakes.
internal static partial class LocalFieldTests
{
    internal static void Numbers()
    {
        var history = new UndoRedoManager();
        var graph = new GraphWorkspaceViewModel(history);
        var five = graph.CreateNode(new("Float"), 0, 0);
        graph.SetParameter(five, "value", JsonSerializer.SerializeToElement(5d));
        var reach = graph.CreateNode(new("NamedRerouteDeclaration"), 200, 0);
        graph.SetParameter(reach, "name", JsonSerializer.SerializeToElement("reach"));
        Require(graph.TryConnectNodes(five, reach, out var error, "in"), "A name for the value: " + error);
        var aim = graph.CreateNode(new("NamedRerouteDeclaration"), 200, 200);
        graph.SetParameter(aim, "name", JsonSerializer.SerializeToElement("aim"));
        Require(graph.TryConnectNodes(graph.CreateNode(new("ComposeVector3"), 0, 200), aim, out error, "in"), "A name for the vector: " + error);
        graph.EnterLocalFieldGraph([]);
        OuterNamesHaveTheirType(graph);
        var window = new Window { Width = 900, Height = 600, Content = new LayerFlowView { DataContext = graph } };
        window.Show();
        try
        {
            var push = graph.CreateNode(new("WorldFieldPublishAttractor"), 0, 0);
            graph.SetParameter(push, "fieldName", JsonSerializer.SerializeToElement("Push"));
            string[] Pins() { Pump(window); return [.. window.GetLogicalDescendants().OfType<TextBlock>().Where(text => AutomationProperties.GetAutomationId(text)?.StartsWith("FieldNumber.", StringComparison.Ordinal) == true).Select(text => $"{text.Tag}: {text.Text}")]; }
            Require(Pins().Length == 0, "A card has no pins while no number has a wire.");

            // Several numbers fit: a list with their names. A vector has one that fits.
            var outer = graph.CreateNamedUsage("reach", 0, 0);
            var wires = LayerFlowView.FlowWires(graph, outer, push);
            Require(wires.Count > 5 && wires.Any(wire => wire is { Input: "radius", Label: "Radius" }) && wires.All(wire => wire.Input is not ("direction" or "offset")),
                "The numbers that a value can give: " + string.Join(", ", wires.Select(wire => $"{wire.Input} '{wire.Label}'")));
            Require(LayerFlowView.Join(graph, outer, push, wires.Single(wire => wire.Input == "radius"), out error), "A name gives the Radius: " + error);
            Require(Pins() is ["radius: Radius"], "The new pin has its name at once: " + string.Join(", ", Pins()));
            Require(graph.ConnectionStatus.Contains("Radius", StringComparison.Ordinal), "The status says which number: " + graph.ConnectionStatus);
            var blend = graph.CreateNode(new(WorldFieldTable.CompositeKind), 300, 0);
            Require(LayerFlowView.FlowWires(graph, outer, blend) is [{ Input: "blend" }], "One number fits.");
            Require(LayerFlowView.FlowWires(graph, push, blend) is [{ Input: "a" }], "A Field takes the first free pin.");
            graph.DeleteSelection();

            // A formula in the box of a number, with the name of the card that reads the outer value.
            var strength = push.Definition.Parameters.Single(item => item.Id == "strength");
            graph.SetFormula(graph.Nodes.Single(node => node.Id == push.Id), strength, "reach * 2");
            Require(Pins() is ["radius: Radius", "strength: Strength = reach * 2"], "A formula is on the card, and its nodes are not: " + string.Join(", ", Pins()));
            Require(window.GetLogicalDescendants().OfType<Border>().Count(card => card.Tag is GraphNodeViewModel) == graph.Nodes.Count(node => !node.IsExpressionNode), "Cards of a formula's nodes are not shown.");
            var made = graph.CreateSnapshot();
            GraphValidator.ValidateDocument(made);
            Require(SpawnableGroupPackage.Compile(made) is not null, "The effect compiles.");

            // Carina says the same graph.
            var file = EffectPrinter.Print(made).Write();
            var opened = EffectReader.ReadToOpen(EffectFile.Read(file));
            Require(EffectPrinter.Print(opened.Graph).Write() == file, "The file of an effect with wired Field numbers is the same after it was opened.");
            GraphValidator.ValidateDocument(opened.Graph);

            while (history.Undo()) { }
            Require(graph.CreateSnapshot().Nodes.Count == 0, "Every step can be undone.");
        }
        finally { window.Close(); }

        // A number without a pin says why.
        Refused(new GraphNodeKind("WorldFieldCollectParticles"), "maxSources", "how much memory");
        Refused(new GraphNodeKind("WorldFieldSceneDepth"), "thickness", "programs on the GPU");
        // A bake of shapes does not play the effect: it refuses what it would freeze.
        GraphNodeSnapshot shape = Made(WorldFieldTable.SdfShapeKind), sdf = Made(WorldFieldTable.SdfKind), size = Made("Float");
        GraphSnapshot World(params GraphConnectionSnapshot[] wires)
        {
            var root = GraphLayers.Ensure(new([], []), GraphLayer.Field, out var layer);
            return root with { Nodes = [.. root.Nodes.Select(node => node.Id == layer.Id ? node with { ChildGraph = new([shape, sdf, size], [new(shape.Id, sdf.Id, "shapes", "shape"), .. wires]) } : node)] };
        }
        Require(SdfBaker.Bake(World(), sdf, null).Length > 0 && SdfBaker.Bake(World(new GraphConnectionSnapshot(size.Id, sdf.Id, "strength")), sdf, null).Length > 0, "A bake keeps the Strength live.");
        foreach (var wire in new GraphConnectionSnapshot[] { new(size.Id, shape.Id, "smooth"), new(size.Id, sdf.Id, "radius") })
            try { SdfBaker.Bake(World(wire), sdf, null); Require(false, "A bake would freeze a wired number."); }
            catch (InvalidDataException problem) { Require(problem.Message.Contains("would freeze it", StringComparison.Ordinal), problem.Message); }
        Console.WriteLine("Numbers of Field cards in the editor: pins, choice, names, formulas, Carina, undo and bakes passed.");
    }

    // A name of the graph around has one type, which no wire here changes: "reach" is a number, "aim" a vector.
    private static void OuterNamesHaveTheirType(GraphWorkspaceViewModel graph)
    {
        GraphNodeViewModel Node(string kind) => graph.CreateNode(new(kind), 0, 0);
        void Wire(GraphNodeViewModel from, GraphNodeViewModel to, string pin, bool fits, string what)
        {
            Require(graph.TryConnectNodes(from, to, out var error, pin) == fits, $"{what} must be {(fits ? "taken" : "refused")}: {error}");
            Require(fits || error?.Contains("Vector3", StringComparison.Ordinal) == true, $"{what}: the reason names the types: {error}");
        }
        GraphNodeViewModel reach = graph.CreateNamedUsage("reach", 0, 0), aim = graph.CreateNamedUsage("aim", 0, 0), push = Node("WorldFieldPublishAttractor");
        Wire(aim, push, "direction", true, "A vector into a vector");
        Wire(aim, push, "radius", false, "A vector into a number");
        Wire(reach, push, "radius", true, "A number into a number");
        // Behind a further reroute as without one.
        var reroute = Node("Reroute");
        Wire(aim, reroute, "in", true, "A vector into a reroute");
        Wire(reroute, push, "strength", false, "A vector through a reroute into a number");
        Wire(reroute, push, "offset", true, "A vector through a reroute into a vector");
        // A node that takes its type from its wires: open before the name is connected, a vector after it.
        var sum = graph.CreateNode(GraphNodeKind.Add, isPolymorphic: true);
        Require(graph.OutputTypes(sum, null).Contains("FloatX4"), "A sum without wires can have any type: " + string.Join(" ", graph.OutputTypes(sum, null)));
        Wire(aim, sum, "a", true, "A vector into a sum");
        Require(sum.PortType == "FloatX3" && graph.OutputTypes(sum, null) is ["FloatX3"], $"The sum is a vector and not open: {sum.PortType}, {string.Join(" ", graph.OutputTypes(sum, null))}");
        Wire(reach, sum, "b", true, "A number into the other pin of the sum");
        Require(sum.PortType == "FloatX3", "The number spreads over the vector.");
        Wire(sum, push, "strength", false, "The sum into a number");
        foreach (var node in graph.Nodes.ToArray()) graph.DeleteNode(node);
    }

    private static GraphNodeSnapshot Made(string kind) => GraphNodeDefinition.ByKind[new(kind)] is var definition
        ? new(Guid.NewGuid(), definition.Kind, definition.Name, 0, 0, definition.PortType, definition.PortCategory) : throw new InvalidOperationException();

    private static void Refused(GraphNodeKind kind, string parameter, string reason)
    {
        GraphNodeSnapshot card = Made(kind.Value), number = Made("Float");
        var root = GraphLayers.Ensure(new([], []), GraphLayer.Field, out var layer);
        root = root with { Nodes = [.. root.Nodes.Select(node => node.Id == layer.Id ? node with { ChildGraph = new([card, number], [new(number.Id, card.Id, parameter)]) } : node)] };
        try { GraphValidator.ValidateDocument(root); }
        catch (InvalidDataException problem) { Require(problem.Message.Contains(reason, StringComparison.Ordinal), problem.Message); return; }
        Require(false, $"{kind.Value}.{parameter} takes no wire.");
    }
}
