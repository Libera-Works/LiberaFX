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
        Console.WriteLine("Dividing a graph: names, readers, Signals, loose cards, formulas, by hand, by the AI tool, refusals and Undo passed.");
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
        var (reader, left, right) = (Card("CpuParticleAttributesInput", "Particle"), Card("SubtractScalar", "Left"), Card("SubtractScalar", "Right"));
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
        JsonElement Divide(params LiberaFxMcpGraphBlock[] blocks) => JsonDocument.Parse(LiberaFxMcpTools.DivideGraph(provider, blocks).GetAwaiter().GetResult()).RootElement;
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
        string Create() => LiberaFxMcpTools.CreateNode(provider, "Add").GetAwaiter().GetResult();
        for (var count = graph.Nodes.Count + 1; count <= 16; count++)
            Require(Create().Contains("libera_graph_divide", StringComparison.Ordinal) == (count == 15), $"The hint comes at 15 cards, not at {count}.");
    }

    private static void Require(bool value, string message) { if (!value) throw new InvalidOperationException(message); }
}
