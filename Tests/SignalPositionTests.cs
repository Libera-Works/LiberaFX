using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;

namespace LiberaFx.Tests;

// #290 (docs/design/global-game-io.md §7): every Output Signal is sent from a place. Its Position pin, else the instance of the
// Spawnable Group it is in, else the effect's place.
internal static class SignalPositionTests
{
    private static readonly double[] Owner = [10, 20, 30];

    public static void Run()
    {
        AtTheRoot();
        InstanceSignals();
        InGroups();
        OwnPosition();
        OneNameInSeveralPlaces();
        EffectNodes();
        CountedFromTheEffect();
        Globals();
        Refusals();
        Console.WriteLine("PASS where an Output Signal was sent (root, groups, Effect nodes, globals)");
    }

    private static void AtTheRoot()
    {
        var (start, card) = (Node("OnStart"), Node("OutputSignal", ("name", "S")));
        var plain = SpawnableGroupPackage.Compile(new([start, card], [Then(start, card)]));
        Require(plain.GameIoPorts.Count == 1, "without a wire the package has no record for the position");
        Plays("the effect's place", plain, "S 10 20 30");

        var place = At(1, 2, 3);
        var wired = SpawnableGroupPackage.Compile(new([start, card, place], [Then(start, card), new(place.Id, card.Id, "position")]));
        Require(wired.GameIoPorts is [_, { SignalPosition: SignalPosition.Always, IsWorld: true, Width: 3, Name: "S" }], "a wire makes one record after the Signal");
        Plays("a wired position", wired, "S 1 2 3");

        var (valued, value) = (Node("OutputSignal", ("name", "S"), ("valueType", 1)), Node("Float", ("value", 4.0)));
        var both = SpawnableGroupPackage.Compile(new([start, valued, place, value], [Then(start, valued), new(place.Id, valued.Id, "position"), new(value.Id, valued.Id, "value")]));
        Require(both.GameIoPorts is [_, { IsSignalValue: true }, { SignalPosition: SignalPosition.Always }], "the position comes after the value");
        Plays("a value and a position", both, "S 1 2 3 = 4");
        _ = SpawnableGroupPackageBinary.Deserialize(SpawnableGroupPackageBinary.Serialize(both));
        // A Matrix fills the event's values, so its position is kept apart from them.
        var matrix = Node("OutputSignal", ("name", "S"), ("valueType", 6));
        const string identity = " = 1 0 0 0 0 1 0 0 0 0 1 0 0 0 0 1";
        Plays("a Matrix and a position", SpawnableGroupPackage.Compile(new([start, matrix, place], [Then(start, matrix), new(place.Id, matrix.Id, "position")])), "S 1 2 3" + identity);
        Plays("a Matrix from the effect's place", SpawnableGroupPackage.Compile(new([start, matrix], [Then(start, matrix)])), "S 10 20 30" + identity);
    }

    // An Instance Output Signal has the effect's place, also with a Matrix.
    private static void InstanceSignals()
    {
        foreach (var type in new[] { 0, 1, 6 })
        {
            var (start, card) = (Node("OnStart"), Node("InstanceOutputSignal", ("name", "S"), ("valueType", type)));
            using var host = new InnerGameIoTests.Host(Compile(Placed(Node("SpawnableGroup") with { ChildGraph = new GraphSnapshot([start, card], [Then(start, card)]) }, 5, 6, 7)), Owner);
            Require(host.Started is [{ InGroup: true } item] && item.Position.SequenceEqual(Owner) && item.Values.Length == new[] { 0, 1, 0, 0, 0, 0, 16 }[type],
                "an Instance Output Signal has the effect's place, value type " + type);
        }
    }

