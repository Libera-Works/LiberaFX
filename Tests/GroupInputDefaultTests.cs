using System.Runtime.InteropServices;
using System.Text.Json;
using Avalonia;
using Avalonia.Controls;
using Avalonia.Media.Imaging;
using Avalonia.Threading;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.Preview;
using LiberaFx.Services.Project;
using LiberaFx.Services.Settings;
using LiberaFx.Tests;
using LiberaFx.ViewModels.Graph;
using LiberaFx.Views.Graph;
using static ValueLogicTests;

/// <summary>
/// #360 (docs/design/graph-group-inputs.md): what a pin of a Graph Group gives without a wire (a value set on this use, a wire inside,
/// the number), and that a choice which the numbers in the graph decide costs nothing: only the chosen side is in the program.
/// </summary>
internal static class GroupInputDefaultTests
{
    private const double Frame = 1 / 60.0;

    public static void Run()
    {
        VerifyAuthoring();
        VerifyTypes();
        VerifyOrder();
        VerifyPlaces();
        VerifyChoices();
        VerifyBranches();
        VerifyRunningChoices();
        VerifyUses();
        VerifyRenderGraphs();
        VerifyPreview();
        Console.WriteLine("Group inputs: defaults from a card, their order, every place, and choices that the numbers decide passed.");
    }

    private static GraphNodeSnapshot Number(double value) => Node("Float", ("value", "float", value));
    private static GraphNodeSnapshot With(GraphNodeSnapshot node, string name) => node with { Name = name };
    private static string In(GraphNodeSnapshot input) => GroupBoundarySchema.InputPortId(input.Id);
    private static string Out(GraphNodeSnapshot output) => GroupBoundarySchema.OutputPortId(output.Id);

    /// <summary>A group that doubles its input; the default is a card (seconds + 100), or the number 3.</summary>
    private static (GraphNodeSnapshot Group, GraphNodeSnapshot Input, GraphNodeSnapshot Output) Doubler(bool card)
    {
        var (input, clock, shifted, twice, output) = (Node("GroupInputFloat", ("value", "float", 3d)), Node("Time"), Node("Add", ("b", "float", 100d)), Node("Multiply", ("b", "float", 2d)), Node("GroupOutputFloat"));
        GraphConnectionSnapshot[] wires = [new(input.Id, twice.Id, "a"), new(twice.Id, output.Id)];
        var graph = card ? new GraphSnapshot([input, clock, shifted, twice, output], [.. wires, new(clock.Id, shifted.Id, "a"), new(shifted.Id, input.Id, "value")])
            : new GraphSnapshot([input, twice, output], wires);
        return (Node("GraphGroup") with { ChildGraph = graph with { ExposedItems = [new(Guid.NewGuid(), "Number", "", "", 0, "parameter", [new(input.Id, "value")])] } }, input, output);
    }

    private static GraphNodeSnapshot Set(GraphNodeSnapshot group, double value) => group with
        { GroupOverrides = [new(group.ChildGraph!.ExposedItems!.Single().Id, [new(JsonSerializer.SerializeToElement(value))])] };

