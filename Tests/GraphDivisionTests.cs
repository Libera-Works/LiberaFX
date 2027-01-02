using System.Text.Json;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Mcp;
using LiberaFx.Services.Project;
using LiberaFx.Models.Commands;
using LiberaFx.ViewModels.Graph;

namespace LiberaFx.Tests;

/// <summary>#358: a graph is divided by the frames that are drawn. No wire goes from frame to frame, and it calculates what it did.</summary>
internal static class GraphDivisionTests
{
    public static void Run()
    {
        Values();
        Readers();
        Signals();
        ByHand();
        ByTool();
        IntoGroup();
        IntoGroupByName();
        IntoGroupRefused();
        IntoGroupSameMeaning();
        Console.WriteLine("Dividing a graph: names, readers, Signals, loose cards, formulas, by hand, by the AI tool, refusals and Undo passed; cards into a group: pins, names, refusals, Undo and the same values.");
    }

    // What every end of a graph is made of, written out, without the way the values take. Two graphs with the same text calculate the same.
    internal static string Meaning(GraphSnapshot graph)
    {
        var byId = graph.Nodes.ToDictionary(node => node.Id);
        var into = graph.Connections.ToLookup(wire => wire.TargetNodeId);
        var names = graph.Nodes.Where(node => node.Kind.Value == "NamedRerouteDeclaration").ToDictionary(Name);
        var known = new Dictionary<Guid, string>();
        bool Way(GraphNodeSnapshot node) => GraphDivision.IsNamed(node) || node.Kind.Value == "Reroute" || node.Kind == GraphNodeKind.Comment;
        string Of(Guid id)
        {
            if (known.TryGetValue(id, out var text)) return text;
            var node = byId[id];
            return known[id] = $"{node.Kind.Value}/{node.Name}/{JsonSerializer.Serialize(node.Parameters)}({string.Join(",", into[id].Select(wire => $"{wire.TargetPortId}={From(wire)}").Order(StringComparer.Ordinal))})";
        }
        string From(GraphConnectionSnapshot wire)
        {
            var source = byId[wire.SourceNodeId];
            if (source.Kind.Value == "NamedRerouteUsage" && names.TryGetValue(Name(source), out var declaration)) return From(into[declaration.Id].Single());
            if (source.Kind.Value == "Reroute" && into[source.Id].SingleOrDefault() is { } before) return From(before);
            return Of(source.Id) + "." + wire.SourcePortId;
        }
        var passed = graph.Nodes.Where(node => !Way(node)).Select(node => node.Id).ToHashSet();
        var used = graph.Connections.Select(wire => wire.SourceNodeId).ToHashSet();
        return string.Join("\n", passed.Where(id => !used.Contains(id)).Select(Of).Order(StringComparer.Ordinal));
    }

    internal static string Name(GraphNodeSnapshot node) => node.Parameters?.FirstOrDefault(value => value.Id == "name")?.Value.GetString() ?? "";

    private static GraphNodeSnapshot Card(string type, string name, double x = 0, double y = 0)
    {
        var definition = GraphNodeDefinition.All.First(item => item.TypeName == type || item.Kind.Value == type);
        return new(Guid.NewGuid(), definition.Kind, name, x, y, definition.PortType, definition.PortCategory);
    }

    private static void Same(GraphSnapshot before, GraphSnapshot after, IReadOnlyDictionary<Guid, Guid> inside)
    {
        Require(Meaning(before) == Meaning(after), "The divided graph must calculate what it did.");
        Require(after.Connections.All(wire => !inside.TryGetValue(wire.SourceNodeId, out var from) || !inside.TryGetValue(wire.TargetNodeId, out var to) || from == to), "No wire goes from frame to frame.");
        var drawn = SnapshotLayout.Frames(after.Nodes, after.Connections);
        Require(inside.All(pair => drawn.TryGetValue(pair.Key, out var frame) && frame == pair.Value) && !SnapshotLayout.Problems(after.Nodes, after.Connections).Any(),
            "Every card stands in its frame, and none on another.");
    }

