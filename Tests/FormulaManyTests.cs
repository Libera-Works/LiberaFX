using System.Diagnostics;
using Avalonia.Controls;
using Avalonia.Input;
using Avalonia.Threading;
using LiberaFx.Converter.Language;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;
using LiberaFx.ViewModels.Panels;
using LiberaFx.Views.Graph;
using LiberaFx.Views.Panels;

namespace LiberaFx.Tests;

/// <summary>An ordinary graph in which many values are formulas: what somebody does to one card must not work on the formulas of all others.</summary>
internal static class FormulaManyTests
{
    private const string Formula = "sin(time * 2) + 1"; // four hidden nodes

    public static void Run()
    {
        _ = new ThemeSettingsService();
        FormulaFieldTests.Speak("en");
        PreparedOnce();
        AllFollowAName();
        foreach (var nodes in (Environment.GetEnvironmentVariable("LIBERAFX_FORMULA_NODES") ?? "100").Split(',').Select(int.Parse))
        {
            Times(nodes, formulas: true);
            Times(nodes, formulas: false);
        }
        Console.WriteLine("PASS: many formulas in one graph.");
    }

    /// <summary>An edit prepares the graph as often with 60 formulas as with 10: counted, as times on a busy machine say little.</summary>
    private static void PreparedOnce()
    {
        int[] Counts(int cards)
        {
            var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
            graph.InitializeFromSnapshot(Graph(cards, formulas: true));
            GraphNodeViewModel Card(int index) => graph.Nodes.First(node => node.Name == $"Card {index}");
            var rows = graph.Nodes.Where(node => !node.IsExpressionNode).Select(node => new NodeParameterEditorViewModel(graph, node, node.RowParameters.First(item => item.Id == "a"))).ToArray();
            int Count(Action act)
            {
                var before = EffectPrinter.Expressions.Prepared;
                act();
                return EffectPrinter.Expressions.Prepared - before;
            }
            try
            {
                return
                [
                    Count(() => rows[1].TypeFormula(-1, "cos(time) + 2", 13)),
                    Count(() => graph.SetParameter(Card(2), "b", System.Text.Json.JsonSerializer.SerializeToElement(3.0))),
                    Count(() => graph.MoveNode(Card(3), 1100, 20)),
                    Count(() => { if (!graph.TryConnectNodes(Card(4), Card(5), out var problem, targetPortId: "c")) throw new InvalidOperationException(problem); })
                ];
            }
            finally { foreach (var row in rows) row.Dispose(); }
        }
        var (few, many) = (Counts(10), Counts(60));
        if (!few.SequenceEqual(many) || many.Max() > 8 || many[2] > 1)
            throw new InvalidOperationException($"The graph is prepared for its formulas {string.Join(", ", few)} times with 10 of them and {string.Join(", ", many)} times with 60 (a formula, a value, a move, a wire).");
    }

    /// <summary>Every formula that says a name has the new one, and "time" stays the time when a card takes that name.</summary>
    private static void AllFollowAName()
    {
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        var read = graph.CreateNode(GraphNodeKind.Float, 0, 0);
        graph.RenameNode(read, "speed");
        var rows = new List<NodeParameterEditorViewModel>();
        for (var index = 0; index < 5; index++)
        {
            var card = graph.CreateNode(new("Clamp"), 400, index * 200);
            graph.SetFormula(card, card.RowParameters.First(item => item.Id == "a"), $"speed * time + {index}");
            rows.Add(new(graph, card, card.RowParameters.First(item => item.Id == "a")));
        }
        void All(string expected)
        {
            for (var index = 0; index < rows.Count; index++)
                if (rows[index].FormulaText != $"{expected} + {index}") throw new InvalidOperationException($"Formula {index} says '{rows[index].FormulaText}', not '{expected} + {index}'.");
        }
        All("speed * time");
        graph.RenameNode(graph.GetNode(read.Id), "pace");
        All("pace * time");
        graph.RenameNode(graph.GetNode(read.Id), "time");
        All("time * time()");
        graph.History.Undo();
        All("pace * time");
        foreach (var row in rows) row.Dispose();
    }

