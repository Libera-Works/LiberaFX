using System.Text.Json;
using Avalonia.Controls;
using LiberaFx.Converter.Cpu;
using LiberaFx.Converter.Language;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.ViewModels.Graph;
using LiberaFx.Views.Graph;

namespace LiberaFx.Tests;

// #346: one Composite Field takes more than two Fields. A third one dropped on the card joins in the same way.
internal static partial class WorldFieldTests
{
    public static void SeveralFields()
    {
        // One card says the same as a chain of cards: Core sees no difference.
        var fields = Enumerable.Range(0, 10).Select(index => Kind("WorldFieldProcedural", "F" + index, ("strength", index + 1d))).ToArray();
        foreach (var operation in new[] { 0d, 1, 3, 4 })
        {
            var one = Kind(WorldFieldTable.CompositeKind, "Sum", ("operation", operation));
            one = one with { Parameters = [.. one.Parameters!, More(3)] };
            GraphNodeSnapshot[] chain = [.. Enumerable.Range(0, 3).Select(index => Kind(WorldFieldTable.CompositeKind, index == 2 ? "Sum" : "Part" + index, ("operation", operation)))];
            // C has no wire: it adds nothing.
            var single = Sum(Fields([.. fields[..4], one], Wire(fields[0], one, "a"), Wire(fields[1], one, "b"), Wire(fields[2], one, "more1"), Wire(fields[3], one, "more2")));
            var several = Sum(Fields([.. fields[..4], .. chain], Wire(fields[0], chain[0], "a"), Wire(fields[1], chain[0], "b"), Wire(chain[0], chain[1], "a"), Wire(fields[2], chain[1], "b"),
                Wire(chain[1], chain[2], "a"), Wire(fields[3], chain[2], "b")));
            Require(single.First == several.First && single.Steps.SequenceEqual(several.Steps) && single.Steps.Count == 3, $"Four Fields on one card are a chain of three cards (operation {operation}).");
        }

        var card = Kind(WorldFieldTable.CompositeKind, "Sum");
        card = card with { Parameters = [.. card.Parameters!, More(7)] };
        GraphConnectionSnapshot[] all = [Wire(fields[0], card, "a"), Wire(fields[1], card, "b"), .. Enumerable.Range(0, 7).Select(index => Wire(fields[index + 2], card, "more" + index))];
        Require(Sum(Fields([.. fields, card], all)).Steps.Count == 8, "A card takes nine Fields.");
        var next = Kind(WorldFieldTable.CompositeKind, "Next");
        Expect(() => WorldFieldTable.Extract(Fields([.. fields, card, next], [.. all, Wire(card, next, "a"), Wire(fields[9], next, "b")])), "joins 10 Fields with its chain; at most 9");
        var mix = card with { Parameters = [Parameter("fieldName", "string", "Mix"), Parameter("operation", "float", 2d), More(1)] };
        Expect(() => WorldFieldTable.Extract(Fields([.. fields, mix], all[..3])), "Blend mixes two Fields");
        var inner = Kind(WorldFieldTable.CompositeKind, "Inner");
        Expect(() => WorldFieldTable.Extract(Fields([.. fields, inner, card], Wire(fields[0], inner, "a"), Wire(fields[1], inner, "b"), Wire(fields[0], card, "a"), Wire(fields[1], card, "b"),
            Wire(inner, card, "more1"))), "D is the Composite Field 'Inner'");

        DropSeveral();
    }

    private static void DropSeveral()
    {
        var history = new UndoRedoManager();
        var graph = new GraphWorkspaceViewModel(history);
        graph.EnterLocalFieldGraph([]);
        GraphNodeViewModel Card(string kind, string name)
        {
            var node = graph.CreateNode(new(kind), 0, 0);
            graph.SetParameter(node, "fieldName", JsonSerializer.SerializeToElement(name));
            return node;
        }
        void Drop(GraphNodeViewModel from, GraphNodeViewModel to) => Require(LayerFlowView.Join(graph, from, to, LayerFlowView.FlowWires(graph, from, to).Single(), out var error), "A Field drops on the card: " + error);
        string[] Wired(GraphNodeViewModel node) => [.. graph.Connections.Where(edge => edge.Target.Id == node.Id).Select(edge => edge.TargetPortId!)];

        var sum = Card(WorldFieldTable.CompositeKind, "Flow");
        var sources = Enumerable.Range(0, 4).Select(index => Card("WorldFieldProcedural", "F" + index)).ToArray();
        foreach (var source in sources) Drop(source, sum);
        Require(Wired(sum) is ["a", "b", "more0", "more1"], "The third and the fourth Field get a pin of their own, not Weight: " + string.Join(", ", Wired(sum)));
        Require(sum.InputPorts.Where(port => port.Id.StartsWith("more", StringComparison.Ordinal)).Select(port => port.Name).SequenceEqual(["C", "D"]), "They are C and D.");

        var made = graph.CreateSnapshot();
        GraphValidator.ValidateDocument(made);
        var file = EffectPrinter.Print(made).Write();
        Require(EffectPrinter.Print(EffectReader.ReadToOpen(EffectFile.Read(file)).Graph).Write() == file, "The file is the same after it was opened.");

        history.Undo();
        Require(Wired(sum) is ["a", "b", "more0"] && graph.Nodes.Single(node => node.Id == sum.Id).InputPorts.Count(port => port.Id.StartsWith("more", StringComparison.Ordinal)) == 1, "One step back takes the wire and its pin.");

        // Blend mixes two; the third Field is its Weight.
        var blend = Card(WorldFieldTable.CompositeKind, "Mix");
        graph.SetParameter(blend, "operation", JsonSerializer.SerializeToElement(2));
        foreach (var source in sources[..3]) Drop(graph.Nodes.Single(node => node.Id == source.Id), blend);
        Require(Wired(blend) is ["a", "b", "weight"], "The third Field of Blend is the Weight: " + string.Join(", ", Wired(blend)));
    }

    private static NodeParameterSnapshot More(int count) => new("moreCount", "int", JsonSerializer.SerializeToElement(count));

    private static WorldFieldComposite Sum(GraphSnapshot graph)
    {
        var table = WorldFieldTable.Extract(graph);
        return table.Fields[table.Find("Sum")].Composite!;
    }
}