    private static void InGroups()
    {
        Plays("a group with an Instance Matrix", Compile(Placed(Sends("S"), 5, 6, 7)), "S 5 6 7");
        Plays("a group without one", Compile((Sends("S"), [], [])), "S 10 20 30");
        Plays("with a value", Compile(Placed(Sends("S", 9), 5, 6, 7)), "S 5 6 7 = 9");
        // Two groups down: the place of the inner instance; without one, that of the instance around it.
        Plays("the inner group's place", Compile(Placed(Around(Placed(Sends("S"), 1, 1, 1)), 5, 6, 7)), "S 1 1 1");
        Plays("the outer group's place", Compile(Placed(Around((Sends("S"), [], [])), 5, 6, 7)), "S 5 6 7");
        var pack = Node("GraphGroup") with { ChildGraph = new GraphSnapshot([Placed(Sends("S"), 5, 6, 7) is var inner ? inner.Group : null!, .. inner.Others], inner.Edges) };
        var package = SpawnableGroupPackage.Compile(new([pack], []));
        Require(package.ValueRoutes is [{ Width: 3, SignalNodeId: not null }], "through a Graph Group the position still goes with its Signal");
    }

    private static void OwnPosition()
    {
        var group = Sends("S");
        var card = group.ChildGraph!.Nodes.Single(node => node.Kind == GraphNodeKind.OutputSignal);
        var place = At(3, 2, 1);
        group = group with { ChildGraph = group.ChildGraph with { Nodes = [.. group.ChildGraph.Nodes, place], Connections = [.. group.ChildGraph.Connections, new(place.Id, card.Id, "position")] } };
        Plays("a wire in the group wins over its place", Compile(Placed(group, 5, 6, 7)), "S 3 2 1");
        // Drawn by hand: a Group Output into the root's pin.
        var (start, fires, gives, own, at) = (Node("OnStart"), Node("SpawnOutputSignal"), Node("SpawnOutputVector3"), At(7, 8, 9), Node("OutputSignal", ("name", "S")));
        var drawn = Node("SpawnableGroup") with { ChildGraph = new GraphSnapshot([start, fires, gives, own], [Then(start, fires), new(own.Id, gives.Id, "a")]) };
        Plays("wires out of a group", Compile((drawn, [at], [new(drawn.Id, at.Id, "signal", SpawnableGroupSchema.OutputPortId(fires.Id)), new(drawn.Id, at.Id, "position", SpawnableGroupSchema.OutputPortId(gives.Id))])), "S 7 8 9");
    }

    private static void OneNameInSeveralPlaces()
    {
        // The root's own Signal comes from the effect's place, the groups' from theirs.
        var (start, card) = (Node("OnStart"), Node("OutputSignal", ("name", "S")));
        var package = Compile(Placed(Sends("S"), 5, 6, 7), Placed(Sends("S"), 1, 2, 3), (Sends("S"), [], []), (card, [start], [Then(start, card)]));
        Require(package.GameIoPorts is [_, { SignalPosition: SignalPosition.Travelling }], "one name, one port");
        Plays("one name in several places", package, "S 1 2 3; S 10 20 30; S 10 20 30; S 5 6 7");
        // Also inside a group: its own Signal and that of the group in it.
        var inner = Placed(Sends("S"), 1, 2, 3);
        var (begin, sequence, own) = (Node("OnStart"), Node("Sequence"), Node("OutputSignal", ("name", "S")));
        var outer = Node("SpawnableGroup") with
        {
            ChildGraph = new GraphSnapshot([begin, sequence, own, inner.Group, .. inner.Others],
                [Then(begin, sequence), new(sequence.Id, inner.Group.Id, "spawn", SequenceSchema.OutputId(0)), new(sequence.Id, own.Id, "signal", SequenceSchema.OutputId(1)), .. inner.Edges])
        };
        Plays("one name in a group and in the group in it", Compile(Placed(outer, 5, 6, 7)), "S 1 2 3; S 5 6 7");
    }