    private static void VerifyAuthoring()
    {
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        var group = graph.CreateNode(GraphNodeKind.GraphGroup);
        Require(graph.EnterGraph(group), "The group opens.");
        var (input, clock, vector, output) = (graph.CreateNode(Kind("GroupInputFloat")), graph.CreateNode(Kind("Time")), graph.CreateNode(Kind("FloatX3")), graph.CreateNode(Kind("GroupOutputFloat")));
        Require(input.InputPorts.Single() is { Id: "value", Name: "Default" } && input.InlineParameters.Single().Id == "value", "Group Input has one pin, Default, for its number.");
        Require(input.VisibleInputPortItems.Single().Parameter is null && input.HasExpandableParameters, "The number is under the arrow, as before: the card keeps its size.");
        Require(!graph.CanConnectNodes(vector, input, out _, "value"), "A Vector is not the default of a Float.");
        Require(!graph.CanConnectNodes(input, input, out _, "value"), "A default does not read itself.");
        Require(graph.TryConnectNodes(input, output, out var error) && graph.TryConnectNodes(clock, input, out error, "value"), "Time is the default: " + error);
        graph.RenameNode(input, "Level");
        graph.PublishGroupParameter(input, "value");
        graph.NavigateToGraph(0);
        group = graph.GetNode(group.Id);
        string Pin() => (group = graph.GetNode(group.Id)).InputPorts.Single().Name;
        Require(Pin() == "Level = Time", $"The pin says where its value comes from: {Pin()}");
        var source = graph.CreateNode(GraphNodeKind.Float);
        Require(graph.TryConnectNodes(source, group, out error, GroupBoundarySchema.InputPortId(input.Id)) && Pin() == "Level", "A wire replaces the default: " + error);
        Require(graph.History.Undo() && Pin() == "Level = Time", "Undo brings the default back.");
        var item = group.ChildGraph!.ExposedItems!.Single().Id;
        graph.SetGroupInstanceValue(group, new(item, [new(JsonSerializer.SerializeToElement(7d))]));
        Require(Pin() == "Level", "A number set on this use replaces the default.");
        graph.ResetGroupInstanceValue(group, item);
        Require(Pin() == "Level = Time", "Reset brings the default back.");
        using var stream = new MemoryStream();
        new ProjectFileService().SaveAsync(stream, graph).GetAwaiter().GetResult();
        stream.Position = 0;
        Require(GraphSnapshot.ContentEquals(graph.CreateSnapshot(), ProjectDocumentReader.LoadAsync(stream).GetAwaiter().GetResult().Graph), "The default survives save and load.");
    }

    // Every type takes a card of its own type.
    private static void VerifyTypes()
    {
        foreach (var definition in GraphNodeDefinition.All.Where(item => GroupBoundarySchema.IsInput(item.Kind)))
        {
            var signal = definition.PortCategory == GraphPortCategory.Signal;
            Require((definition.InputPorts ?? []).Count == (signal ? 0 : 1) && (signal || definition.GetInputPortType("value") == definition.PortType),
                $"{definition.Name}: a value has the pin Default of its own type, a Signal has none.");
        }
        foreach (var (input, output, source, port) in new[] { ("GroupInputVector3", "GroupOutputVector3", "FloatX3", null), ("GroupInputColor", "GroupOutputColor", "Color", null),
            ("GroupInputBool", "GroupOutputBool", "Bool", null), ("GroupInputInt32", "GroupOutputInt32", "Int32", null), ("GroupInputMatrix", "GroupOutputMatrix", "Transform", (string?)"value") })
        {
            var (a, b, c) = (Node(input), Node(output), Node(source));
            var group = Node("GraphGroup") with { ChildGraph = new([a, b, c], [new(c.Id, a.Id, "value", port), new(a.Id, b.Id)]) };
            GraphValidator.Validate(new([group], []));
            _ = VfxProgram.Compile(new([group], []));
            var lowered = GroupBoundaryLowering.Lower(new([group], []));
            Require(lowered.Connections.Any(edge => edge.SourceNodeId == c.Id && edge.TargetNodeId == a.Id), $"{input}: the card feeds the pin.");
        }
    }

    private static void VerifyOrder()
    {
        var (byCard, input, output) = Doubler(card: true);
        var (byNumber, plain, plainOutput) = Doubler(card: false);
        var seven = Number(7);
        double Clock(double time) => 2 * (time + 100);
        Values("the card inside", new([byCard], []), byCard, output, Clock);
        Values("the number of Group Input", new([byNumber], []), byNumber, plainOutput, _ => 6);
        Values("a number on this use", new([Set(byCard, 5)], []), byCard, output, _ => 10);
        Values("a wire", new([byCard, seven], [new(seven.Id, byCard.Id, In(input))]), byCard, output, _ => 14);
        Values("a wire and a number on this use", new([Set(byCard, 5), seven], [new(seven.Id, byCard.Id, In(input))]), byCard, output, _ => 14);
        // What is not used is not in the program.
        GraphSnapshot Inside(GraphSnapshot graph) => FixedChoiceLowering.Lower(graph).Nodes.Single(node => node.Id == byCard.Id).ChildGraph!;
        bool HasClock(GraphSnapshot graph) => Inside(graph).Nodes.Any(node => node.Kind.Value is "Time" or "Add");
        Require(HasClock(new([byCard], [])), "The default is there while it is read.");
        Require(!HasClock(new([Set(byCard, 5)], [])) && !HasClock(new([byCard, seven], [new(seven.Id, byCard.Id, In(input))])), "A default that is replaced leaves nothing behind.");
        // A card that something else reads stays.
        var child = byCard.ChildGraph!;
        var (clock, other) = (child.Nodes.Single(node => node.Kind.Value == "Time"), Node("GroupOutputFloat"));
        var shared = byCard with { ChildGraph = child with { Nodes = [.. child.Nodes, other], Connections = [.. child.Connections, new(clock.Id, other.Id)] } };
        Require(Inside(new([Set(shared, 5)], [])).Nodes.Any(node => node.Id == clock.Id), "A card that another wire reads stays.");
    }

