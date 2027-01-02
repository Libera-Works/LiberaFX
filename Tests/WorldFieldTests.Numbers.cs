using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Mcp;
using LiberaFx.Services.Preview;
using LiberaFx.ViewModels.Graph;

namespace LiberaFx.Tests;

// The numbers of Fields as inputs (docs/design/field-inputs.md).
internal static partial class WorldFieldTests
{
    private static readonly string[] FieldCards = ["WorldFieldPublishAttractor", "WorldFieldCollectParticles", "WorldFieldCollectExternal", "WorldFieldCollectFields",
        "WorldFieldCollectFluids", "WorldFieldSceneDepth", WorldFieldTable.CompositeKind, WorldFieldTable.CarryKind, WorldFieldTable.ProceduralKind, WorldFieldTable.DerivedKind,
        WorldFieldTable.LineVelocityKind, WorldFieldTable.SimulationKind, WorldFieldTable.SdfKind, WorldFieldTable.SdfShapeKind, WorldFieldTable.GatherKind, "Fluid2D", "Fluid3D"];

    private static GraphConnectionSnapshot Gives(GraphNodeSnapshot from, GraphNodeSnapshot to, string pin, string? output = null) => new(from.Id, to.Id, pin, output);

    // The Field graph of the effect with these nodes more, and the number that the last of them gives wired to the pin of the first Field.
    private static GraphSnapshot Wired(GraphSnapshot effect, GraphNodeKind container, string pin, GraphNodeSnapshot[] nodes, GraphConnectionSnapshot[] wires) => effect with
    {
        Nodes = [.. effect.Nodes.Select(node => node.Kind != container ? node : node with
        {
            ChildGraph = new GraphSnapshot([.. node.ChildGraph!.Nodes, .. nodes],
                [.. node.ChildGraph.Connections, .. wires, Gives(nodes[^1], node.ChildGraph.Nodes[0], pin, nodes[^1].Kind.Value is "InputProperty" ? "value" : nodes[^1].Kind.Value is "NamedRerouteUsage" ? "out" : null)])
        })]
    };