    private static void EffectNodes()
    {
        InFolder(folder =>
        {
            GraphNodeSnapshot Load(string name, GraphSnapshot graph)
            {
                var path = Path.Combine(folder, name + ".lfxproj");
                GlobalGameIoTests.WriteProject(path, graph);
                return EffectNodeAssets.CreateNode(EffectNodeAssets.Load(path), null, null, 0, 0);
            }
            var (start, card, place) = (Node("OnStart"), Node("OutputSignal", ("name", "Sound")), At(3, 2, 1));
            var plain = Load("plain", new([start, card], [Then(start, card)]));
            Require(Pins(plain).SequenceEqual(["Sound"]), "without a wire there is no pin for the position: " + string.Join(",", Pins(plain)));
            var wired = Load("wired", new([start, card, place], [Then(start, card), new(place.Id, card.Id, "position")]));
            Require(Pins(wired).Order(StringComparer.Ordinal).SequenceEqual(["Sound", "Sound: position"]), "a wired position is a pin: " + string.Join(",", Pins(wired)));
            Plays("an Effect node's position", Compile(Heard(wired)), "Heard 3 2 1");
            Plays("an Effect node without one", Compile(Heard(plain)), "Heard 10 20 30");
            // Groups in the effect bring their places; its own Signal is sent from the place of the copy.
            var inner = Placed(Sends("Sound"), 1, 2, 3);
            var both = Node("Sequence");
            var mixed = Load("mixed", new([start, card, both, inner.Group, .. inner.Others],
                [Then(start, both), new(both.Id, inner.Group.Id, "spawn", SequenceSchema.OutputId(0)), new(both.Id, card.Id, "signal", SequenceSchema.OutputId(1)), .. inner.Edges]));
            Plays("an effect and a group in it", Compile(Heard(PlacedAt(mixed, 5, 6, 7))), "Heard 1 2 3; Heard 5 6 7");
        });
    }

    // #396: an effect that reads its owner counts from where it stands, in an Effect node as alone.
    private static void CountedFromTheEffect()
    {
        InFolder(folder =>
        {
            var count = 0;
            GraphNodeSnapshot Load(params (GraphNodeSnapshot[] Nodes, GraphConnectionSnapshot[] Edges)[] parts)
            {
                var path = Path.Combine(folder, "from-" + count++ + ".lfxproj");
                GlobalGameIoTests.WriteProject(path, new([Node("OwnerMatrix"), .. parts.SelectMany(part => part.Nodes)], [.. parts.SelectMany(part => part.Edges)]));
                return EffectNodeAssets.CreateNode(EffectNodeAssets.Load(path), null, null, 0, 0);
            }
            var (start, card, place) = (Node("OnStart"), Node("OutputSignal", ("name", "Sound")), At(3, 2, 1));
            GraphNodeSnapshot Wired() => Load(([start, card, place], [Then(start, card), new(place.Id, card.Id, "position")])); // a new copy each time
            var wired = Wired();
            Plays("a position in a placed effect", Compile(Heard(PlacedAt(wired, 5, 6, 7))), "Heard 8 8 8");
            Plays("one at its parent's owner", Compile(Heard(wired)), "Heard 13 22 31");
            // Two of them, each in a group: a Signal of one name, the root has only one card for it.
            Plays("two of them", Compile((Around(Sound(PlacedAt(wired, 5, 6, 7))), [], []), (Around(Sound(PlacedAt(Wired(), 50, 6, 7))), [], [])), "Sound 53 8 8; Sound 8 8 8");

            // The place of a group in it, and the effect's own place, both as routes and wires.
            var (inner, both) = (Placed(Sends("Sound"), 1, 2, 3), Node("Sequence"));
            var mixed = Load(([start, card, both, inner.Group, .. inner.Others],
                [Then(start, both), new(both.Id, inner.Group.Id, "spawn", SequenceSchema.OutputId(0)), new(both.Id, card.Id, "signal", SequenceSchema.OutputId(1)), .. inner.Edges]));
            Plays("a placed effect and a group in it", Compile(Heard(PlacedAt(mixed, 5, 6, 7))), "Heard 5 6 7; Heard 6 8 10");

            // A World Position from the game: as it is, and moved by the graph.
            var (target, up, sum) = (Node("InputProperty", ("name", "Target"), ("valueType", GlobalGameIo.WorldPositionType)), At(0, 1, 0), Node("AddVector3"));
            var reads = Load(([start, card, target], [Then(start, card), new(target.Id, card.Id, "position", "value")]));
            var moves = Load(([start, card, target, up, sum], [Then(start, card), new(target.Id, sum.Id, "a", "value"), new(up.Id, sum.Id, "b"), new(sum.Id, card.Id, "position")]));
            foreach (var (effect, expected) in new[] { (reads, "Heard 100 -4 9"), (moves, "Heard 100 -3 9") })
            {
                var world = At(100, -4, 9);
                var pin = effect.ChildGraph!.Nodes.Single(node => node.Name == "Target");
                var (group, others, edges) = Heard(PlacedAt(effect, 5, 6, 7));
                Plays("a World Position through a placed effect", Compile((group, [.. others, world], [.. edges, new(world.Id, group.Id, SpawnableGroupSchema.PortId(pin.Id))])), expected);
            }

            // An effect in a placed effect: its place counts from the effect around it.
            var nested = Sound(PlacedAt(Wired(), 1, 1, 1));
            var around = Load(([start, nested.Group, .. nested.Others], [new(start.Id, nested.Group.Id, "spawn", "then"), .. nested.Edges]));
            Plays("a placed effect in a placed effect", Compile(Heard(PlacedAt(around, 5, 6, 7))), "Heard 9 9 9");
        });
    }