    /// <summary>Cards in rows, each with the formula on its first input, or with a number there.</summary>
    internal static GraphSnapshot Graph(int cards, bool formulas)
    {
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        var first = graph.CreateNode(new("Clamp"), 0, 0);
        if (formulas) graph.SetFormula(first, first.RowParameters.First(item => item.Id == "a"), Formula);
        var one = graph.CreateSnapshot();
        var (nodes, wires) = (new List<GraphNodeSnapshot>(), new List<GraphConnectionSnapshot>());
        for (var card = 0; card < cards; card++)
        {
            var ids = one.Nodes.ToDictionary(node => node.Id, _ => Guid.NewGuid());
            nodes.AddRange(one.Nodes.Select(node => node with
            {
                Id = ids[node.Id], X = node.X + card % 20 * 360, Y = node.Y + card / 20 * 260, Name = node.ExpressionOwner is null ? $"Card {card}" : node.Name,
                ExpressionOwner = node.ExpressionOwner is { } owner ? owner with { NodeId = ids[owner.NodeId] } : null
            }));
            wires.AddRange(one.Connections.Select(wire => wire with { SourceNodeId = ids[wire.SourceNodeId], TargetNodeId = ids[wire.TargetNodeId] }));
        }
        return one with { Nodes = nodes, Connections = wires };
    }

    private static void Times(int nodes, bool formulas)
    {
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        var opened = Stopwatch.StartNew();
        graph.InitializeFromSnapshot(Graph(nodes / 4, formulas));
        using var pane = new NodePropertiesPaneViewModel(new ActiveGraphProvider(graph));
        var (canvas, inspector) = (new GraphEditorView { DataContext = graph }, new NodePropertiesView { DataContext = pane });
        Grid.SetColumn(inspector, 1);
        var window = new Window { Width = 1600, Height = 900, Content = new Grid { ColumnDefinitions = new ColumnDefinitions("*,380"), Children = { canvas, inspector } } };
        window.Show();
        try
        {
            FormulaFieldTests.Pump(window);
            opened.Stop();
            GraphNodeViewModel Card(int index) => graph.Nodes.First(node => node.Name == $"Card {index}");
            graph.SelectNode(Card(1));
            FormulaFieldTests.Pump(window);
            double Middle(int turns, Action<int> act)
            {
                var times = new List<double>();
                for (var turn = 0; turn < turns; turn++)
                {
                    var clock = Stopwatch.StartNew();
                    act(turn);
                    FormulaFieldTests.Pump(window);
                    times.Add(clock.Elapsed.TotalMilliseconds);
                }
                return times.Order().ElementAt(turns / 2);
            }
            // Its row can be built anew with every letter.
            TextBox Box() => FormulaFieldTests.Boxes(FormulaFieldTests.RowOf(inspector, "a")).Single(item => item.Name == "FormulaBox");
            if (formulas) { Box().Focus(); Box().CaretIndex = Box().Text!.Length; }
            var letter = formulas ? Middle(10, _ => FormulaFieldTests.Type(Box(), "1")) : 0;
            // What the pause after the last letter does.
            var plays = formulas ? Middle(10, turn => ((NodeParameterEditorViewModel)FormulaFieldTests.RowOf(inspector, "a").DataContext!).TypeFormula(-1, $"{Formula}{turn}", Formula.Length + 1)) : 0;
            if (formulas && graph.GetExpressionText(Card(1), "a") != "sin(time() * 2) + 19") throw new InvalidOperationException($"The letters did not arrive: {graph.GetExpressionText(Card(1), "a")}");
            window.FocusManager?.Focus(null);
            FormulaFieldTests.Pump(window);
            var select = Middle(10, turn => graph.SelectNode(Card(turn % 2 + 2)));
            var value = Middle(10, turn => { using var row = new NodeParameterEditorViewModel(graph, Card(2), Card(2).RowParameters.First(item => item.Id == "b")); row.ValueText = (turn + 1).ToString(); });
            var move = Middle(10, turn => graph.MoveNode(Card(3), 1100 + turn, 20));
            var step = Middle(10, turn => Card(3).PreviewMoveTo(1000 + turn, 30));
            Card(3).CancelPreviewMove();
            var wire = Middle(10, turn =>
            {
                if (!graph.TryConnectNodes(Card(turn), Card(turn + 1), out var problem, targetPortId: "c")) throw new InvalidOperationException(problem);
            });
            var undo = Middle(10, _ => graph.History.Undo());
            Console.WriteLine($"  {nodes,4} {(formulas ? "formula nodes" : "no formulas  ")} ({graph.Nodes.Count} nodes): open {opened.Elapsed.TotalMilliseconds:0}, letter {letter:0.0}, pause {plays:0.0}, value {value:0.0}, move {move:0.0}, drag step {step:0.0}, wire {wire:0.0}, undo {undo:0.0}, select {select:0.0} ms");
        }
        finally { window.Close(); }
    }
}
