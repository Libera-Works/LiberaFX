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
internal static partial class FormulaManyTests
{
    private const string Formula = "sin(time * 2) + 1"; // four hidden nodes

    public static void Run()
    {
        _ = new ThemeSettingsService();
        FormulaFieldTests.Speak("en");
        WorkOfAnEdit();
        InspectorOfAFormula();
        TextsStayRight();
        LooksAsAfterAFullCheck();
        if (Environment.GetEnvironmentVariable("LIBERAFX_FORMULA_EDITS") is { } sizes)
            foreach (var nodes in sizes.Split(',').Select(int.Parse))
            {
                Edits(nodes, formulas: true);
                Edits(nodes, formulas: false);
            }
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

    /// <summary>What one edit costs in work on the whole graph.</summary>
    /// <param name="Snapshots">The graph was read and something was new.</param>
    /// <param name="Checks">It was looked through for its problems.</param>
    /// <param name="Resolves">The types of all its nodes were worked out.</param>
    /// <param name="Prepared">It was prepared for its formulas.</param>
    /// <param name="Parsed">Lines of formulas that were read.</param>
    /// <param name="Rows">Rows that told their field of a change.</param>
    private readonly record struct Work(int Snapshots, int Checks, int Resolves, int Prepared, int Parsed, int Rows)
    {
        public static Work Now => new(GraphWorkspaceViewModel.SnapshotsMade, GraphWorkspaceViewModel.GraphsChecked, GraphPolymorphism.Resolved, EffectPrinter.Expressions.Prepared, EffectPrinter.Expressions.Parsed, 0);
        public static Work operator -(Work a, Work b) => new(a.Snapshots - b.Snapshots, a.Checks - b.Checks, a.Resolves - b.Resolves, a.Prepared - b.Prepared, a.Parsed - b.Parsed, a.Rows - b.Rows);
    }

    /// <summary>A graph with the rows of all its cards, as the cards make them, without a window.</summary>
    private sealed class Open : IDisposable
    {
        private readonly HashSet<NodeParameterEditorViewModel> _told = [];
        private readonly List<(GraphNodeViewModel Node, NodeParameterEditorViewModel Row)> _rows = [];
        public GraphWorkspaceViewModel Graph { get; } = new(new UndoRedoManager());

        public Open(GraphSnapshot graph)
        {
            Graph.InitializeFromSnapshot(graph);
            foreach (var node in Graph.Nodes.Where(node => !node.IsExpressionNode).ToArray())
                foreach (var value in node.RowParameters)
                {
                    var row = new NodeParameterEditorViewModel(Graph, node, value);
                    row.PropertyChanged += (_, _) => _told.Add(row);
                    _rows.Add((node, row));
                }
        }

        public GraphNodeViewModel Card(int index) => Graph.Nodes.First(node => node.Name == $"Card {index}");
        public NodeParameterEditorViewModel Row(int card, string id) => _rows.First(item => item.Node == Card(card) && item.Row.Id == id).Row;

        public void Connect(int from, int to)
        {
            if (!Graph.TryConnectNodes(Card(from), Card(to), out var problem, targetPortId: "c")) throw new InvalidOperationException(problem);
        }

        public Work Of(Action edit)
        {
            _told.Clear();
            var before = Work.Now;
            edit();
            return Work.Now - before with { Rows = -_told.Count };
        }

        public void Dispose() { foreach (var (_, row) in _rows) row.Dispose(); }
    }

    /// <summary>
    /// A number on a card makes no formula again, and a new formula only its own lines; both tell the same rows, however many formulas there are. The names of the
    /// graph are found in one go: with a name that hundreds of nodes have, looking for a free number from the start each time is work with the square of them.
    /// </summary>
    private static void WorkOfAnEdit()
    {
        (Work Value, Work Formula, Work Opened, int Tried) Counts(int cards)
        {
            var snapshot = Graph(cards, formulas: true);
            var start = Work.Now;
            using var open = new Open(snapshot);
            var opened = Work.Now - start;
            open.Row(1, "b").ValueText = "2"; // the first edit
            var value = open.Of(() => open.Row(2, "b").ValueText = "3");
            // The rows of its card stay, also with the undo, which sets the value back in the same card.
            var (card, rows) = (open.Card(2), open.Card(2).CardInputs);
            open.Row(2, "b").ValueText = "4";
            open.Graph.History.Undo();
            if (!ReferenceEquals(card, open.Card(2)) || !ReferenceEquals(rows, card.CardInputs) || double.Parse(open.Row(2, "b").ValueText) != 3)
                throw new InvalidOperationException($"A value and its undo make the card or its rows again: the same card {ReferenceEquals(card, open.Card(2))}, the same rows {ReferenceEquals(rows, card.CardInputs)}, value {open.Row(2, "b").ValueText}.");
            var tried = LineNames.Tried;
            var formula = open.Of(() => open.Row(1, "a").TypeFormula(-1, "cos(time) + 2", 13));
            return (value, formula, opened, LineNames.Tried - tried);
        }
        var (few, many) = (Counts(10), Counts(60));
        if (few.Value != many.Value || many.Value is not { Prepared: 0, Parsed: 0, Checks: 1, Rows: 1, Resolves: 1, Snapshots: 1 })
            throw new InvalidOperationException($"A value with 10 formulas: {few.Value}; with 60: {many.Value}.");
        if (few.Formula != many.Formula || many.Formula is not { Prepared: 1, Parsed: <= 3, Checks: 1, Rows: <= 3, Resolves: <= 3, Snapshots: 1 }) // the rows of its card
            throw new InvalidOperationException($"A formula with 10: {few.Formula}; with 60: {many.Formula}.");
        if (few.Opened with { Parsed = 0 } != many.Opened with { Parsed = 0 } || many.Opened.Prepared != 1)
            throw new InvalidOperationException($"The rows of 10 formulas: {few.Opened}; of 60: {many.Opened}.");
        if (many.Tried > few.Tried * 10) throw new InvalidOperationException($"Names tried for a formula with 10: {few.Tried}; with 60: {many.Tried}.");
    }

    /// <summary>The wires between the hidden nodes of a formula are none of the card's: its rows in the Inspector are told when the card changes, not for each of them.</summary>
    private static void InspectorOfAFormula()
    {
        int Told(string text)
        {
            var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
            graph.InitializeFromSnapshot(Graph(3, formulas: true));
            using var pane = new NodePropertiesPaneViewModel(new ActiveGraphProvider(graph));
            graph.SelectNode(graph.Nodes.First(node => node.Name == "Card 1"));
            var told = 0;
            pane.Parameters.First(row => row.Id == "b").PropertyChanged += (_, e) => { if (e.PropertyName == nameof(NodeParameterEditorViewModel.ValueText)) told++; };
            pane.Parameters.First(row => row.Id == "a").TypeFormula(-1, text, text.Length);
            return told;
        }
        var (small, large) = (Told("time + 1"), Told("sin(time * 2) + cos(time * 3) * sin(time * 4) + 5"));
        if (small != large || small > 3) throw new InvalidOperationException($"A row beside a formula is told {small} times for a small one and {large} times for a large one.");
    }

    /// <summary>After each edit every formula has the text that the graph gives when it is asked for the first time.</summary>
    private static void TextsStayRight()
    {
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        GraphNodeViewModel Make(string kind, string name, double y)
        {
            var made = graph.CreateNode(new(kind), 0, y);
            graph.RenameNode(made, name);
            return graph.GetNode(made.Id);
        }
        GraphNodeViewModel At(GraphNodeViewModel node) => graph.GetNode(node.Id);
        var (speed, other, named) = (Make("Float", "speed", 0), Make("Clamp", "other", 200), Make("NamedRerouteDeclaration", "declared", 400));
        void Set(GraphNodeViewModel node, string id, object value) => graph.SetParameter(At(node), id, System.Text.Json.JsonSerializer.SerializeToElement(value));
        Set(named, "name", "wind");
        var cards = Enumerable.Range(0, 4).Select(index => Make("Clamp", $"Card {index}", 600 + index * 200)).ToArray();
        string[] texts = ["speed * time", "other.min + sin(time)", "wind + speed", "sin(sin(time)) + sin(speed)"];
        void Same(string after)
        {
            var level = graph.CreateCurrentSnapshot();
            foreach (var card in cards)
                foreach (var port in new[] { "a", "b", "c" })
                    if (ExpressionNodes.ToText(level, card.Id, port, null, graph.Lines?.Names) is var right && graph.GetExpressionText(At(card), port) is var text && text != right)
                        throw new InvalidOperationException($"After {after} '{card.Name}.{port}' says '{text}', not '{right}'.");
        }
        void Do(string what, Action edit)
        {
            edit();
            Same(what);
        }
        Do("a wire", () => { if (!graph.TryConnectNodes(At(speed), At(named), out var problem, targetPortId: "in")) throw new InvalidOperationException(problem); });
        for (var index = 0; index < cards.Length; index++)
        {
            var at = index;
            Do(texts[at], () => graph.SetFormula(At(cards[at]), At(cards[at]).RowParameters.First(item => item.Id == "a"), texts[at]));
        }
        Do("a value", () => Set(speed, "value", 3.0));
        Do("a value that a formula reads", () => Set(other, "b", 0.25));
        Do("a value beside a formula", () => Set(cards[0], "b", 2.0));
        Do("a move", () => graph.MoveNode(At(speed), 50, 50));
        Do("a name", () => graph.RenameNode(At(speed), "pace"));
        Do("the name of a value", () => Set(named, "name", "breeze"));
        Do("a card with a name that is taken", () => Make("Float", "sin", 1600));
        Do("a card named time", () => Make("Float", "time", 1800));
        Do("a wire between cards", () => { if (!graph.TryConnectNodes(At(cards[0]), At(cards[1]), out var problem, targetPortId: "c")) throw new InvalidOperationException(problem); });
        Do("a formula in place of another", () => graph.SetFormula(At(cards[2]), At(cards[2]).RowParameters.First(item => item.Id == "a"), "pace + 1"));
        Do("no formula", () => graph.RemoveFormula(At(cards[3]), At(cards[3]).RowParameters.First(item => item.Id == "a"), System.Text.Json.JsonSerializer.SerializeToElement(1.0)));
        var turns = 0;
        while (graph.History.Undo() && turns++ < 12) Same($"undo {turns}");
        while (turns-- > 0 && graph.History.Redo()) Same("redo");
    }

    /// <summary>The table for the eye: what each edit costs in a graph of so many nodes, without a window.</summary>
    private static void Edits(int nodes, bool formulas)
    {
        var made = Stopwatch.StartNew();
        using var open = new Open(Graph(formulas ? nodes / 5 : nodes, formulas));
        Console.WriteLine($"  {open.Graph.Nodes.Count} nodes, {(formulas ? nodes / 5 : 0)} formulas: opened with all rows in {made.Elapsed.TotalMilliseconds:0} ms");
        void Show(string what, Action<int> edit)
        {
            var times = new List<double>();
            var work = new Work();
            for (var turn = 0; turn < 15; turn++)
            {
                work = open.Of(() =>
                {
                    var clock = Stopwatch.StartNew();
                    edit(turn);
                    times.Add(clock.Elapsed.TotalMilliseconds);
                });
            }
            times.Sort();
            Console.WriteLine($"    {what,-16} {times[7],7:0.0} ms (least {times[0]:0.0})  snapshots {work.Snapshots}, checks {work.Checks}, types {work.Resolves}, prepared {work.Prepared}, lines read {work.Parsed}, rows told {work.Rows}");
        }
        Show("drag step", turn => open.Row(2, "b").ShowLive("ValueText", (turn * 0.1).ToString(System.Globalization.CultureInfo.CurrentCulture)));
        open.Row(2, "b").ShowLive("ValueText", null);
        Show("value set", turn => open.Row(2, "b").ValueText = (turn + 1).ToString());
        Show("undo of a value", _ => open.Graph.History.Undo());
        Show("redo of a value", _ => open.Graph.History.Redo());
        if (formulas) Show("formula typed", turn => open.Row(1, "a").TypeFormula(-1, $"{Formula}{turn}", 1));
        Show("card moved", turn => open.Graph.MoveNode(open.Card(3), 1100 + turn, 20));
        var renamed = open.Card(0).Id;
        Show("rename", turn => open.Graph.RenameNode(open.Graph.GetNode(renamed), turn == 14 ? "Card 0" : "Renamed " + turn));
        Show("wire added", turn => open.Connect(turn, turn + 1));
        Show("undo of a wire", _ => open.Graph.History.Undo());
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
