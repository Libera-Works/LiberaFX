using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.ViewModels.Graph;

namespace LiberaFx.Tests;

// #469 the stage Connect (docs/design/constraint-domain.md §13): any number of Topologies and Constraints, run from top to
// bottom; a Constraint links with a ◆ above it.
public static partial class ConstraintTests
{
    private static void VerifyConnect()
    {
        VerifyConnectErrors();
        VerifyConnectEdits();
        using var native = new Native();
        VerifyTwoConstraints(native);
        VerifyBreaksOfTwo(native);
    }

    private static GraphNodeSnapshot SystemOf(GraphSnapshot graph) => graph.Nodes.Single(node => CpuParticleSchema.IsContainer(node.Kind));

    /// <summary>The graph with one more Constraint at the end, a copy of the first one's cards with other settings.</summary>
    private static GraphSnapshot WithSecond(GraphSnapshot graph, GraphNodeSnapshot[] shapes, params (string Id, string Type, object Value)[] values) =>
        EditConnect(graph, system =>
        {
            var added = ParticleConnect.Add(system, GraphLayers.ParticleConstraintKind, out var card);
            var solver = ParticleConnect.Solver(ParticleConnect.Constraints(system).First())! with { Id = Guid.NewGuid() };
            solver = solver with { Parameters = [.. (solver.Parameters ?? []).Where(p => values.All(v => v.Id != p.Id)), .. values.Select(v => Parameter(v.Id, v.Type, v.Value))] };
            var chain = shapes.Append(solver).ToArray();
            return ParticleConnect.WithGraph(added, card.Id,
                new GraphSnapshot(chain, [.. chain.Skip(1).Select((node, index) => new GraphConnectionSnapshot(chain[index].Id, node.Id, "shapes"))]));
        });

    /// <summary>The particle with other settings in its first Constraint.</summary>
    private static GraphNodeSnapshot WithSolver(GraphNodeSnapshot system, params (string Id, string Type, object Value)[] values)
    {
        var card = ParticleConnect.Constraints(system).First();
        var solver = ParticleConnect.Solver(card)!;
        return ParticleConnect.WithGraph(system, card.Id, card.ChildGraph! with
        {
            Nodes = card.ChildGraph.Nodes.Select(node => node.Id != solver.Id ? node : node with
                { Parameters = [.. (node.Parameters ?? []).Where(p => values.All(v => v.Id != p.Id)), .. values.Select(v => Parameter(v.Id, v.Type, v.Value))] }).ToArray()
        });
    }