    // The same group in a group, in an Emission graph and in a Spawnable Group.
    private static void VerifyPlaces()
    {
        var (group, input, output) = Doubler(card: true);
        var (outerInput, outerOutput) = (Node("GroupInputFloat", ("value", "float", 1d)), Node("GroupOutputFloat"));
        var nested = Node("GraphGroup") with { ChildGraph = new([outerInput, outerOutput, group],
            [new(outerInput.Id, group.Id, In(input)), new(group.Id, outerOutput.Id, null, Out(output))]) };
        Values("a pin of an outer group", new([nested], []), nested, outerOutput, _ => 2);
        var open = nested with { ChildGraph = nested.ChildGraph! with { Connections = [new(group.Id, outerOutput.Id, null, Out(output))] } };
        Values("a group in a group", new([open], []), open, outerOutput, time => 2 * (time + 100));

        var emission = ParticleEmission.Migrate(ParticleGoalTests.Container());
        var (rate, own, wired) = (Node("GroupInputFloat", ("value", "float", 3d)), Node("Time"), Number(9));
        GraphSnapshot Particle(bool wire)
        {
            var system = emission.Nodes.Single(node => CpuParticleSchema.IsContainer(node.Kind));
            var changed = system with { ChildGraph = system.ChildGraph! with { Nodes = system.ChildGraph.Nodes.Select(stage => !ParticleEmission.IsStage(stage.Kind) ? stage :
                stage with { ChildGraph = stage.ChildGraph! with { Nodes = [.. stage.ChildGraph.Nodes, rate, own], Connections = [.. stage.ChildGraph.Connections, new(own.Id, rate.Id, "value")] } }).ToArray() } };
            return new([changed, wired], wire ? [.. emission.Connections, new(wired.Id, system.Id, ParticleEmission.PortId(rate.Id))] : emission.Connections);
        }
        static bool Reads(GraphSnapshot graph, Guid id) => graph.Nodes.Any(node => node.Id == id || node.ChildGraph is { } child && Reads(child, id));
        foreach (var wire in new[] { false, true })
        {
            _ = SpawnableGroupPackage.Compile(Particle(wire));
            Require(Reads(FixedChoiceLowering.Lower(Particle(wire)), own.Id) == !wire, "A pin of a particle's Emission graph follows the same order.");
        }
    }

    private static readonly GraphEnumDefinition Shapes = GraphEnumDefinition.All.Values.First(item => item.Values.Count >= 3);
    private static GraphNodeSnapshot Raw(string kind, params (string Id, string Type, object Value)[] parameters)
    {
        var definition = GraphNodeDefinition.Find(new(kind))!;
        return new(Guid.NewGuid(), definition.Kind, definition.Name, 0, 0, definition.PortType, definition.PortCategory,
            Parameters: parameters.Select(item => new NodeParameterSnapshot(item.Id, item.Type, JsonSerializer.SerializeToElement(item.Value))).ToArray());
    }

    /// <summary>A Select of time + 1, + 2 … behind a chooser made by <paramref name="chooser"/>, and what feeds it.</summary>
    private static (GraphSnapshot Graph, GraphNodeSnapshot Select) Chosen(int count, double wrap, params (GraphNodeSnapshot Node, string Into)[] chooser)
    {
        var select = Node("Select", ("inputCount", "int", count), ("outOfRange", "enum:" + SelectRange, (int)wrap));
        var clock = Node("Time");
        var sides = Enumerable.Range(1, count).Select(number => Node("Add", ("b", "float", (double)number))).ToArray();
        var edges = new List<GraphConnectionSnapshot>();
        for (var index = 0; index < count; index++) { edges.Add(new(clock.Id, sides[index].Id, "a")); edges.Add(new(sides[index].Id, select.Id, "in" + index)); }
        for (var index = 0; index < chooser.Length; index++)
        {
            var port = GraphNodeDefinition.Find(chooser[index].Node.Kind)!.OutputPorts?.FirstOrDefault()?.Id;
            var target = index + 1 < chooser.Length ? chooser[index + 1].Node : select;
            if (chooser[index].Into.Length > 0) edges.Add(new(chooser[index].Node.Id, target.Id, index + 1 < chooser.Length ? chooser[index].Into : "index", port));
        }
        return (new([select, clock, .. sides, .. chooser.Select(item => item.Node)], [.. edges]), select);
    }

