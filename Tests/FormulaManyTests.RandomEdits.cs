using System.Text.Json;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.ViewModels.Graph;
using LiberaFx.ViewModels.Panels;

namespace LiberaFx.Tests;

internal static partial class FormulaManyTests
{
    /// <summary>
    /// #641: an edit looks through the graph once, when it is over, and takes the types of the check. After each step of a long row of edits, also refused ones, undo and redo, every card must say
    /// what it says in a program that opens the same document for the first time.
    /// </summary>
    private static void LooksAsAfterAFullCheck()
    {
        var done = new SortedDictionary<string, int>(StringComparer.Ordinal);
        var problems = 0;
        var (refused, inspected) = (0, 0);
        for (var seed = 1; seed <= 6; seed++)
        {
            var random = new Random(seed);
            var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
            using var pane = new NodePropertiesPaneViewModel(new ActiveGraphProvider(graph));
            var steps = new List<string>();
            T Any<T>(IReadOnlyList<T> of) => of[random.Next(of.Count)];
            for (var step = 0; step < 160; step++)
            {
                var (name, edit) = Any(Ways);
                steps.Add(name);
                var before = graph.History.CurrentNodeId;
                try { edit(graph, random); }
                catch (Exception error) when (error is InvalidOperationException or InvalidDataException or ArgumentException or LiberaFx.Converter.Language.LineSyntaxException or KeyNotFoundException or JsonException)
                {
                    refused++;
                    name += " refused";
                }
                if (before != graph.History.CurrentNodeId || name is "select" or "the third fails" || name.EndsWith("refused", StringComparison.Ordinal)) done[name] = done.GetValueOrDefault(name) + 1;
                problems += graph.TypeProblems.Count;
                ReadsItsNodes(graph, $"seed {seed}, step {step} ({name})");
                var anew = Anew(graph);
                using var anewPane = new NodePropertiesPaneViewModel(new ActiveGraphProvider(anew));
                if (graph.SelectedNode is not null) anew.SetSelection(graph.SelectedNodes.Select(node => anew.GetNode(node.Id)));
                string[] now = [.. Seen(graph), .. Inspector(pane)], right = [.. Seen(anew), .. Inspector(anewPane)];
                inspected += Inspector(pane).Length > 1 ? 1 : 0;
                if (!now.SequenceEqual(right))
                    throw new InvalidOperationException($"Seed {seed}, step {step} ({string.Join(", ", steps.TakeLast(4))}) in '{string.Join("/", graph.GraphPath)}':{Environment.NewLine}  shown: {string.Join(" | ", now.Except(right))}{Environment.NewLine}  right: {string.Join(" | ", right.Except(now))}");
            }
        }
        var never = Ways.Select(way => way.Name).Distinct().Where(name => !done.ContainsKey(name)).ToArray();
        if (never.Length > 0 || problems < 100 || refused == 0 || inspected < 100) throw new InvalidOperationException($"The row of edits tries too little: never {string.Join(", ", never)}; {problems} problems, {refused} refused, {inspected} times a card in the Inspector.");
        Console.WriteLine($"  the same as a full check after each of {done.Values.Sum()} edits, {problems} problems, {inspected} times a card in the Inspector: {string.Join(", ", done.Select(item => $"{item.Key} {item.Value}"))}");
    }

    private static readonly string[] Kinds = ["Float", "Clamp", "Add", "NamedRerouteDeclaration", "NamedRerouteUsage", "Select", "ComposeVector3", "CpuParticle", "GraphGroup", "SpawnableGroup", "Comment", "Reroute", "FloatFCurve", "Delay", "Delay"];