    private static void Values()
    {
        var (a, b, first, second, third, loose) = (Card("Float", "Speed"), Card("Float", "Speed"), Card("Add", "First"), Card("Add", "Second"), Card("Add", "Third"), Card("Add", "Loose"));
        var (one, two, three) = (Card("Comment", "One", 0, 0), Card("Comment", "Two", 0, 10), Card("Comment", "Three", 0, 20));
        GraphSnapshot graph = new([a, b, first, second, third, loose, one, two, three],
            [new(a.Id, first.Id, "a"), new(b.Id, first.Id, "b"), new(a.Id, second.Id, "a"), new(b.Id, second.Id, "b"), new(a.Id, third.Id, "a"), new(first.Id, third.Id, "b"), new(second.Id, loose.Id, "a")]);
        Dictionary<Guid, Guid> frames = new() { [a.Id] = one.Id, [b.Id] = one.Id, [first.Id] = one.Id, [second.Id] = two.Id, [third.Id] = three.Id };
        var divided = GraphDivision.Divide(graph, frames, [], true, out var inside);
        Same(graph, divided, inside);
        var declared = divided.Nodes.Where(node => node.Kind.Value == "NamedRerouteDeclaration").Select(Name).Order(StringComparer.Ordinal);
        Require(declared.SequenceEqual(["First", "Speed", "Speed 2"]) && divided.Nodes.Count(node => node.Kind.Value == "NamedRerouteUsage") == 4,
            "A value has one name, each frame takes it once, and two values of one name get two.");
        Require(!inside.ContainsKey(loose.Id) && divided.Connections.Any(wire => wire.SourceNodeId == second.Id && wire.TargetNodeId == loose.Id), "A card outside the frames keeps its wire.");

        // Dividing again changes nothing; a name that a value has already is used, and a use that stands in the wrong frame goes to the right one.
        var again = GraphDivision.Divide(divided, inside, [], true, out var still);
        Require(again.Nodes.Count == divided.Nodes.Count && again.Connections.Count == divided.Connections.Count && Meaning(again) == Meaning(graph), "A divided graph stays as it is.");
        var usage = divided.Nodes.First(node => node.Kind.Value == "NamedRerouteUsage" && Name(node) == "First");
        var moved = GraphDivision.Divide(divided, inside.ToDictionary(pair => pair.Key, pair => pair.Key == usage.Id ? two.Id : pair.Value), [], true, out still);
        Same(graph, moved, still);
        Require(moved.Nodes.Count(node => node.Kind.Value == "NamedRerouteUsage") == 4, "No idle use of a name is left.");
    }

    private static void Readers()
    {
        var (reader, left, right) = (Card("CpuParticleAttributesInput", "Particle"), Card("Subtract", "Left"), Card("Subtract", "Right"));
        var (one, two, three) = (Card("Comment", "One", 0, 0), Card("Comment", "Two", 0, 10), Card("Comment", "Three", 0, 20));
        var other = Card("Float", "Other");
        GraphSnapshot graph = new([reader, other, left, right, one, two, three],
            [new(reader.Id, left.Id, "a", "age"), new(reader.Id, left.Id, "b", "life"), new(reader.Id, right.Id, "a", "age"), new(other.Id, right.Id, "b")]);
        var divided = GraphDivision.Divide(graph, new Dictionary<Guid, Guid> { [reader.Id] = one.Id, [other.Id] = one.Id, [left.Id] = two.Id, [right.Id] = three.Id }, [], true, out var inside);
        Same(graph, divided, inside);
        Require(divided.Nodes.Count(node => node.Kind == reader.Kind) == 2 && divided.Nodes.All(node => node.Id != reader.Id) &&
            divided.Nodes.Count(node => node.Kind.Value == "NamedRerouteDeclaration") == 1, "The particle is read in each frame that needs it, once, and not where nothing uses it.");
    }

    private static void Signals()
    {
        var (start, group) = (Card("OnStart", "Start"), Card("SpawnableGroup", "Group"));
        var (one, two) = (Card("Comment", "One", 0, 0), Card("Comment", "Two", 0, 10));
        GraphSnapshot graph = new([start, group, one, two], [new(start.Id, group.Id, "spawn", "then")]);
        var divided = GraphDivision.Divide(graph, new Dictionary<Guid, Guid> { [start.Id] = one.Id, [group.Id] = two.Id }, [], true, out _);
        Require(divided.Connections.SequenceEqual(graph.Connections) && divided.Nodes.Count == 4, "A Signal goes by wire.");
    }