    private static readonly string SelectRange = GraphEnumDefinition.All.Values.Single(item => item.Name == "SelectRange").TypeId.ToString("D");

    private static void VerifyChoices()
    {
        static GraphNodeSnapshot Named(string kind) => Node(kind, ("name", "string", "which"));
        foreach (var (number, wrap, expected) in new[] { (-3d, 0, 1), (0.9, 0, 1), (1, 0, 2), (2.5, 0, 3), (9, 0, 3), (-1, 1, 3), (3, 1, 1), (4.5, 1, 2) })
        {
            foreach (var (label, chooser) in new (string, (GraphNodeSnapshot, string)[])[]
            {
                ("a card", [(Number(number), "index")]),
                ("a Reroute", [(Number(number), "in"), (Node("Reroute"), "index")]),
                ("a card with a wire", [(Number(number), null!), (Number(-50), "index")])
            })
            {
                var parts = chooser.Select(item => (item.Item1, item.Item2 ?? "")).ToArray();
                var (graph, select) = Chosen(3, wrap, parts);
                if (chooser[0].Item2 is null) graph = graph with { Connections = [.. graph.Connections, new(chooser[0].Item1.Id, chooser[1].Item1.Id)] };
                Settled(graph, select, $"{label}, {number}, wrap {wrap}");
                Values($"{label}, {number}, wrap {wrap}", graph, select, null, time => time + expected);
            }
            var pin = Chosen(3, wrap);
            var typed = pin.Graph with { Nodes = pin.Graph.Nodes.Select(node => node.Id != pin.Select.Id ? node : node with
                { Parameters = [.. node.Parameters!, new("index", "float", JsonSerializer.SerializeToElement(number))] }).ToArray() };
            Settled(typed, pin.Select, "the number on the pin");
            Values($"the pin {number}", typed, pin.Select, null, time => time + expected);
        }
        var (truth, chosen) = Chosen(2, 0, (Node("Bool", ("value", "bool", true)), "index"));
        Settled(truth, chosen, "a Bool");
        Values("a Bool", truth, chosen, null, time => time + 2);
        var (declared, used) = (Named("NamedRerouteDeclaration"), Named("NamedRerouteUsage"));
        var (named, byName) = Chosen(3, 0, (used, "index"));
        var two = Number(2);
        named = new([.. named.Nodes, declared, two], [.. named.Connections, new(two.Id, declared.Id, "in")]);
        Settled(named, byName, "a named reroute");
        Values("a named reroute", named, byName, null, time => time + 3);

        // A Select chooses for another one.
        var (inner, first) = Chosen(2, 0, (Number(1), "index"));
        var last = Node("Select", ("inputCount", "int", 2), ("in0", "float", 10d), ("in1", "float", 20d));
        var choose = Node("Select", ("inputCount", "int", 2), ("index", "float", 1d), ("in0", "float", 0d), ("in1", "float", 1d));
        var chain = new GraphSnapshot([.. inner.Nodes, last, choose], [.. inner.Connections, new(choose.Id, last.Id, "index", "value")]);
        Settled(chain, last, "a Select behind a Select");
        Values("a Select behind a Select", chain, last, null, _ => 20);

        // An Enum Select, with a wire and with nothing on the chosen side; the side that divides by 0 is gone.
        var selector = GraphNodeDefinition.All.Single(item => GraphEnumBranchSchema.TryGetSelector(item.Kind, out var id, out var type, out _) && id == Shapes.TypeId && type == "Float").Kind.Value;
        foreach (var side in Enumerable.Range(0, 3))
        {
            var (value, select, clock, wrong) = (Raw(GraphEnumBranchSchema.ValueKind(Shapes.TypeId), ("value", GraphEnumBranchSchema.EnumPortType(Shapes.TypeId), Shapes.Values[side].Value)),
                Raw(selector), Node("Time"), Node("Divide", ("a", "float", 1d), ("b", "float", 0d)));
            var graph = new GraphSnapshot([value, select, clock, wrong], [new(value.Id, select.Id, "selector"),
                new(clock.Id, select.Id, GraphEnumBranchSchema.CasePortId(Shapes.Values[0].Value)), new(wrong.Id, select.Id, GraphEnumBranchSchema.CasePortId(Shapes.Values[1].Value))]);
            if (side == 1) continue;
            Settled(graph, select, "an Enum");
            Values("an Enum", graph, select, null, time => side == 0 ? time : 0);
        }
    }