    private static void Globals()
    {
        GlobalGameIo.Current = [new(Guid.NewGuid(), "PlaySound", GlobalGameIo.OutputSignal)];
        try
        {
            GraphNodeSnapshot Sends()
            {
                var (start, card) = (Node("OnStart"), GlobalGameIoTests.Global("OutputSignal", GlobalGameIo.Current[0]));
                return Node("SpawnableGroup") with { ChildGraph = new GraphSnapshot([start, card], [Then(start, card)]) };
            }
            var package = Compile(Placed(Sends(), 5, 6, 7), Placed(Sends(), 1, 2, 3));
            Require(package.GlobalGameIo.Count == 2 && package.GlobalGameIo.All(global => package.GameIoPorts[global.Port].Kind == GameIoPortKind.OutputSignal) &&
                package.GameIoPorts.Count(port => port.SignalPosition != SignalPosition.None) == 2, "a global Output Signal has its position too");
            _ = SpawnableGroupPackageBinary.Deserialize(SpawnableGroupPackageBinary.Serialize(package));
            Require(Compile((Sends(), [], []), (Sends(), [], [])).GlobalGameIo.Count == 1, "without positions one id is one port");
            InFolder(folder =>
            {
                var path = Path.Combine(folder, "global.lfxproj");
                var (start, card) = (Node("OnStart"), GlobalGameIoTests.Global("OutputSignal", GlobalGameIo.Current[0]));
                GlobalGameIoTests.WriteProject(path, new([start, card], [Then(start, card)]));
                var effect = EffectNodeAssets.CreateNode(EffectNodeAssets.Load(path), null, null, 0, 0);
                Require(Compile(PlacedAt(effect, 5, 6, 7)).ValueRoutes is [{ Width: 3 }], "a global in an Effect node is sent from the place of the copy");
                Require(Compile((effect, [], [])).ValueRoutes.Count == 0, "without a wire into its Matrix the copy is where the effect is");
            });
        }
        finally { GlobalGameIo.ResetCurrent(); }
    }