    private static void FieldNumbers()
    {
        NumberPins();
        var push = Field("WorldFieldPublishAttractor", "Push", [OwnTag], ("radius", 99d));
        var body = Reader("Leaf", new GraphSnapshot([], []), "Push", ("inside", null), ("distance", null), ("influence", null), ("count", null));
        var effect = WithField(body, push).Alike();
        GraphNodeSnapshot Five() => Node("Float", Parameter("value", "float", 5d));
        double[][] five = [[1, 1, .8, 1], [1, 2, .6, 1]], none = [[0, 5, 0, 0], [0, 5, 0, 0]];
        double[][] Reach(double radius) => [[1, 1, 1 - 1 / radius, 1], [1, 2, 1 - 2 / radius, 1]];

        // A number that a node gives counts from the first step on, and the one in the box never does.
        var constant = Wired(effect, GraphLayers.FieldKind, "radius", [Five()], []);
        for (var steps = 1; steps < 4; steps++) Near(Values(constant, "Leaf", steps: steps).Single(), five, $"A wired Radius, step {steps}");
        Near(Values(EffectNodePlayTests.Parent(Asset(constant)), "Leaf", steps: 3).Single(), five, "A wired Radius in a placed effect");

        // One that changes: the Field has the number of the last finished step.
        GraphNodeSnapshot age = Node("EffectAge"), ten = Node("Multiply", Parameter("b", "float", 10d)), three = Node("Add", Parameter("b", "float", 3d));
        var growing = Wired(effect, GraphLayers.FieldKind, "radius", [age, ten, three], [Gives(age, ten, "a", "value"), Gives(ten, three, "a")]);
        Near(Values(growing, "Leaf", steps: 1).Single(), Reach(3), "A Radius that grows, in the first step");
        Near(Values(growing, "Leaf", steps: 5).Single(), Reach(6), "A Radius that grows, at 0.4 seconds");

        // From a group of nodes in the Field graph.
        var (inside, leaves) = (Five(), Node("GroupOutputFloat"));
        var group5 = Node("GraphGroup") with { ChildGraph = new GraphSnapshot([inside, leaves], [Gives(inside, leaves, null!)]) };
        var grouped5 = WithField(body, push);
        grouped5 = grouped5 with
        {
            Nodes = [.. grouped5.Nodes.Select(node => node.Kind != GraphLayers.FieldKind ? node : node with
            {
                ChildGraph = new GraphSnapshot([.. node.ChildGraph!.Nodes, group5], [Gives(group5, push, "radius", GroupBoundarySchema.OutputPortId(leaves.Id))])
            })]
        };
        GraphValidator.ValidateDocument(grouped5);
        Near(Values(grouped5.Alike(), "Leaf", steps: 2).Single(), five, "A Radius by a group");

        // By name from the graph around; a name of the Field graph itself wins.
        GraphNodeSnapshot Named(string kind) => Node(kind, Parameter("name", "string", "reach"));
        var (source, outer) = (Five(), Named("NamedRerouteDeclaration"));
        var named = Wired(effect with { Nodes = [.. effect.Nodes, source, outer], Connections = [.. effect.Connections, Gives(source, outer, "in")] },
            GraphLayers.FieldKind, "radius", [Named("NamedRerouteUsage")], []);
        GraphValidator.ValidateDocument(named);
        Near(Values(named, "Leaf", steps: 2).Single(), five, "A Radius by a name of the Effect Graph");
        var (near, inner) = (Node("Float", Parameter("value", "float", 4d)), Named("NamedRerouteDeclaration"));
        var own = Wired(named with { Nodes = [.. named.Nodes.Select(node => node.Kind != GraphLayers.FieldKind ? node : node with { ChildGraph = WithField(body, push).Nodes.Single(item => item.Kind == GraphLayers.FieldKind).ChildGraph })] },
            GraphLayers.FieldKind, "radius", [near, inner, Named("NamedRerouteUsage")], [Gives(near, inner, "in")]);
        Near(Values(own, "Leaf", steps: 2).Single(), Reach(4), "A name that the Field graph declares itself");
        Expect(() => GraphValidator.ValidateDocument(named with { Nodes = [.. named.Nodes.Where(node => node != outer)], Connections = [.. effect.Connections] }), "'reach' was not found");

        // A Game Input beside the Field, also of a placed effect, where it is a pin of the Effect node.
        var input = Node("InputProperty", Parameter("name", "string", "Reach"), Parameter("initialValue", "float", 5d));
        var played = Wired(effect, GraphLayers.FieldKind, "radius", [input], []);
        GraphValidator.ValidateDocument(played);
        Near(Values(played, "Leaf", steps: 2).Single(), five, "A Radius by a Game Input");
        var port = SpawnableGroupPackage.Compile(played).GameIoPorts.Single(item => item.Name == "Reach");
        Require(port.Kind == GameIoPortKind.InputProperty, "The Game Input of a Field is one of the effect.");
        var placed = EffectNodePlayTests.Parent(Asset(played));
        Require(placed.Nodes.Single(EffectNodeSchema.IsEffect).ChildGraph!.Nodes.Any(node => SpawnableGroupSchema.IsInput(node.Kind) && node.Name == "Reach"), "It is a pin of the Effect node.");
        Near(Values(placed, "Leaf", steps: 3).Single(), five, "A Radius by a Game Input of a placed effect");

        // A Local Field of the root that a group inside reads: the number belongs to the graph that has the Field.
        var start = Node("OnStart");
        var group = new GraphNodeSnapshot(Guid.NewGuid(), GraphNodeKind.SpawnableGroup, "Group", 0, 0, "Float", GraphPortCategory.Signal, ChildGraph: body);
        group = EffectNodePlayTests.Parent(Asset(effect)).Nodes.Single(EffectNodeSchema.IsEffect) is var like ? group with { PortType = like.PortType, PortCategory = like.PortCategory } : group;
        foreach (var local in new[] { true, false })
        {
            var around = new GraphSnapshot([start, group], [new(start.Id, group.Id, "spawn", "then")]) { AutoDestroyWhenIdle = false }.Alike();
            around = local ? WithLocalFields(around, [Kind("WorldFieldPublishAttractor", "Push", ("radius", 99d))]) : WithField(around, push);
            var held = Wired(around, local ? GraphLayers.LocalFieldKind : GraphLayers.FieldKind, "radius", [age, ten, three], [Gives(age, ten, "a", "value"), Gives(ten, three, "a")]);
            Near(Values(held, "Leaf", steps: 5).Single(), Reach(6), $"A group reads the {(local ? "Local" : "World")} Field of the root");
        }
        // In the group itself the Field has the group's values.
        var nested = Wired(WithLocalFields(body, [Kind("WorldFieldPublishAttractor", "Push", ("radius", 99d))]), GraphLayers.LocalFieldKind, "radius", [Five()], []);
        Near(Values(new GraphSnapshot([start, group with { ChildGraph = nested }], [new(start.Id, group.Id, "spawn", "then")]) { AutoDestroyWhenIdle = false }.Alike(), "Leaf", steps: 3).Single(),
            five, "A Local Field of a group");

        // Nothing is stopped by a wrong number: the nearest one counts, and the author is told.
        var wrong = Wired(effect, GraphLayers.FieldKind, "delay", [Node("Float", Parameter("value", "float", -2d))], []);
        using (var session = new EditorNativeHostSession(SpawnableGroupPackage.Compile(wrong), PreviewNativeLibrary.ResolveLibraryPath()))
        {
            for (var step = 0; step < 3; step++) session.Advance(step * .1, step == 0 ? 0 : .1);
            var told = session.Report().Values.Single(note => note.Note == "FieldNumber");
            Require(told.Locate(wrong) is { } place && (place.NodeId == push.Id || wrong.Nodes.Single(node => node.Kind == GraphLayers.FieldKind).ChildGraph!.Nodes.Any(node => node.Id == place.NodeId)),
                "The note leads to the Field or to the node that gives its number.");
        }
        Near(Values(NumbersFixture(out _), "Cpu", steps: 3).Single(), [[-1.5, .75, 1, 1]], "The fixture that the engines play");
        // The text of an effect keeps such a name, and says nothing about its type, which only the graph around knows.
        var (wide, far) = (Node("FloatX3", Parameter("value", "vector3", new[] { 1d, 2, 3 })), Node("NamedRerouteDeclaration", Parameter("name", "string", "room")));
        var half = Node("Multiply", Parameter("b", "float", .5)) with { IsPolymorphic = true };
        var use = Node("NamedRerouteUsage", Parameter("name", "string", "room"));
        var roomy = Wired(effect with { Nodes = [.. effect.Nodes, wide, far], Connections = [.. effect.Connections, Gives(wide, far, "in")] },
            GraphLayers.FieldKind, "extent", [use, half], [Gives(use, half, "a", "out")]);
        GraphValidator.ValidateDocument(roomy);
        OuterNameInTheEditor(roomy, use.Id, half.Id);
        foreach (var told in new[] { named, roomy })
        {
            var text = LiberaFx.Converter.Language.EffectPrinter.Print(told).Write();
            var back = LiberaFx.Converter.Language.EffectReader.Read(LiberaFx.Converter.Language.EffectFile.Read(text));
            Require(back.Problems.Count == 0 && LiberaFx.Converter.Language.EffectPrinter.Print(back.Graph).Write() == text, $"The text of a Field that uses a name: {back.Problems.FirstOrDefault()}");
        }
        var level = roomy.Nodes.Single(node => node.Kind == GraphLayers.FieldKind).ChildGraph!;
        level = level with { Nodes = [.. level.Nodes.Where(node => node.Id != half.Id)], Connections = [] };
        Require(LiberaFx.Converter.Language.ExpressionNodes.ToNodes(level, level.Nodes[0].Id, "extent", "room * 0.5", GraphLayers.FieldKind, new Dictionary<Guid, string> { [use.Id] = "room" },
            OuterNames.Of(roomy, GraphLayers.FieldKind)).Nodes.Count > 0, "A formula with a vector of the graph around.");
        // An effect that only has a Field does not end before the Field begins; afterwards it ends.
        foreach (var late in new[] { Gust(("delay", .5)), Wired(Gust(), GraphLayers.FieldKind, "delay", [Node("Float", Parameter("value", "float", .5))], []) })
        {
            using var waits = new EditorNativeHostSession(SpawnableGroupPackage.Compile(late with { AutoDestroyWhenIdle = true }), PreviewNativeLibrary.ResolveLibraryPath());
            var ended = new List<bool>();
            for (var step = 0; step < 12; step++)
            {
                waits.Advance(step * .1, step == 0 ? 0 : .1);
                ended.Add(!waits.RootVisible);
            }
            Require(!ended[6] && ended[^1], "An effect waits for its Field, and ends after it: " + string.Join(' ', ended));
        }
        EveryNumberPlays();
        FluidNumber();
        Console.WriteLine("The numbers of Fields from nodes: constants, time, names, Game Inputs, placed effects, groups and every pin passed.");
    }