    // At runtime a branch holds back all that depends on it. A choice stays one while that is more than values: here the branch that is not
    // chosen also feeds a card outside. A node that both branches read runs in any case, so it does not matter.
    private static void VerifyBranches()
    {
        var selector = GraphNodeDefinition.All.Single(item => GraphEnumBranchSchema.TryGetSelector(item.Kind, out var id, out var type, out _) && id == Shapes.TypeId && type == "Float").Kind.Value;
        foreach (var (outside, shared) in new[] { (false, false), (true, false), (false, true) })
        {
            var (value, select, other, seen) = (Raw(GraphEnumBranchSchema.ValueKind(Shapes.TypeId), ("value", GraphEnumBranchSchema.EnumPortType(Shapes.TypeId), Shapes.Values[0].Value)),
                Raw(selector), Node("Add", ("b", "float", 5d)), Node("Add", ("b", "float", 7d)));
            var (clock, second) = (Node("Time"), Node("Time"));
            var first = Node("Add", ("b", "float", 1d));
            var graph = new GraphSnapshot([value, select, other, seen, clock, second, first], [new(value.Id, select.Id, "selector"), new(clock.Id, first.Id, "a"),
                new((shared ? clock : second).Id, other.Id, "a"), new(first.Id, select.Id, GraphEnumBranchSchema.CasePortId(Shapes.Values[0].Value)),
                new(other.Id, select.Id, GraphEnumBranchSchema.CasePortId(Shapes.Values[1].Value)), .. outside ? new GraphConnectionSnapshot[] { new(other.Id, seen.Id, "a") } : []]);
            var stays = GraphEnumBranchSchema.TryGetSelector(FixedChoiceLowering.Lower(graph).Nodes.Single(node => node.Id == select.Id).Kind, out _, out _, out _);
            Require(stays == outside, $"An Enum Select is settled only when its other branches give values and nothing else (outside {outside}, shared {shared}).");
            Values("an Enum with branches", graph, select, null, time => time + 1);
        }
    }

    // What the game, the clock or an instance decides is not settled, also when it has a default number.
    private static void VerifyRunningChoices()
    {
        void Runs(GraphSnapshot graph, GraphNodeSnapshot select, string label)
        {
            GraphNodeSnapshot Find(GraphSnapshot scope) => scope.Nodes.Select(node => node.Id == select.Id ? node : node.ChildGraph is { } child ? Find(child) : null).FirstOrDefault(node => node is not null)!;
            Require(SelectSchema.IsNode(Find(FixedChoiceLowering.Lower(graph)).Kind), label + " decides while the effect runs.");
            _ = SpawnableGroupPackage.Compile(graph);
        }
        var (byTime, select) = Chosen(3, 0, (Node("Time"), "index"));
        Runs(byTime, select, "Time");
        Values("Time", byTime, select, null, time => time + 1 + Math.Clamp(Math.Floor(time), 0, 2));
        var property = Node("InputProperty", ("name", "string", "which"));
        var (byGame, gameSelect) = Chosen(3, 0, (property, "index"));
        Runs(byGame, gameSelect, "The game");
        var spawned = Node("SpawnInputFloat");
        var (inside, instanceSelect) = Chosen(3, 0, (spawned, "index"));
        var instance = Node("SpawnableGroup") with { ChildGraph = inside };
        var start = Node("OnStart");
        Runs(new([instance, start], [new(start.Id, instance.Id, "spawn", "then")]), instanceSelect, "A Spawn Input");
    }