    private static void Refusals()
    {
        var (start, both, first, second, place) = (Node("OnStart"), Node("Sequence"), Node("OutputSignal", ("name", "S")), Node("OutputSignal", ("name", "S")), At(1, 2, 3));
        var pack = Node("GraphGroup") with { ChildGraph = new GraphSnapshot([start, first, place], [Then(start, first), new(place.Id, first.Id, "position")]) };
        var other = Node("GraphGroup") with { ChildGraph = new GraphSnapshot([both with { Id = Guid.NewGuid() }, second], []) };
        try { SpawnableGroupPackage.Compile(new([pack, other], [])); }
        catch (InvalidDataException ex) when (ex.Message.Contains("position", StringComparison.Ordinal)) { return; }
        throw new InvalidOperationException("Signal positions: a position of one of two cards must be refused.");
    }

    // ---- Playing ----

    // Every Output Signal of the root: "name x y z [= value]", sorted. The effect is at Owner.
    private static void Plays(string label, SpawnableGroupPackage package, string expected)
    {
        using var host = new InnerGameIoTests.Host(package, Owner);
        var heard = string.Join("; ", host.Started.Where(item => !item.InGroup && package.GameIoPorts[(int)item.Port].Kind == GameIoPortKind.OutputSignal)
            .Select(item => $"{package.GameIoPorts[(int)item.Port].Name} {Text(item.Position)}" + (item.Values.Length > 0 ? " = " + Text(item.Values) : "")).Order(StringComparer.Ordinal));
        Require(heard == expected, $"{label}: heard '{heard}', expected '{expected}'");
    }

    private static string Text(double[] values) => string.Join(' ', values.Select(value => value.ToString("0.###", System.Globalization.CultureInfo.InvariantCulture)));

    // ---- Graphs ----

    // On Start of an instance fires the card.
    private static GraphNodeSnapshot Sends(string name, double? value = null)
    {
        var (start, card) = (Node("OnStart"), value is null ? Node("OutputSignal", ("name", name)) : Node("OutputSignal", ("name", name), ("valueType", 1)));
        var number = value is { } amount ? Node("Float", ("value", amount)) : null;
        return Node("SpawnableGroup") with
        {
            ChildGraph = new GraphSnapshot(number is null ? [start, card] : [start, card, number],
                number is null ? [Then(start, card)] : [Then(start, card), new(number.Id, card.Id, "value")])
        };
    }

    private static (GraphNodeSnapshot Group, GraphNodeSnapshot[] Others, GraphConnectionSnapshot[] Edges) Placed(GraphNodeSnapshot group, double x, double y, double z)
    {
        var place = Node("Transform", ("position", new[] { x, y, z }));
        return (group, [place], [new(place.Id, group.Id, InstanceMatrixLowering.PortId, "value")]);
    }

    private static (GraphNodeSnapshot Group, GraphNodeSnapshot[] Others, GraphConnectionSnapshot[] Edges) PlacedAt(GraphNodeSnapshot effect, double x, double y, double z)
    {
        var place = Node("Transform", ("position", new[] { x, y, z }));
        return (effect, [place], [new(place.Id, effect.Id, SpawnableGroupSchema.PortId(EffectNodeSchema.MatrixInput(effect.ChildGraph)!.Id), "value")]);
    }

    private static GraphNodeSnapshot Around((GraphNodeSnapshot Group, GraphNodeSnapshot[] Others, GraphConnectionSnapshot[] Edges) inner)
    {
        var start = Node("OnStart");
        return Node("SpawnableGroup") with { ChildGraph = new GraphSnapshot([start, inner.Group, .. inner.Others], [new(start.Id, inner.Group.Id, "spawn", "then"), .. inner.Edges]) };
    }

    // The outputs "Sound" of an Effect node into a card of the parent.
    private static (GraphNodeSnapshot, GraphNodeSnapshot[], GraphConnectionSnapshot[]) Heard(GraphNodeSnapshot effect) => Heard((effect, [], []));