    // The pins in the node files, the table of the converter and the numbers in the boxes agree; a number without a pin has a reason.
    private static void NumberPins()
    {
        foreach (var kind in FieldCards)
        {
            var card = Definition(kind);
            var pins = WorldFieldTable.NumberPins(kind);
            Require((card.InputPorts ?? []).Where(port => port.PortType is "Float" or "FloatX3").Select(port => port.Id).Order(StringComparer.Ordinal).SequenceEqual(pins.Order(StringComparer.Ordinal)),
                $"{card.Name}: the pins of its file and those the converter reads.");
            foreach (var parameter in card.Parameters.Where(item => item.Type is "float" or "int" or "vector3" && (kind is not ("Fluid2D" or "Fluid3D") || item.Id == WorldFieldTable.FluidStrengthParameter)))
                if (pins.Contains(parameter.Id))
                    Require(card.GetInputPortType(parameter.Id) == (parameter.Type == "vector3" ? "FloatX3" : "Float"), $"{card.Name}: {parameter.Name} takes its own type.");
                else if (card.DynamicPins?.Any(pins => pins.ParameterId == parameter.Id) != true) // the number of pins is no value
                    Require(WorldFieldTable.FixedNumber(kind, parameter.Id) is { Length: > 0 }, $"{card.Name}: {parameter.Name} has no pin, and nothing says why.");
        }
    }