    // One group, three uses: each with its own setting, and each program has only its own side.
    private static void VerifyUses()
    {
        var (inside, select) = Chosen(3, 0, []);
        var (which, output) = (Node("GroupInputFloat"), Node("GroupOutputFloat"));
        var body = inside with { Nodes = [.. inside.Nodes, which, output], Connections = [.. inside.Connections, new(which.Id, select.Id, "index"), new(select.Id, output.Id, null, "value")],
            ExposedItems = [new(Guid.NewGuid(), "Shape", "", "", 0, "parameter", [new(which.Id, "value")])] };
        var workspace = new GraphWorkspaceViewModel(new UndoRedoManager());
        workspace.InitializeFromSnapshot(new([Node("GraphGroup") with { ChildGraph = body }], []));
        workspace.SetSelection(workspace.Nodes);
        for (var copy = 1; copy < 3; copy++) workspace.PasteSnapshot(workspace.CreateSelectionSnapshot(), 300 * copy, 0);
        var uses = workspace.Nodes.ToArray();
        for (var use = 1; use < 3; use++) workspace.SetGroupInstanceValue(uses[use], new(uses[use].ChildGraph!.ExposedItems!.Single().Id, [new(JsonSerializer.SerializeToElement((double)use))]));
        var graph = workspace.CreateSnapshot();
        for (var use = 0; use < 3; use++)
        {
            var group = graph.Nodes.Single(node => node.Id == uses[use].Id);
            var lowered = FixedChoiceLowering.Lower(graph).Nodes.Single(node => node.Id == group.Id).ChildGraph!;
            Require(lowered.Nodes.Count(node => node.Kind.Value == "Add") == 1 && !lowered.Nodes.Any(node => SelectSchema.IsNode(node.Kind)), $"Use {use} has only its own side.");
            var add = 1 + use;
            Values($"use {use}", graph, group, group.ChildGraph!.Nodes.Single(node => GroupBoundarySchema.IsOutput(node.Kind)), time => time + add);
        }
        // The same as a group without a choice, but for the value of the Select's own card, which the editor shows.
        var chosen = graph.Nodes.Single(node => node.Id == uses[0].Id);
        var child = chosen.ChildGraph!;
        var keep = child.Nodes.Where(node => node.Kind.Value is "Time" || GroupBoundarySchema.IsInput(node.Kind) || GroupBoundarySchema.IsOutput(node.Kind) ||
            child.Connections.Any(edge => edge.SourceNodeId == node.Id && edge.TargetPortId == "in0")).ToArray();
        var (first, end) = (keep.Single(node => node.Kind.Value == "Add"), keep.Single(node => GroupBoundarySchema.IsOutput(node.Kind)));
        var without = chosen with { ChildGraph = child with { Nodes = keep, Connections = [.. child.Connections.Where(edge => edge.TargetNodeId == first.Id), new(first.Id, end.Id)] } };
        var (made, wanted) = (Instructions(new([chosen], [])), Instructions(new([without], [])));
        Require(made == wanted + 1, $"A settled choice costs one copy: {made} instructions, {wanted} without it.");
    }

    // Both Render Graphs: a wave of the same group is the same program with one side as without a choice.
    private static void VerifyRenderGraphs()
    {
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        var particle = GpuParticleEditorService.Create(graph);
        var snapshot = graph.CreateSnapshot();
        GraphSnapshot Document(GraphSnapshot value, Guid source, string? port)
        {
            var system = snapshot.Nodes.Single(node => node.Id == particle.Id);
            return snapshot with { Nodes = snapshot.Nodes.Select(node => node.Id != system.Id ? node : node with { ChildGraph = node.ChildGraph! with { Nodes = node.ChildGraph.Nodes.Select(draw =>
            {
                if (!GpuRenderGraph.IsRenderer(draw.Kind)) return draw;
                var output = draw.ChildGraph!.Nodes.Single(item => item.Kind.Value == RenderGraphOrientationLowering.RollAxesKind);
                return draw with { ChildGraph = draw.ChildGraph with { Nodes = [.. draw.ChildGraph.Nodes, .. value.Nodes],
                    Connections = [.. draw.ChildGraph.Connections.Where(edge => edge.TargetNodeId != output.Id || edge.TargetPortId != "angle"), .. value.Connections, new(source, output.Id, "angle", port)] } };
            }).ToArray() } }).ToArray() };
        }
        var (choice, select) = Chosen(3, 0, (Number(1), "index"));
        var (clock, side) = (Node("Time"), Node("Add", ("b", "float", 2d)));
        var plain = Document(new([clock, side], [new(clock.Id, side.Id, "a")]), side.Id, null);
        string Program(GraphSnapshot document)
        {
            var system = FixedChoiceLowering.Lower(document).Nodes.Single(node => node.Id == particle.Id);
            return GpuRenderGraph.Compile(system.ChildGraph!.Nodes.Single(node => GpuRenderGraph.IsRenderer(node.Kind)), GpuParticleEditorService.ReadState(system)).Base64;
        }
        _ = SpawnableGroupPackage.Compile(Document(choice, select.Id, "value"));
        Require(Program(Document(choice, select.Id, "value")).Length == Program(plain).Length, "A settled choice in a GPU Render Graph has the instructions of the chosen side alone.");
        var (running, byTime) = Chosen(3, 0, (Node("Time"), "index"));
        Require(Program(Document(running, byTime.Id, "value")).Length > Program(plain).Length, "A running choice has all sides.");
        var (group, _, output) = Doubler(card: true);
        var (late, twice) = (Node("Add", ("b", "float", 100d)), Node("Multiply", ("b", "float", 2d)));
        var withoutGroup = Document(new([clock, late, twice], [new(clock.Id, late.Id, "a"), new(late.Id, twice.Id, "a")]), twice.Id, null);
        Require(Program(Document(new([group], []), group.Id, Out(output))).Length == Program(withoutGroup).Length, "A default from Time in a GPU Render Graph is the time there.");
    }