    // Frames around selected cards and one command, as a person does it; with a formula in a card.
    private static void ByHand()
    {
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        var made = graph.CreateNode(GraphNodeKind.Float, 80, 80);
        var sum = graph.CreateNode(GraphNodeKind.Add, 900, 80);
        var end = graph.CreateNode(GraphNodeKind.Add, 1700, 80);
        Require(graph.TryConnectNodes(made, sum, out _, "a") && graph.TryConnectNodes(sum, end, out _, "a") && graph.TryConnectNodes(made, end, out _, "b"), "Fixture wiring failed.");
        graph.SetFormula(graph.GetNode(sum.Id), graph.GetNode(sum.Id).RowParameters.First(value => value.Id == "b"), "2 * 3 + 1");
        Require(!graph.CanDivideByFrames, "Without frames there is nothing to divide by.");
        try { graph.DivideIntoBlocks(); throw new InvalidOperationException("A graph without frames was divided."); }
        catch (InvalidOperationException reason) when (reason.Message.Contains("Add comment", StringComparison.Ordinal)) { }
        foreach (var id in new[] { made.Id, sum.Id, end.Id })
        {
            graph.SelectNode(graph.GetNode(id));
            graph.CreateCommentAroundSelection(0, 0);
        }
        Require(graph.CanDivideByFrames, "Three frames with a card each can divide the graph.");
        var before = graph.CreateSnapshot();
        var blocks = graph.DivideIntoBlocks();
        var after = graph.CreateSnapshot();
        Require(blocks.Frames.Count == 3 && blocks.Names.Count == 2 && blocks.Outside == 0 && Meaning(before) == Meaning(after), "Three parts, two values by name, the same result.");
        Require(graph.FormulaOf(graph.GetNode(sum.Id), graph.GetNode(sum.Id).RowParameters.First(value => value.Id == "b"))?.Whole == "2 * 3 + 1", "The formula is still in its card.");
        Require(graph.History.Undo() && GraphSnapshot.ContentEquals(before, graph.CreateSnapshot()) && graph.History.Redo() && GraphSnapshot.ContentEquals(after, graph.CreateSnapshot()), "Dividing is one undo step.");
    }

    private static void ByTool()
    {
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        var provider = new ActiveGraphProvider(graph);
        var cards = Enumerable.Range(0, 4).Select(index => graph.CreateNode(GraphNodeKind.Add, index * 400, 80)).ToArray();
        for (var index = 1; index < cards.Length; index++) Require(graph.TryConnectNodes(cards[index - 1], cards[index], out _, "a"), "Fixture wiring failed.");
        var before = graph.CreateSnapshot();
        string Id(int index) => cards[index].Id.ToString();
        JsonElement Divide(params LiberaFxMcpGraphBlock[] blocks) => JsonDocument.Parse(Pump(LiberaFxMcpTools.DivideGraph(provider, blocks))).RootElement;
        var made = Divide(new("In", [Id(0), Id(1)], "What comes in."), new("Out", [Id(2)]));
        Require(made.GetProperty("frames").EnumerateArray().Select(frame => frame.GetProperty("title").GetString()).SequenceEqual(["In", "Out"]) &&
            made.GetProperty("values").GetArrayLength() == 1 && made.GetProperty("outside").GetInt32() == 1, "The answer names the frames, the values between them and the cards outside.");
        Require(Meaning(before) == Meaning(graph.CreateSnapshot()), "The tool keeps what the graph calculates.");
        var kept = graph.CreateSnapshot();
        foreach (var wrong in new LiberaFxMcpGraphBlock[][] { [new("", [Id(3)])], [new("Empty", [])], [new("Twice", [Id(3)]), new("Again", [Id(3)])], [new("Unknown", [Guid.NewGuid().ToString()])] })
            try { Divide(wrong); throw new InvalidOperationException($"Block '{wrong[0].Title}' was taken."); }
            catch (ModelContextProtocol.McpException) { Require(GraphSnapshot.ContentEquals(kept, graph.CreateSnapshot()), "A refused division changed the graph."); }
        Require(graph.History.Undo() && GraphSnapshot.ContentEquals(before, graph.CreateSnapshot()), "The division of the tool is one undo step.");

        // A graph that grows card by card is told at 15 cards.
        string Create() => Pump(LiberaFxMcpTools.CreateNode(provider, "Add"));
        for (var count = graph.Nodes.Count + 1; count <= 16; count++)
            Require(Create().Contains("libera_graph_divide", StringComparison.Ordinal) == (count == 15), $"The hint comes at 15 cards, not at {count}.");
    }