    // Every pin of every card in an effect that Core reads and plays.
    private static void EveryNumberPlays()
    {
        var count = 0;
        foreach (var kind in FieldCards)
            foreach (var pin in WorldFieldTable.NumberPins(kind))
            {
                if (kind is "Fluid2D" or "Fluid3D") continue; // FluidNumber
                var ball = Kind("WorldFieldPublishAttractor", "Ball");
                var wind = Kind("WorldFieldSimulation", "Wind");
                var shape = Node(WorldFieldTable.SdfShapeKind);
                var surface = Kind(WorldFieldTable.SdfKind, "Read");
                GraphNodeSnapshot card = kind switch
                {
                    WorldFieldTable.SdfShapeKind => shape,
                    WorldFieldTable.SdfKind => surface,
                    WorldFieldTable.DerivedKind => Kind(kind, "Read", ("system", "Leaf")),
                    WorldFieldTable.LineVelocityKind => Kind(kind, "Read", ("topology", LineTopology)),
                    WorldFieldTable.GatherKind => Kind(kind, "Read", ("system", "Leaf")),
                    "WorldFieldCollectParticles" or "WorldFieldCollectExternal" or "WorldFieldCollectFluids" => Field(kind, "Read", ["Libera.Any"]),
                    _ => Kind(kind, "Read")
                };
                if (pin == "forget") card = WithFlagged(card, "memory");
                if (kind == WorldFieldTable.LineVelocityKind) continue; // its topology is another test's (LineVelocity)
                GraphConnectionSnapshot[] wires = kind switch
                {
                    WorldFieldTable.CompositeKind => [Wire(ball, card, "a"), Wire(wind, card, "b")],
                    WorldFieldTable.CarryKind => [Wire(ball, card, "source"), Wire(wind, card, "flow")],
                    WorldFieldTable.SdfShapeKind or WorldFieldTable.SdfKind => [new(shape.Id, surface.Id, "shapes", "shape")],
                    _ => []
                };
                GraphNodeSnapshot[] cards = kind switch
                {
                    WorldFieldTable.CompositeKind or WorldFieldTable.CarryKind => [card, ball, wind],
                    WorldFieldTable.SdfShapeKind or WorldFieldTable.SdfKind => [card, kind == WorldFieldTable.SdfKind ? shape : surface],
                    _ => [card]
                };
                var number = Definition(kind).GetInputPortType(pin) == "FloatX3" ? Node("FloatX3", Parameter("value", "vector3", new[] { 1d, 1, 1 })) : Node("Float", Parameter("value", "float", 1d));
                var graph = Wired(Reader("Leaf", Fields(cards, wires), "Read", ("inside", null), ("distance", null), ("influence", null), ("count", null)), GraphLayers.FieldKind, pin, [number], []);
                GraphValidator.ValidateDocument(graph);
                var package = SpawnableGroupPackage.Compile(graph);
                using var session = new EditorNativeHostSession(package, PreviewNativeLibrary.ResolveLibraryPath());
                for (var step = 0; step < 3; step++) session.Advance(step * .1, step == 0 ? 0 : .1);
                Require(!session.Report().Values.Any(note => note.Note == "FieldNumber"), $"{kind}.{pin}: 1 is allowed.");
                count++;
            }
        Require(count > 35, $"Every number of a Field was played, got {count}.");
    }