    // The live preview: another choice needs another program, a number on the chosen side does not.
    private static void VerifyPreview()
    {
        var (graph, select) = Chosen(3, 0, (Number(1), "index"));
        GraphSnapshot Change(GraphNodeSnapshot node, string parameter, double value) => graph with { Nodes = graph.Nodes.Select(item => item.Id != node.Id ? item : item with
            { Parameters = [.. item.Parameters!.Where(old => old.Id != parameter), new(parameter, "float", JsonSerializer.SerializeToElement(value))] }).ToArray() };
        var sides = graph.Nodes.Where(node => node.Kind.Value == "Add").ToArray();
        bool Delta(GraphSnapshot current) => PackageParameterDelta.TryCreatePayload(graph, current, 1, out _);
        Require(Delta(Change(sides[1], "b", 9)), "A number on the chosen side goes to the running preview.");
        Require(!Delta(Change(graph.Nodes.Single(node => node.Kind == GraphNodeKind.Float), "value", 2)), "Another choice compiles again.");
        Require(!Delta(Change(sides[0], "b", 9)), "A number that is not in the program is not sent.");
        var (group, input, _) = Doubler(card: true);
        Require(!PackageParameterDelta.TryCreatePayload(new([group], []), new([Set(group, 5)], []), 1, out _), "A number in place of a card compiles again.");
    }

    private static void Settled(GraphSnapshot graph, GraphNodeSnapshot select, string label)
    {
        var lowered = FixedChoiceLowering.Lower(graph);
        GraphValidator.Validate(lowered);
        Require(!SelectSchema.IsNode(lowered.Nodes.Single(node => node.Id == select.Id).Kind) && lowered.Nodes.Count(node => node.Kind.Value is "Add" or "Divide") <= 1 + graph.Nodes.Count(node => SelectSchema.IsNode(node.Kind)) - 1,
            label + ": only the chosen side is left.");
    }