    private static readonly (string Name, Action<GraphWorkspaceViewModel, Random> Edit)[] Ways =
    [
        ("node", Make), ("node", Make), ("node", Make), ("node", Make),
        ("wire", Wire), ("wire", Wire), ("wire", Wire), ("wire", Wire), ("wire", Wire),
        ("value", Value), ("value", Value), ("value", Value),
        ("formula", (graph, random) => WithFormula(graph, random, Pick(random, "1 + time", "sin(time) * 2", "a + 1", "wind * 2", "no such (", "b.value"))),
        ("formula", (graph, random) => WithFormula(graph, random, Pick(random, "1 + time", "a * b", "max(time, a)"))),
        ("formula", (graph, random) => WithFormula(graph, random, Pick(random, "1 + time", "sin(time) * 3", "max(time, 2)"))), ("formula", (graph, random) => WithFormula(graph, random, Pick(random, "time", "cos(time) + 2"))),
        ("in an open group", InsideAGroup), ("in an open group", InsideAGroup), ("in an open group", InsideAGroup),
        ("there and back", (graph, random) =>
        {
            var turns = random.Next(1, 5);
            for (var turn = 0; turn < turns; turn++) graph.History.Undo();
            for (var turn = random.Next(2); turn < turns; turn++) graph.History.Redo();
        }),
        ("select", (graph, random) => graph.SelectNode(Node(graph, random))), ("select", (graph, random) => graph.SetSelection([Node(graph, random), Node(graph, random)])),
        ("name", (graph, random) => graph.RenameNode(Node(graph, random), Pick(random, "a", "b", "wind", "time", " "))),
        ("move", (graph, random) => graph.MoveNode(Node(graph, random), random.Next(2000), random.Next(2000))),
        ("lock", (graph, random) => { var node = Node(graph, random); graph.SetNodeLocked(node, !node.IsLocked); }),
        ("delete", (graph, random) => graph.DeleteNodes([Node(graph, random)])),
        ("cut wire", (graph, random) =>
        {
            // Those that somebody sees.
            var wires = graph.Connections.Where(wire => !wire.Source.IsExpressionNode && !wire.Target.IsExpressionNode && wire.Target.ConstantKind is null).ToArray();
            if (wires.Length > 0) graph.DisconnectConnection(wires[random.Next(wires.Length)]);
        }),
        ("two in one step", (graph, random) => graph.History.RunCompound("two", () => { Make(graph, random); graph.MoveNode(Node(graph, random), random.Next(2000), 50); })),
        ("the third fails", (graph, random) =>
        {
            var before = graph.CreateSnapshot();
            try
            {
                graph.History.RunCompound("three", () =>
                {
                    Make(graph, random);
                    graph.MoveNode(Node(graph, random), random.Next(2000), 70);
                    throw new InvalidOperationException("the third");
                });
            }
            catch (InvalidOperationException error) when (error.Message == "the third") { }
            if (!GraphSnapshot.ContentEquals(before, graph.CreateSnapshot())) throw new NotSupportedException("After a step that failed the document is another.");
        }),
        ("whole document", (graph, _) =>
        {
            var before = graph.CreateSnapshot();
            graph.ExecuteEdit(new ReplaceGraphSnapshotCommand(graph, before, before with { FixedStepMaxSteps = before.FixedStepMaxSteps == 4 ? 5 : 4 }, "steps") { Canvas = [.. graph.GraphPath] });
        }),
        // A wire whose types do not fit, and a card that does nothing here.
        ("wrong wire", (graph, random) =>
        {
            var (wide, add) = (Of("FloatX2"), Of("Add"));
            graph.PasteSnapshot(new([wide, add], [new(wide.Id, add.Id, "a")]), random.Next(2000), 400);
        }),
        ("card out of place", (graph, random) => graph.PasteSnapshot(new([Of("ImageAbs")], []), random.Next(2000), 800)),
        ("undo", (graph, _) => graph.History.Undo()), ("undo", (graph, _) => graph.History.Undo()), ("undo", (graph, _) => graph.History.Undo()),
        ("redo", (graph, _) => graph.History.Redo()), ("redo", (graph, _) => graph.History.Redo()), ("redo", (graph, _) => graph.History.Redo()),
        ("node", (graph, random) => { if (Groups(graph) is { Length: > 0 } groups) graph.EnterGraph(groups[random.Next(groups.Length)]); }),
        ("node", (graph, _) => graph.NavigateToGraph(Math.Max(0, graph.GraphPath.Count - 1)))
    ];