    // The Field graph that is open in the editor knows the names of the graph around and their types: a plan may wire one to a vector pin,
    // and the MCP says which value a node there gives.
    private static void OuterNameInTheEditor(GraphSnapshot graph, Guid use, Guid half)
    {
        Require(GraphTypeDiagnostics.Analyze(graph).Count == 0, "A vector of the graph around is no type problem, seen from there.");
        var workspace = new GraphWorkspaceViewModel(new UndoRedoManager());
        workspace.InitializeFromSnapshot(graph);
        var active = new ActiveGraphProvider(workspace);
        string Answer(Task<string> asked)
        {
            Avalonia.Threading.Dispatcher.UIThread.RunJobs();
            return asked.GetAwaiter().GetResult();
        }
        Require(workspace.EnterLayer(GraphLayer.Field), "The Field graph opens.");
        foreach (var (node, pin) in new[] { (use, "out"), (half, "") })
        {
            var told = Answer(LiberaFxMcpTools.DescribeRuntimeOutputs(active, node.ToString()));
            Require(told.Contains(node.ToString(), StringComparison.OrdinalIgnoreCase) && told.Contains("FloatX3", StringComparison.Ordinal), $"The value of a node that reads the graph around: {told}");
        }
        workspace.ApplyPlan(new LiberaGraphEditPlan([
            new("name", new("NamedRerouteUsage"), "Room", 0, 400, [Parameter("name", "string", "room")]),
            new("field", new("WorldFieldPublishAttractor"), "Other", 600, 400, [Parameter("fieldName", "string", "Other")])],
            [new("name", "field", "extent", "out")]));
        Require(workspace.Nodes.Single(node => node.Name == "Room").Definition.PortType == "FloatX3" && workspace.Connections.Count(wire => wire.Source.Name == "Room") == 1,
            "A plan wires a vector of the graph around to a vector pin.");
    }

    // The Strength of a fluid as a Field: the fluid leaves its Field graph, and the number stays with its row.
    private static void FluidNumber()
    {
        Fluid(TaggedFluid2D(), "Fluid2D", out var ink);
        ink = ink with { Name = "Ink", Parameters = [.. ink.Parameters!.Where(item => item.Id != WorldFieldTable.WriteParameter)] };
        var graph = WithLocalFields(new GraphSnapshot([ReaderSystem("Leaf", "Ink")], []), [ink]);
        var half = Node("Float", Parameter("value", "float", .5));
        graph = graph with
        {
            Nodes = [.. graph.Nodes.Select(node => node.Kind != GraphLayers.LocalFieldKind ? node
                : node with { ChildGraph = node.ChildGraph! with { Nodes = [.. node.ChildGraph.Nodes, half], Connections = [Gives(half, ink, WorldFieldTable.FluidStrengthParameter)] } })]
        };
        var hoisted = LocalFieldLowering.Hoist(graph);
        var row = WorldFieldTable.Extract(hoisted).Fields.Single();
        Require(row.LiveNumbers().Single().Number is { Number: WorldFieldNumber.Strength } live && live.Card == ink.Id && hoisted.Nodes.Any(node => node.Id == ink.Id) &&
            hoisted.Connections.Any(wire => wire.SourceNodeId == half.Id && wire.TargetNodeId == live.Node), "A node gives the Strength of a fluid.");
        Require(SpawnableGroupPackage.Compile(graph).CpuPrograms.Length > 0, "Such an effect has a package.");
    }

    private static GraphNodeSnapshot WithFlagged(GraphNodeSnapshot node, string flag) => node with { Parameters = [.. node.Parameters!.Where(item => item.Id != flag), Parameter(flag, "bool", true)] };
}