    private static int Instructions(GraphSnapshot graph)
    {
        var count = 0;
        using (VfxProgram.CollectIrReports(report => count += report.InstructionsAfter)) SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph));
        return count;
    }

    [StructLayout(LayoutKind.Sequential)] private struct Value { public double X, Y, Z, W; public uint Count, Reserved; }
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int RootValue(ulong host, byte[] node, out Value value);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int HostCreate(byte[] bytes, ulong size, uint active, ulong budget, uint events, uint instructions, out ulong host);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int HostAdvance(ulong host, double time, double delta);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int HostRelease(ulong host);

    // Runs the package in Core and compares the value of a card, or of a group's output, in each step.
    private static void Values(string label, GraphSnapshot graph, GraphNodeSnapshot node, GraphNodeSnapshot? output, Func<double, double> expected)
    {
        using var native = new NativeLibraryScope();
        T Export<T>(string name) where T : Delegate => Marshal.GetDelegateForFunctionPointer<T>(NativeLibrary.GetExport(native.Handle, name));
        var (seen, alive) = (Node("Multiply", ("b", "float", 1d)), ParticleEmission.Migrate(ParticleGoalTests.Container()));
        var port = output is null ? GraphNodeDefinition.Find(node.Kind)!.OutputPorts?.FirstOrDefault()?.Id : Out(output);
        graph = new([.. graph.Nodes, seen, .. alive.Nodes], [.. graph.Connections, new(node.Id, seen.Id, "a", port), .. alive.Connections]);
        var bytes = SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph));
        Require(Export<HostCreate>("libera_spawnable_host_create")(bytes, (ulong)bytes.Length, 8, 4 << 20, 128, 10000, out var host) == 0, label + ": the package loads.");
        try
        {
            var (advance, read) = (Export<HostAdvance>("libera_spawnable_host_advance"), Export<RootValue>("libera_spawnable_host_root_value"));
            for (var frame = 0; frame <= 150; frame++)
            {
                Require(advance(host, frame * Frame, frame == 0 ? 0 : Frame) == 0, $"{label}: step {frame} runs.");
                if (frame % 30 != 0) continue;
                Require(read(host, seen.Id.ToByteArray(true), out var value) == 0, label + ": the value can be read.");
                Require(Math.Abs(value.X - expected(frame * Frame)) < 1e-4, $"{label}: {value.X} at {frame * Frame} s, not {expected(frame * Frame)}.");
            }
        }
        finally { Export<HostRelease>("libera_spawnable_host_release")(host); }
    }

    internal sealed class NativeLibraryScope : IDisposable
    {
        public IntPtr Handle { get; } = NativeLibrary.Load(Environment.GetEnvironmentVariable("LIBERAFX_PREVIEW_NATIVE_LIBRARY") ?? throw new InvalidOperationException("LIBERAFX_PREVIEW_NATIVE_LIBRARY is not set."));
        public void Dispose() => NativeLibrary.Free(Handle);
    }

    /// <summary>--group-inputs &lt;directory&gt;: the group from outside and from inside, in English and Japanese.</summary>
    public static void Capture(string directory)
    {
        Directory.CreateDirectory(directory);
        var appearance = new ThemeSettingsService();
        appearance.Apply(appearance.Current with { ColorScheme = "Dark" });
        var text = LocalizationService.Shared;
        var (language, nodes) = (text.SelectedLanguage, text.SelectedNodeLanguage);
        try
        {
            foreach (var id in new[] { "en", "ja" })
            {
                text.SelectedLanguage = text.SelectedNodeLanguage = text.Languages.Single(item => item.Id == id);
                var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
                var group = graph.CreateNode(GraphNodeKind.GraphGroup, 60, 60);
                graph.EnterGraph(group);
                var (clock, input, speed, times, output) = (graph.CreateNode(Kind("Time"), 30, 60), graph.CreateNode(Kind("GroupInputFloat"), 330, 60), graph.CreateNode(Kind("GroupInputFloat"), 330, 320),
                    graph.CreateNode(Kind("Multiply"), 720, 120), graph.CreateNode(Kind("GroupOutputFloat"), 1080, 120));
                graph.RenameNode(speed, "Speed");
                Require(graph.TryConnectNodes(clock, input, out var error, "value") && graph.TryConnectNodes(input, times, out error, "a") && graph.TryConnectNodes(speed, times, out error, "b") &&
                    graph.TryConnectNodes(times, output, out error), error ?? "");
                foreach (var (name, inside) in new[] { ("inside", true), ("outside", false) })
                {
                    if (!inside) graph.NavigateToGraph(0);
                    var view = new GraphEditorView { DataContext = graph };
                    var window = new Window { Content = view, Width = 1400, Height = 560, ShowActivated = false };
                    window.Show();
                    try
                    {
                        for (var turn = 0; turn < 20; turn++) { Dispatcher.UIThread.RunJobs(); Thread.Sleep(20); }
                        using var bitmap = new RenderTargetBitmap(new PixelSize(1400, 560));
                        bitmap.Render(view);
                        bitmap.Save(Path.Combine(directory, $"group-input-{name}-{id}.png"), PngBitmapEncoderOptions.Default);
                    }
                    finally { window.Close(); }
                }
            }
        }
        finally { (text.SelectedNodeLanguage, text.SelectedLanguage) = (nodes, language); }
    }
}