    private static GraphNodeSnapshot Of(string kind) => GraphNodeDefinition.Find(new(kind)) is { } definition ? new(Guid.NewGuid(), definition.Kind, kind, 0, 0, definition.PortType, definition.PortCategory) : throw new InvalidOperationException(kind);
    // The card of the group shows its graph, and somebody works there while the graph around stays open.
    private static void InsideAGroup(GraphWorkspaceViewModel graph, Random random)
    {
        if (Groups(graph) is not { Length: > 0 } groups) return;
        var inside = graph.OpenInlineGraph(groups[random.Next(groups.Length)]);
        Make(inside, random);
        if (random.Next(2) == 0) Value(inside, random);
        else Wire(inside, random);
        if (!Seen(inside).SequenceEqual(Seen(Anew(inside)))) throw new NotSupportedException($"In a group: {string.Join(" | ", Seen(inside))}{Environment.NewLine}not {string.Join(" | ", Seen(Anew(inside)))}");
    }

    private static GraphNodeViewModel[] Groups(GraphWorkspaceViewModel graph) => [.. graph.Nodes.Where(node => node.Definition.Kind == GraphNodeKind.GraphGroup || node.Definition.Kind == GraphNodeKind.SpawnableGroup)];

    private static string Pick(Random random, params string[] of) => of[random.Next(of.Length)];
    private static GraphNodeViewModel Node(GraphWorkspaceViewModel graph, Random random) =>
        graph.Nodes.Where(node => !node.IsExpressionNode).ToArray() is { Length: > 0 } nodes ? nodes[random.Next(nodes.Length)] : throw new InvalidOperationException("No node.");
    private static void Make(GraphWorkspaceViewModel graph, Random random) => graph.CreateNode(new(Kinds[random.Next(Kinds.Length)]), random.Next(2000), random.Next(2000));

    private static void Wire(GraphWorkspaceViewModel graph, Random random)
    {
        for (var turn = 0; turn < 8; turn++)
        {
            var (from, to) = (Node(graph, random), Node(graph, random));
            string? One(IEnumerable<string>? ports) => ports?.ToArray() is { Length: > 0 } ids ? ids[random.Next(ids.Length)] : null;
            if (graph.TryConnectNodes(from, to, out _, targetPortId: One(to.Definition.InputPorts?.Select(port => port.Id)), sourcePortId: One(from.Definition.OutputPorts?.Select(port => port.Id)))) return;
        }
    }

    private static void Value(GraphWorkspaceViewModel graph, Random random)
    {
        var node = Node(graph, random);
        if (node.Definition.Parameters.Where(item => item.Type is "float" or "bool" or "string").ToArray() is not { Length: > 0 } values) return;
        var value = values[random.Next(values.Length)];
        graph.SetParameter(node, value.Id, value.Type switch
        {
            "float" => JsonSerializer.SerializeToElement(random.Next(-3, 50) * .5), "bool" => JsonSerializer.SerializeToElement(random.Next(2) == 0),
            _ => JsonSerializer.SerializeToElement(Pick(random, "wind", "a", ""))
        });
    }

    private static void WithFormula(GraphWorkspaceViewModel graph, Random random, string text)
    {
        var node = Node(graph, random);
        if (node.RowParameters.Where(value => graph.TakesFormula(node, value)).ToArray() is { Length: > 0 } values) graph.SetFormula(node, values[random.Next(values.Length)], text);
    }

    /// <summary>The same document and the same open graph, in a workspace that has seen nothing before.</summary>
    private static GraphWorkspaceViewModel Anew(GraphWorkspaceViewModel graph)
    {
        var anew = new GraphWorkspaceViewModel(new UndoRedoManager());
        anew.InitializeFromSnapshot(graph.CreateSnapshot());
        foreach (var id in graph.GraphPath)
            if (!anew.EnterGraph(anew.GetNode(id))) throw new InvalidOperationException("The graph does not open.");
        return anew;
    }