    private static (GraphNodeSnapshot, GraphNodeSnapshot[], GraphConnectionSnapshot[]) Heard((GraphNodeSnapshot Group, GraphNodeSnapshot[] Others, GraphConnectionSnapshot[] Edges) effect)
    {
        var card = Node("OutputSignal", ("name", "Heard"));
        var pins = SpawnableGroupSchema.Effective(GraphNodeDefinition.Find(effect.Group.Kind)!, effect.Group.ChildGraph).OutputPorts!;
        var edges = pins.Where(pin => pin.Name is "Sound" or "Sound: position")
            .Select(pin => new GraphConnectionSnapshot(effect.Group.Id, card.Id, pin.Name == "Sound" ? "signal" : "position", pin.Id));
        return (effect.Group, [.. effect.Others, card], [.. effect.Edges, .. edges]);
    }

    // The same, sent on under its own name.
    private static (GraphNodeSnapshot Group, GraphNodeSnapshot[] Others, GraphConnectionSnapshot[] Edges) Sound((GraphNodeSnapshot, GraphNodeSnapshot[], GraphConnectionSnapshot[]) effect)
    {
        var (group, others, edges) = Heard(effect);
        return (group, [.. others.Select(node => node.Kind != GraphNodeKind.OutputSignal ? node : node with { Parameters = Node("OutputSignal", ("name", "Sound")).Parameters })], edges);
    }

    private static string[] Pins(GraphNodeSnapshot effect) =>
        SpawnableGroupSchema.Effective(GraphNodeDefinition.Find(effect.Kind)!, effect.ChildGraph).OutputPorts!.Select(pin => pin.Name).Where(name => name.StartsWith("Sound", StringComparison.Ordinal)).ToArray();

    // On Start plays every group once.
    private static SpawnableGroupPackage Compile(params (GraphNodeSnapshot Group, GraphNodeSnapshot[] Others, GraphConnectionSnapshot[] Edges)[] parts)
    {
        var (start, all) = (Node("OnStart"), Node("Sequence", ("outputs", Math.Max(2, parts.Length))));
        var spawned = parts.Where(part => part.Group.Kind == GraphNodeKind.SpawnableGroup).ToArray();
        // The root has one On Start: a part with its own card uses it as well.
        var others = parts.SelectMany(part => part.Others).Where(node => node.Kind.Value != start.Kind.Value).ToArray();
        var own = parts.Except(spawned).Select(part => part.Group).ToArray();
        var known = parts.SelectMany(part => part.Others).Except(others).Select(node => node.Id).ToHashSet();
        var graph = new GraphSnapshot([start, all, .. spawned.Select(part => part.Group), .. own, .. others],
        [
            Then(start, all), .. spawned.Select((part, index) => new GraphConnectionSnapshot(all.Id, part.Group.Id, "spawn", SequenceSchema.OutputId(index))),
            .. own.Select((card, index) => new GraphConnectionSnapshot(all.Id, card.Id, "signal", SequenceSchema.OutputId(spawned.Length + index))),
            .. parts.SelectMany(part => part.Edges).Where(edge => !known.Contains(edge.SourceNodeId))
        ]) { AutoDestroyWhenIdle = false };
        GraphValidator.Validate(graph);
        return SpawnableGroupPackage.Compile(graph);
    }

    private static void InFolder(Action<string> action)
    {
        var folder = Path.Combine(Environment.GetEnvironmentVariable("LIBERAFX_DATA_ROOT") is { Length: > 0 } root ? root : Path.GetTempPath(), "positions-" + Guid.NewGuid().ToString("N")[..8]);
        Directory.CreateDirectory(folder);
        try { action(folder); }
        finally { Directory.Delete(folder, true); }
    }

    private static GraphNodeSnapshot At(double x, double y, double z) => Node("FloatX3", ("value", new[] { x, y, z }));
    private static GraphNodeSnapshot Node(string kind, params (string Id, object Value)[] values) => InnerGameIoTests.Node(kind, values);
    private static GraphConnectionSnapshot Then(GraphNodeSnapshot from, GraphNodeSnapshot to) => new(from.Id, to.Id, "signal", "then");

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException("Signal positions: " + message);
    }
}