    private static void VerifyConnectErrors()
    {
        var rope = Rope();
        var cards = ParticleConnect.Cards(SystemOf(rope));
        Require(cards.Select(card => card.Kind).SequenceEqual([GraphLayers.ParticleTopologyKind, GraphLayers.ParticleConstraintKind]), "The rope's Topology is above its Constraint.");
        var below = EditConnect(rope, system => ParticleConnect.Move(system, cards[0].Id, 1));
        Reject(below, $"◆ {RopeTopology} is below. A Constraint uses only the Topologies above it");
        Require(ParticleConnect.Check(SystemOf(below), cards[1]) == (ParticleConnect.Problem.Below, RopeTopology), "The card says that its ◆ is below.");
        var repaired = EditConnect(below, system => ParticleConnect.MoveTopologyUp(system, cards[1].Id));
        Require(SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(repaired)).SequenceEqual(SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(rope))),
            "Moving the Topology up gives the effect of before.");
        var alone = EditConnect(rope, system => ParticleConnect.Remove(system, cards[0].Id));
        Reject(alone, "needs links. Put a Topology above it");
        var added = EditConnect(alone, system => ParticleConnect.AddTopologyAbove(system, cards[1].Id, []));
        SpawnableGroupPackage.Compile(added);
        Require(ParticleConnect.Check(SystemOf(added), ParticleConnect.Constraints(SystemOf(added)).Single()).Problem == ParticleConnect.Problem.None &&
            ParticleConnect.Cards(SystemOf(added)).Count == 2, "A Topology above the Constraint gives it its links.");
        var trail = SystemOf(Rope(rule: TopologyLayer.TrailKind));
        Require(ParticleConnect.Check(trail, ParticleConnect.Constraints(trail).Single()) == (ParticleConnect.Problem.NoPairs, RopeTopology), "A Trail gives no links.");
        // Two Topologies, two Constraints: the second one sees both, the nearest first.
        var second = EditConnect(rope, system => ParticleConnect.Add(ParticleConnect.Add(system, GraphLayers.ParticleTopologyKind, out _), GraphLayers.ParticleConstraintKind, out _));
        var last = ParticleConnect.Cards(SystemOf(second))[^1];
        Require(TopologyLayer.Text(ParticleConnect.Solver(last)!, "stretchTopology") == RopeTopology, "A new Constraint takes the nearest ◆ above it, past a Topology without a name.");
        // A project from before the stage: the cards straight in the particle.
        var old = EditConnect(rope, system => system with { ChildGraph = system.ChildGraph! with
            { Nodes = [.. system.ChildGraph.Nodes.Where(node => node.Kind != GraphLayers.ParticleConnectKind), .. cards] } });
        try { GraphValidator.ValidateDocument(old); Require(false, "A project from before Connect is not read."); }
        catch (InvalidDataException error) { Require(error.Message.Contains("before particles had the stage Connect", StringComparison.Ordinal), error.Message); }
    }

    // The editor's edits: one undo step each, by the view model that the Flow and MCP use.
    private static void VerifyConnectEdits()
    {
        var history = new UndoRedoManager();
        var workspace = new GraphWorkspaceViewModel(history);
        workspace.InitializeFromSnapshot(Rope());
        var particle = workspace.Nodes.Single(node => CpuParticleSchema.IsContainer(node.Definition.Kind)).Id;
        string Order() => string.Concat(workspace.ConnectCards(particle).Select(item => item.Card.Kind == GraphLayers.ParticleTopologyKind ? "T" : "C"));
        var start = workspace.CreateSnapshot();
        var topology = workspace.AddConnectCard([], particle, GraphLayers.ParticleTopologyKind);
        var constraint = workspace.AddConnectCard([], particle, GraphLayers.ParticleConstraintKind);
        Require(Order() == "TCTC" && workspace.ConnectCards(particle)[^1].Card.Id == constraint, "+ puts the new card at the end.");
        workspace.MoveConnectCard([], particle, constraint, 0);
        Require(Order() == "CTCT" && workspace.ConnectCards(particle)[0] is { Problem: ParticleConnect.Problem.Below, Topology: RopeTopology }, "A Constraint moved above its Topology says so.");
        workspace.RepairConstraint([], particle, constraint);
        Require(Order() == "TCCT" && workspace.ConnectCards(particle).All(item => item.Problem == ParticleConnect.Problem.None), "Its button moves the Topology above it.");
        workspace.RemoveConnectCard([], particle, topology);
        Require(Order() == "TCC", "A card can be removed.");
        for (var step = 0; step < 5; step++) Require(history.Undo(), "Each edit is one undo step.");
        Require(!history.CanUndo && GraphSnapshot.ContentEquals(start, workspace.CreateSnapshot()), "Undo gives the particle of before.");
        // Without any Topology the button adds one.
        var first = workspace.ConnectCards(particle)[0].Card.Id;
        workspace.RemoveConnectCard([], particle, first);
        var lonely = workspace.ConnectCards(particle).Single();
        Require(lonely.Problem == ParticleConnect.Problem.NoTopology, "A Constraint without a Topology says so.");
        workspace.RepairConstraint([], particle, lonely.Card.Id);
        Require(Order() == "TC" && workspace.ConnectCards(particle).All(item => item.Problem == ParticleConnect.Problem.None), "Its button adds a Topology above it.");
        SpawnableGroupPackage.Compile(workspace.CreateSnapshot());
        // The way into a card and back: the stage itself is no page.
        Require(workspace.EnterConnectCard([], particle, lonely.Card.Id) && workspace.IsConstraintLayer && workspace.CurrentGraphPath.Count == 3 &&
            workspace.ConstraintChoices(workspace.CurrentGraphPath)!.SequenceEqual(["Links"]), "A Constraint chooses from the ◆ above it.");
        workspace.NavigateToGraph(workspace.CurrentGraphPath.Count - 1);
        Require(workspace.CurrentGraphPath.SequenceEqual([particle]), "One level up from a card is the particle.");
    }

    // The lower Constraint wins; each keeps links of its own; a ◆ between the two joins the particles where the first left them.
    private static void VerifyTwoConstraints(Native native)
    {
        double Lowest(GraphSnapshot graph) => native.Run(graph, 120)[^1].Values.Min(position => position[1]);
        GraphNodeSnapshot Floor(double height) => Shape("plane", ("offset", "float", height));
        var free = Lowest(Rope());
        // The same links twice: still a rope, with the pin and the lengths of one.
        var twice = native.Run(WithSecond(Rope(), []), 120);
        foreach (var frame in twice)
        {
            Require(frame[1].All(value => value == 0), "The pin holds for both Constraints.");
            for (ulong k = 1; k < RopeParticles; k++) Require(Math.Abs(Distance(frame[k], frame[k + 1]) - RopeSpacing) < RopeSpacing * .05, "Two Constraints on one ◆ hold one length.");
        }
        // A floor in the lower Constraint holds; it holds for good when both have it.
        Require(free < -.6 && Math.Abs(Lowest(WithSecond(Rope(), [Floor(-.4)])) + .4) < 1e-3, "The floor of the lower Constraint wins.");
        Require(Math.Abs(Lowest(WithSecond(WithShapes(Rope(), Floor(-.4)), [Floor(-.4)])) + .4) < 1e-3, "The floor holds when both Constraints have it.");
        Require(Math.Abs(Lowest(WithSecond(WithShapes(Rope(), Floor(-.6)), [Floor(-.3)])) + .3) < 1e-3, "Of two floors the lower card's one wins.");
        // The order matters: the same two cards the other way round.
        var one = WithSecond(WithShapes(Rope(), Floor(-.3)), [Floor(-.6)], ("iterations", "int", 1));
        var other = EditConnect(one, system => ParticleConnect.Move(system, ParticleConnect.Cards(system)[2].Id, 1));
        Require(!native.Run(one, 60)[^1].All(item => item.Value.SequenceEqual(native.Run(other, 60)[^1][item.Key])), "The order of the Constraints matters.");
        // Topology, Constraint, Topology, Constraint: the second pair of cards works on what the first one left.
        var graph = EditConnect(Rope(), system => ParticleConnect.Add(system, GraphLayers.ParticleTopologyKind, out _));
        graph = EditConnect(graph, system =>
        {
            var card = ParticleConnect.Cards(system)[^1];
            var source = card.ChildGraph!.Nodes.Single();
            var join = Node(TopologyLayer.ChainKind.Value);
            var named = Node(TopologyLayer.OutputKind.Value, (TopologyLayer.OutputParameter, "string", "Second links"));
            return ParticleConnect.WithGraph(system, card.Id, new GraphSnapshot([source, join, named],
                [new(source.Id, join.Id, TopologyLayer.DrawPort), new(join.Id, named.Id, TopologyLayer.DrawPort)]));
        });
        graph = WithSecond(graph, [], ("stretchTopology", "string", "Second links"));
        var both = native.Run(graph, 120);
        Require(both.All(frame => Enumerable.Range(1, RopeParticles - 1).All(k => Math.Abs(Distance(frame[(ulong)k], frame[(ulong)k + 1]) - RopeSpacing) < RopeSpacing * .05)),
            "A Topology between two Constraints gives the second one its links.");
        Require(both[^1].All(item => item.Value.SequenceEqual(native.Run(graph, 120)[^1][item.Key])), "Two runs of two Constraints agree exactly.");
    }

    // A break belongs to its Constraint; a ◆ that both read is torn where one of them broke it, and Event Points hear both.
    private static void VerifyBreaksOfTwo(Native native)
    {
        var snapping = WithSecond(Rope(breakStretch: 0, spread: 24), [], ("breakStretch", "float", 1.5));
        var heard = WithEvents(snapping, SystemName(snapping), PointSetTable.BrokenEventsValue);
        var set = (uint)PointSetTable.Extract(heard).IndexOf("Snaps");
        Require(native.Points(heard, set, 30).Sum(points => points.Length / 12) == 0, "The first Constraint holds the rope before the second one can break it.");
        // Only the second one can break: the first is too soft to hold anything.
        var soft = WithSecond(EditConnect(Rope(spread: 24), system => WithSolver(system, ("compliance", "float", 1e6))), [], ("compliance", "float", 0d), ("breakStretch", "float", 1.5));
        Require(native.Points(WithEvents(soft, SystemName(soft), PointSetTable.BrokenEventsValue), set, 30).Sum(points => points.Length / 12) > 0,
            "The links that only the second Constraint breaks give their events.");
        var both = WithSecond(Rope(breakStretch: 1.5, spread: 24), [], ("breakStretch", "float", 1.5));
        var alone = WithEvents(Rope(breakStretch: 1.5, spread: 24), SystemName(both), PointSetTable.BrokenEventsValue);
        var events = WithEvents(both, SystemName(both), PointSetTable.BrokenEventsValue);
        Require(native.Points(events, set, 30).Sum(points => points.Length) >= native.Points(alone, set, 30).Sum(points => points.Length), "Both Constraints give their events.");
    }
}