    // "Group selected nodes" with wires to the cards around: each value in or out is one pin.
    private static void IntoGroup()
    {
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        GraphNodeViewModel Make(string kind, string name, double x)
        {
            var node = graph.CreateNode(new(kind), x, 80);
            node.Name = name;
            return node;
        }
        var (speed, first, second, one, other) = (Make("Float", "Speed", 0), Make("Clamp", "First", 300), Make("Max", "Second", 600), Make("Clamp", "One", 900), Make("Clamp", "Other", 900));
        void Wire(GraphNodeViewModel from, GraphNodeViewModel to, string pin) => Require(graph.TryConnectNodes(from, to, out var problem, targetPortId: pin), $"{from.Name} to {to.Name}: {problem}");
        Wire(speed, first, "a"); Wire(speed, second, "b"); Wire(first, second, "a"); Wire(second, one, "a"); Wire(second, other, "a");
        var before = graph.CreateSnapshot();
        graph.SetSelection([first, second]);
        Require(graph.GroupSelection(), "Cards with wires to others do not go into a group: " + graph.ConnectionStatus);
        var group = graph.Nodes.Single(node => node.IsGraphGroup);
        Require(graph.SelectedNode == group && group.Definition.InputPorts!.Select(pin => pin.Name).SequenceEqual(["Speed"]) && group.Definition.OutputPorts!.Select(pin => pin.Name).SequenceEqual(["Second"]),
            "A value that two cards read, and one that two cards outside read, is one pin each, with the name of its card.");
        var after = graph.CreateSnapshot();
        Require(after.Connections.Count == 3 && after.Connections.Count(wire => wire.SourceNodeId == group.Id) == 2 && after.Nodes.Count == 4 && group.ChildGraph!.Nodes.Count == 4 && group.ChildGraph.Connections.Count == 4,
            "The wires of the group.");
        Require(!SnapshotLayout.Problems(group.ChildGraph.Nodes, group.ChildGraph.Connections).Any(), "The pins stand on the cards.");
        Require(graph.History.Undo() && GraphSnapshot.ContentEquals(before, graph.CreateSnapshot()) && graph.History.Redo() && GraphSnapshot.ContentEquals(after, graph.CreateSnapshot()), "Grouping is one undo step.");
    }

    // A name ends at the border of a group, so its value comes in, or goes out, by a pin with that name.
    private static void IntoGroupByName()
    {
        GraphNodeSnapshot Named(string type, string name) => Card(type, name) with { Parameters = [new("name", "string", JsonSerializer.SerializeToElement(name))] };
        var (source, give, take, inside, giveOut, takeOut, end) = (Card("Float", "A number"), Named("NamedRerouteDeclaration", "Speed"), Named("NamedRerouteUsage", "Speed"), Card("Add", "Sum"),
            Named("NamedRerouteDeclaration", "Total"), Named("NamedRerouteUsage", "Total"), Card("Add", "End"));
        var frame = Card("Comment", "Two sums");
        GraphSnapshot graph = new([source, give, take, inside, giveOut, takeOut, end, frame],
            [new(source.Id, give.Id, "value"), new(take.Id, inside.Id, "a"), new(take.Id, inside.Id, "b"), new(inside.Id, giveOut.Id, "value"), new(takeOut.Id, end.Id, "a")]);
        var grouped = SelectedCards.Group(graph, [take.Id, inside.Id, giveOut.Id, frame.Id], null, out var id);
        var card = grouped.Nodes.Single(node => node.Id == id);
        string[] Pins(Func<GraphNodeKind, bool> side) => [.. card.ChildGraph!.Nodes.Where(node => side(node.Kind)).Select(node => node.Name)];
        Require(card.Name == "Two sums" && Pins(GroupBoundarySchema.IsInput).SequenceEqual(["Speed"]) && Pins(GroupBoundarySchema.IsOutput).SequenceEqual(["Total"]), "The pins have the names of the values, and the group that of its frame.");
        Require(!card.ChildGraph!.Nodes.Any(GraphDivision.IsNamed) && grouped.Connections.Any(wire => wire.SourceNodeId == id && wire.TargetNodeId == giveOut.Id) &&
            grouped.Connections.Any(wire => wire.SourceNodeId == source.Id && wire.TargetNodeId == id), "No half of a name is left in the group.");
    }

    private static void IntoGroupRefused()
    {
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        var cards = Enumerable.Range(0, 3).Select(index => graph.CreateNode(GraphNodeKind.Add, index * 400, 80)).ToArray();
        cards[1].Name = "In the middle";
        for (var index = 1; index < cards.Length; index++) Require(graph.TryConnectNodes(cards[index - 1], cards[index], out _, "a"), "Fixture wiring failed.");
        var before = graph.CreateSnapshot();
        graph.SetSelection([cards[0], cards[2]]);
        Require(!graph.GroupSelection() && graph.ConnectionStatus.Contains("'In the middle' stands between", StringComparison.Ordinal) && GraphSnapshot.ContentEquals(before, graph.CreateSnapshot()),
            "A group around a card that stays outside would need its own value: " + graph.ConnectionStatus);
        // The same way, by a name.
        GraphNodeSnapshot Named(string type) => Card(type, "Way") with { Parameters = [new("name", "string", JsonSerializer.SerializeToElement("Way"))] };
        var (first, give, take, middle, last) = (Card("Add", "First"), Named("NamedRerouteDeclaration"), Named("NamedRerouteUsage"), Card("Add", "Middle"), Card("Add", "Last"));
        GraphSnapshot named = new([first, give, take, middle, last], [new(first.Id, give.Id, "value"), new(take.Id, middle.Id, "a"), new(middle.Id, last.Id, "a")]);
        try { SelectedCards.Group(named, [first.Id, last.Id], null, out _); throw new InvalidDataException("A circle by a name was made."); }
        catch (InvalidOperationException) { }
    }