    private static string[] Inspector(NodePropertiesPaneViewModel pane) =>
        [$"inspector {pane.InspectorNode?.Id} {pane.InspectorNodeName} {pane.InspectorNodeType}",
            .. pane.VisibleParameters.Select(row => $"inspector row {row.Id} {row.ValueText} {row.HasConnection} {row.IsEnabled} {row.IsInUse} {row.IsFormula} {row.FormulaText}")];

    /// <summary>All that the look through the graph leaves on its cards, and the list of problems.</summary>
    private static string[] Seen(GraphWorkspaceViewModel graph)
    {
        static string Ports(IEnumerable<object>? ports) => ports is null ? "-" : string.Join(",", ports);
        return
        [
            .. graph.Nodes.Select(node => $"{node.Name} {node.Id} {node.Definition.Kind.Value} {node.Definition.PortType} in {Ports(node.Definition.InputPorts)} out {Ports(node.Definition.OutputPorts)} says '{node.DiagnosticText}' note '{node.CardNote}' " +
                $"pins {string.Join(",", node.VisibleInputPorts.Select(port => port.Id))} > {string.Join(",", node.VisibleOutputPorts.Select(port => port.Id))} values {string.Join(",", node.InlineParameters.Select(row => $"{row.Id}={row.ValueText} {row.HasConnection} {row.IsInUse} {row.IsFormula} {row.FormulaText}"))} rows {node.VisibleInlineParameters.Count} at {node.X} {node.Y} wide {node.RenderedWidth} " +
                $"card {string.Join(",", node.CardInputs.Select(row => row is GraphInputPortItem pin ? $"{pin.Port.Id} {pin.Port.PortType} '{pin.DisplayName}' '{pin.GroupHeader}' {pin.Parameter?.ValueText}" : row))} > {string.Join(",", node.VisibleOutputPorts)} " +
                $"game {node.RunsGameCode} drawn {node.IsNotDrawn} {node.HasNotDrawnMark} {node.NotDrawnText} of {node.ExpressionOwner}"),
            .. graph.Connections.Select(wire => $"wire {wire.Source.Id} {wire.SourcePortId} {wire.Target.Id} {wire.TargetPortId}: {wire.SignalOrder} of {wire.SignalOrderCount}").Order(StringComparer.Ordinal),
            .. graph.ExpressionInputWires.Select(wire => $"input {wire.SourceNode.Id} {wire.SourcePortId} {wire.OwnerNode.Id} {wire.OwnerPortId}").Order(StringComparer.Ordinal),
            .. graph.TypeProblems.Select(problem => $"{problem.Node.Id}: {problem.Message}")
        ];
    }

    // What was read of a node before is given again while it is the same.
    private static void ReadsItsNodes(GraphWorkspaceViewModel graph, string when)
    {
        var level = graph.CreateCurrentSnapshot();
        foreach (var (node, read) in graph.Nodes.Zip(level.Nodes))
            if (node.Id != read.Id || node.Name != read.Name || !node.X.Equals(read.X) || !node.Y.Equals(read.Y) || !ReferenceEquals(node.Parameters, read.Parameters) || !ReferenceEquals(node.Curve, read.Curve) ||
                !ReferenceEquals(node.ChildGraph, read.ChildGraph) || node.ExpressionOwner != read.ExpressionOwner || node.ReadsParameter != read.ReadsParameter || node.ConstantKind != read.ConstantKind)
                throw new InvalidOperationException($"{when}: '{node.Name}' was read as it was before.");
        if (graph.Nodes.Count != level.Nodes.Count || !graph.Connections.Select(wire => new GraphConnectionSnapshot(wire.Source.Id, wire.Target.Id, wire.TargetPortId, wire.SourcePortId)).SequenceEqual(level.Connections))
            throw new InvalidOperationException($"{when}: the wires were read as they were before.");
    }
}