    // In a real effect: what a stage calculates goes into a group with its formulas, and the same is made of the same.
    private static void IntoGroupSameMeaning()
    {
        using var stream = File.OpenRead(Path.Combine(AppContext.BaseDirectory, "Assets", "Samples", "CpuToonSmoke.lfxproj"));
        var effect = Task.Run(() => ProjectDocumentReader.LoadAsync(stream)).GetAwaiter().GetResult().Graph;
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        graph.InitializeFromSnapshot(effect);
        var smoke = effect.Nodes.Single(node => node.Name == "Smoke");
        var stage = smoke.ChildGraph!.Nodes.Single(node => node.Name == "Update");
        var inner = stage.ChildGraph!.Nodes.Single(node => node.Name == "Size");
        graph.NavigateToNode([smoke.Id, stage.Id, inner.Id], Guid.Empty, false);
        var frame = graph.Nodes.Single(node => node.IsComment && node.Name == "Its own size");
        var held = SnapshotLayout.Frames(inner.ChildGraph!.Nodes, inner.ChildGraph.Connections);
        graph.SetSelection([frame, .. graph.Nodes.Where(node => held.TryGetValue(node.Id, out var into) && into == frame.Id)]);
        Require(graph.GroupSelection() && graph.SelectedNode?.Name == "Its own size", "The cards of a frame go into a group: " + graph.ConnectionStatus);
        var after = graph.CreateSnapshot();
        var level = after.Nodes.Single(node => node.Id == smoke.Id).ChildGraph!.Nodes.Single(node => node.Id == stage.Id).ChildGraph!.Nodes.Single(node => node.Id == inner.Id).ChildGraph!;
        Require(level.Nodes.Count(node => node.Kind == GraphNodeKind.GraphGroup) == 1 && Meaning(Flat(level)) == Meaning(Flat(inner.ChildGraph)), "The group gives another value than its cards.");
        Require(CodeTextTests.Compile(after).Count == CodeTextTests.Compile(effect).Count, "The effect with the group does not convert.");
    }

    // Groups taken away: a pin is a dot on the wire.
    private static GraphSnapshot Flat(GraphSnapshot graph)
    {
        var (nodes, wires) = (new List<GraphNodeSnapshot>(), new List<GraphConnectionSnapshot>());
        GraphNodeSnapshot Dot(GraphNodeSnapshot node) => GroupBoundarySchema.IsInput(node.Kind) || GroupBoundarySchema.IsOutput(node.Kind) ? node with { Kind = new("Reroute") } : node;
        foreach (var node in graph.Nodes)
            if (node.Kind == GraphNodeKind.GraphGroup) { nodes.AddRange(node.ChildGraph!.Nodes.Select(Dot)); wires.AddRange(node.ChildGraph.Connections); }
            else nodes.Add(node);
        Guid Pin(Guid card, string? port) => graph.Nodes.Single(node => node.Id == card) is { ChildGraph: { } child }
            ? child.Nodes.Single(node => GroupBoundarySchema.InputPortId(node.Id) == port || GroupBoundarySchema.OutputPortId(node.Id) == port).Id : card;
        wires.AddRange(graph.Connections.Select(wire => wire with { SourceNodeId = Pin(wire.SourceNodeId, wire.SourcePortId), TargetNodeId = Pin(wire.TargetNodeId, wire.TargetPortId) }));
        return new(nodes, wires);
    }

    // The tools work on the thread of the window, which is this one.
    private static string Pump(Task<string> task)
    {
        while (!task.IsCompleted) { Avalonia.Threading.Dispatcher.UIThread.RunJobs(); Thread.Yield(); }
        return task.GetAwaiter().GetResult();
    }

    private static void Require(bool value, string message) { if (!value) throw new InvalidOperationException(message); }
}
