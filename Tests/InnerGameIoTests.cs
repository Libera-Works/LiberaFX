using System.Runtime.InteropServices;
using System.Text.Json;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Preview;

namespace LiberaFx.Tests;

// #369 R4 (docs/design/root-as-spawnable.md §8): Game I/O and Current Camera cards inside Graph Groups, Spawnable Groups and
// Effect nodes.
internal static class InnerGameIoTests
{
    public static void Run()
    {
        Inputs();
        Names();
        Cameras();
        Outputs();
        SignalOutputs();
        Nested();
        EffectNodes();
        OwnValues();
        InstanceMatrices();
        Places();
        PlaysInputs();
        PlaysInstanceMatrices();
        Console.WriteLine("PASS Game I/O inside groups (ports, names, cameras, value routes, Effect nodes, played inputs)");
    }

    private static void Inputs()
    {
        var (power, hit, ping) = (Node("InputProperty", ("name", "Power"), ("valueType", 2)), Node("InputSignal", ("name", "Hit"), ("valueType", 2)), Node("InputSignal", ("name", "Ping")));
        var (sum, echo, done) = (Node("AddVector3"), Node("InstanceOutputSignal", ("name", "echo"), ("valueType", 2)), Node("OutputSignal", ("name", "Done")));
        var group = Group([power, hit, ping, sum, echo, done], new(power.Id, sum.Id, "a", "value"), new(hit.Id, echo.Id, "signal", "then"),
            new(hit.Id, echo.Id, "value", "value"), new(ping.Id, done.Id, "signal", "then"));
        // The same cards in a Graph Group need no Spawn Input.
        foreach (var graph in new[] { Started(group), new GraphSnapshot([Node("GraphGroup") with { ChildGraph = group.ChildGraph! with { Nodes = [power, sum], Connections = [group.ChildGraph.Connections[0]] } }], []) })
        {
            GraphValidator.Validate(graph);
            var package = Compile(graph);
            Require(package.GameIoPorts.Count(port => port.Name == "Power") == 1 && package.GameIoPorts.Single(port => port.Name == "Power") is { Width: 3, Kind: GameIoPortKind.InputProperty, IsSignalValue: false },
                "an Input Property in a group is a port of the effect");
            if (package.Templates.Count == 0) continue;
            Require(Names(package) == "Done,Hit,Hit,Ping,Power", "every card has its port: " + Names(package));
            var template = package.Templates.Single();
            Require(template.LiveInputs!.Count == 2 && template.SignalInputs!.Count == 2 && template.SignalOutputs!.Count == 1 && package.ValueRoutes.Count == 0, "inputs are live, a Signal without a value needs no route");
            var value = package.GameIoPorts.Single(port => port is { Name: "Hit", IsSignalValue: true });
            Require(template.LiveInputs.Any(input => input.SourceNodeId == value.NodeId), "the group reads the port with the Signal's value");
        }
    }

    private static void Names()
    {
        GraphNodeSnapshot Reads(int type, string kind = "InputProperty") => Node(kind, ("name", "Power"), ("valueType", type));
        var (one, two) = (Group([Reads(0)]) with { Name = "One" }, Group([Reads(0)]) with { Name = "Two" });
        var own = Reads(0);
        Require(Names(Compile(new([own, one, two], []))) == "Power", "one name is one entry, wherever its cards are");
        Refuses("one name with two types", "Power", () => Compile(new([own, Group([Reads(2)])], [])));
        Refuses("one name with two kinds", "Input Signal", () => Compile(new([own, Group([Node("InputSignal", ("name", "Power"))])], [])));
        Refuses("two cards of the root", "unique", () => Compile(new([own, Reads(0), one], [])));
        // Each Input Signal card fires: the one port leads to both groups.
        var (left, right) = (Node("InputSignal", ("name", "Go")), Node("InputSignal", ("name", "Go")));
        var (a, b) = (Node("InstanceOutputSignal", ("name", "a")), Node("InstanceOutputSignal", ("name", "b")));
        var package = Compile(new([Group([left, a], new GraphConnectionSnapshot(left.Id, a.Id, "signal", "then")), Group([right, b], new GraphConnectionSnapshot(right.Id, b.Id, "signal", "then"))], []));
        Require(Names(package) == "Go" && package.Templates.All(template => template.SignalInputs!.Count == 1), "both groups take the Signal");
        // Outputs without a value join; an output with a value from the root and from a group does not.
        var value = Node("OutputProperty", ("name", "Heat"));
        var number = Node("Float");
        var inner = Outputs("OutputProperty", "Heat", "Float", 0);
        Refuses("a value from the root and from a group", "Heat", () => Compile(new([number, value, inner.Group], [new(number.Id, value.Id, "value")])));
        // The value of an Output Signal travels with its Signal, so the root may have one of its own; two stay an error.
        foreach (var (type, source, rows) in new[] { (1, "Float", 1), (6, "MatrixCompose", 4) })
        {
            GraphNodeSnapshot[] Sound() => [Node("OnStart"), Node(source), Node("OutputSignal", ("name", "Sound"), ("valueType", type))];
            GraphConnectionSnapshot[] Wires(GraphNodeSnapshot[] nodes) => [new(nodes[0].Id, nodes[2].Id, "signal", "then"), new(nodes[1].Id, nodes[2].Id, "value", source == "MatrixCompose" ? "value" : null)];
            GraphNodeSnapshot InGroup() => Sound() is var nodes ? Group(nodes, Wires(nodes)) : null!;
            var root = Sound();
            var both = Compile(new([.. root, InGroup(), InGroup()], Wires(root)));
            Require(both.GameIoPorts.Count == 2 && both.ValueRoutes.Count == 2 * rows && both.ValueRoutes.All(route => route.SignalNodeId is not null) &&
                both.GameIoPorts.Single(port => port.IsSignalValue).RuntimeNodeIds!.SequenceEqual(both.ValueRoutes.Take(rows).Select(route => route.TargetNodeId)), "an Output Signal has values of the root and of groups");
            var pack = Sound();
            Refuses("two values outside of Spawnable Groups", "Sound", () => Compile(new([.. root, Node("GraphGroup") with { ChildGraph = new GraphSnapshot(pack, Wires(pack)) }, InGroup()], Wires(root))));
        }
        // Without its Signal the value of a card in a group is sent by nobody.
        var (lone, silent) = (Node("Float"), Node("OutputSignal", ("name", "Sound"), ("valueType", 1)));
        Require(Compile(new([Group([lone, silent], new GraphConnectionSnapshot(lone.Id, silent.Id, "value"))], [])).ValueRoutes.Count == 0, "a value without its Signal has no route");
    }

    private static void Cameras()
    {
        GraphNodeSnapshot Group(string view)
        {
            var (camera, axes, anchor) = (Node("CurrentCamera", ("view", view)), Node("MatrixAxes"), Node("InstanceOutputProperty", ("name", "cut")));
            return InnerGameIoTests.Group([camera, axes, anchor], new(camera.Id, axes.Id, "matrix", "matrix"), new(camera.Id, anchor.Id, "value", "cut"));
        }
        var package = Compile(new([Group("Game"), Group("Game"), Group("Menu"), Node("CurrentCamera")], []));
        Require(package.GameIoPorts.Count == 8 && package.GameIoPorts.Count(port => port.Name.EndsWith(".Menu", StringComparison.Ordinal)) == 4,
            "cards of one View share one set of inputs: " + Names(package));
        Require(package.Templates.All(template => template.LiveInputs!.Count == 5), "a group takes only the camera values it reads, live");
    }

    private static (GraphNodeSnapshot Group, GraphNodeSnapshot Card) Outputs(string kind, string name, string source, int type)
    {
        var (from, card) = (Node(source), Node(kind, ("name", name), ("valueType", type)));
        return (Group([from, card], new GraphConnectionSnapshot(from.Id, card.Id, "value", source == "MatrixCompose" ? "value" : null)), card);
    }

    private static void Outputs()
    {
        foreach (var (source, type, width) in new[] { ("Float", 0, 1), ("FloatX3", 2, 3), ("Color", 4, 4), ("Bool", 6, 1), ("FloatX3", 7, 3), ("MatrixCompose", 5, 16) })
        {
            var (group, _) = Outputs("OutputProperty", "Heat", source, type);
            var (second, _) = Outputs("OutputProperty", "Heat", source, type);
            var package = Compile(new([group, second], []));
            var port = package.GameIoPorts.Single();
            var rows = width == 16 ? 4 : 1;
            Require(port.Width == width && package.ValueRoutes.Count == 2 * rows && package.ValueRoutes.All(route => route.SignalNodeId is null && route.Width == Math.Min(width, 4)),
                $"{source}: a value route per group ({package.ValueRoutes.Count})");
            foreach (var routes in package.ValueRoutes.GroupBy(route => route.SourceContainerId))
                Require(routes.Select(route => route.TargetNodeId).SequenceEqual(port.RuntimeNodeIds!), $"{source}: the routes write what the port reads");
            var read = SpawnableGroupPackageBinary.Deserialize(SpawnableGroupPackageBinary.Serialize(package));
            Require(read.ValueRoutes.SequenceEqual(package.ValueRoutes), "the routes survive the package");
        }
        // Drawn by hand: a Group Output's value to the root's card does the same.
        var (number, output, heat) = (Node("Float"), Node("SpawnOutputFloat"), Node("OutputProperty", ("name", "Heat")));
        var drawn = Group([number, output], new GraphConnectionSnapshot(number.Id, output.Id, "a"));
        Require(Compile(new([drawn, heat], [new(drawn.Id, heat.Id, "value", SpawnableGroupSchema.OutputPortId(output.Id))])).ValueRoutes is [{ Width: 1 }], "a wire from a Group Output to an Output Property is a route");
    }

    private static void SignalOutputs()
    {
        GraphNodeSnapshot Fires(string kind, int type, string source)
        {
            var (start, value, card) = (Node("OnStart"), Node(source), Node(kind, ("name", "Sound"), ("valueType", type)));
            return Group([start, value, card], new(start.Id, card.Id, "signal", "then"), new(value.Id, card.Id, "value", source == "MatrixCompose" ? "value" : null));
        }
        foreach (var (type, source, rows) in new[] { (1, "Float", 1), (6, "MatrixCompose", 4) })
        {
            var package = Compile(new([Fires("OutputSignal", type, source), Fires("OutputSignal", type, source)], []));
            var port = package.GameIoPorts.Single(item => item.IsSignalValue);
            Require(package.GameIoPorts.Count == 2 && package.ValueRoutes.Count == 2 * rows && package.SignalRoutes.Count == 2, "one entry, a route per group");
            foreach (var template in package.Templates)
                Require(package.ValueRoutes.Where(route => route.SourceContainerId == template.ContainerId).ToArray() is var routes &&
                    routes.All(route => route.SignalNodeId == template.SignalOutputs!.Single().TemplateNodeId) && routes.Select(route => route.TargetNodeId).SequenceEqual(port.RuntimeNodeIds!),
                    "the value goes with its Signal");
        }
    }

    // A card two Spawnable Groups and a Graph Group down.
    private static void Nested()
    {
        var inner = Outputs("OutputProperty", "Heat", "FloatX3", 2).Group;
        var pack = Node("GraphGroup") with { ChildGraph = new GraphSnapshot([inner], []) };
        var outer = Group([pack]);
        var package = Compile(new([outer], []));
        Require(package.ValueRoutes is [var first, var second] && first.SourceContainerId == inner.Id && second.SourceContainerId == outer.Id &&
            first.TargetNodeId == second.SourceNodeId && second.TargetNodeId == package.GameIoPorts.Single().NodeId, "inner scopes first, one route per scope");
        var matrix = Compile(new([Group([Outputs("OutputProperty", "Heat", "MatrixCompose", 5).Group])], []));
        Require(matrix.ValueRoutes.Count == 8 && matrix.ValueRoutes.Take(4).Select(route => route.TargetNodeId).SequenceEqual(matrix.ValueRoutes.Skip(4).Select(route => route.SourceNodeId)), "a Matrix goes up in rows");
        var input = Node("InputSignal", ("name", "Hit"), ("valueType", 2));
        var echo = Node("InstanceOutputSignal", ("name", "echo"), ("valueType", 2));
        var deep = Compile(new([Group([Group([input, echo], new(input.Id, echo.Id, "signal", "then"), new(input.Id, echo.Id, "value", "value"))])], []));
        Require(deep.Templates.All(template => template.LiveInputs!.Count == 1 && template.SignalInputs!.Count == 1), "an input goes down one group at a time");
    }

    private static void EffectNodes()
    {
        var folder = Path.Combine(Environment.GetEnvironmentVariable("LIBERAFX_DATA_ROOT")!, "inner-" + Guid.NewGuid().ToString("N")[..8]);
        Directory.CreateDirectory(folder);
        try
        {
            GlobalGameIo.Current = [new(Guid.NewGuid(), "PlaySound", GlobalGameIo.OutputSignal, "Float")];
            var path = Path.Combine(folder, "child.lfxproj");
            var (power, sum) = (Node("InputProperty", ("name", "Power"), ("valueType", 2)), Node("AddVector3"));
            var (hit, sound, strength) = (Node("InputSignal", ("name", "Hit"), ("valueType", 1)), Node("OutputSignal", ("name", "Sound"), ("valueType", 1)), Node("Float"));
            var play = GlobalGameIoTests.Global("OutputSignal", GlobalGameIo.Current[0]);
            var both = Node("Sequence");
            var inside = Group([power, sum, hit, sound, both, play, strength], new(power.Id, sum.Id, "a", "value"), new(hit.Id, both.Id, "signal", "then"), new(both.Id, sound.Id, "signal", SequenceSchema.OutputId(0)),
                new(hit.Id, sound.Id, "value", "value"), new(both.Id, play.Id, "signal", SequenceSchema.OutputId(1)), new(strength.Id, play.Id, "value"));
            GlobalGameIoTests.WriteProject(path, Started(inside, Node("CurrentCamera")));
            var effect = EffectNodeAssets.Load(path);
            var (first, second) = (EffectNodeAssets.CreateNode(effect, null, null, 0, 0), EffectNodeAssets.CreateNode(effect, null, null, 0, 300));
            var pins = SpawnableGroupSchema.Effective(GraphNodeDefinition.Find(first.Kind)!, first.ChildGraph);
            string Pin(string name, bool output = false) => output ? pins.OutputPorts!.Single(port => port.Name == name).Id : pins.InputPorts!.Single(port => port.Name == name).Id;
            Require(new[] { "Power", "Hit", "Hit: value" }.All(name => Pin(name).Length > 0) && new[] { "Sound", "Sound: value" }.All(name => Pin(name, true).Length > 0) &&
                !pins.OutputPorts!.Any(port => port.Name.Contains("PlaySound")), "cards in a group of the effect are pins too; a global is none");
            // The parent sends the child's sound on, and plays the effect twice, once inside its own group.
            var card = Node("OutputSignal", ("name", "Heard"), ("valueType", 1));
            var graph = Started(first, card, Group([second])) is var made ? made with
            {
                Connections = [.. made.Connections, new(first.Id, card.Id, "signal", Pin("Sound", true)), new(first.Id, card.Id, "value", Pin("Sound: value", true))]
            } : made;
            GraphValidator.Validate(graph);
            var package = Compile(graph);
            Require(package.GameIoPorts.Count(port => port.Name == "Heard") == 2 && package.GlobalGameIo.Count == 2 && package.GameIoPorts.Count(port => port.Name.StartsWith("__LFX_CAMERA", StringComparison.Ordinal)) == 4 &&
                !package.GameIoPorts.Any(port => port.Name is "Power" or "Hit" or "Sound"), "the parent has its own names, the globals and the camera: " + Names(package));
            Require(package.ValueRoutes.All(route => route.SignalNodeId is not null), "every value goes with its Signal");
            // Nested copies of the sound: from the group to the copy, from the copy to the parent; twice, and once more through the parent's group.
            var ports = package.GameIoPorts.Where(port => port.IsSignalValue).Select(port => port.NodeId).ToHashSet();
            Require(package.ValueRoutes.Count(route => ports.Contains(route.TargetNodeId)) == 3, "each output with a value has a way to the root");
            _ = SpawnableGroupPackageBinary.Deserialize(SpawnableGroupPackageBinary.Serialize(package));
            // Drawn by hand in the effect, from the outputs of its group to its card: the value goes with its Signal here too.
            var (start, one, fires, gives, heard) = (Node("OnStart"), Node("Float"), Node("SpawnOutputSignal"), Node("SpawnOutputFloat"), Node("OutputSignal", ("name", "Sound"), ("valueType", 1)));
            var drawn = Group([start, one, fires, gives], new(start.Id, fires.Id, "signal", "then"), new(one.Id, gives.Id, "a"));
            path = Path.Combine(folder, "drawn.lfxproj");
            var begin = Node("OnStart");
            GlobalGameIoTests.WriteProject(path, new([begin, drawn, heard], [new(begin.Id, drawn.Id, "spawn", "then"), new(drawn.Id, heard.Id, "signal", SpawnableGroupSchema.OutputPortId(fires.Id)),
                new(drawn.Id, heard.Id, "value", SpawnableGroupSchema.OutputPortId(gives.Id))]));
            var placed = EffectNodeAssets.CreateNode(EffectNodeAssets.Load(path), null, null, 0, 0);
            var routes = Compile(Started(placed)).ValueRoutes;
            Require(routes is [{ SignalNodeId: not null }], "a drawn Signal and value stay together in an Effect node");
        }
        finally
        {
            GlobalGameIo.ResetCurrent();
            Directory.Delete(folder, true);
        }
    }

    // A value that one use of a group gives to a card in it goes with the card.
    private static void OwnValues()
    {
        var (card, number) = (Node("OutputProperty", ("name", "Power"), ("valueType", 0)), Node("Float"));
        GroupExposedItem Exposed(GraphNodeSnapshot node, string parameter) => new(Guid.NewGuid(), parameter, "", "", 0, "parameter", [new(node.Id, parameter)]);
        var (name, value) = (Exposed(card, "name"), Exposed(number, "value"));
        GraphNodeSnapshot Use(string kind, string own) => Node(kind) with
        {
            ChildGraph = new GraphSnapshot([card, number], [new(number.Id, card.Id, "value")]) { ExposedItems = [name, value] },
            GroupOverrides = [new(name.Id, [new(JsonSerializer.SerializeToElement(own))]), new(value.Id, [new(JsonSerializer.SerializeToElement(5d))])]
        };
        foreach (var kind in new[] { "GraphGroup", "SpawnableGroup" })
            Require(Names(Compile(new([Use(kind, "Might")], []))) == "Might", $"a use of a {kind} gives a card its own name");
        VfxProgram.Compile(new([Use("GraphGroup", "Might")], [])); // a program without a package
        var copy = EffectNodeAssets.ToTemplate(new([Use("GraphGroup", "Might")], []), Guid.NewGuid(), "own");
        Require(copy.Nodes.Any(node => node.Kind.Value == "SpawnOutputFloat" && node.Name == "Might"), "the pin of an Effect node has the use's name");
        Require(copy.Nodes.Single(node => node.Kind == GraphNodeKind.GraphGroup).GroupOverrides is [{ } kept] && kept.ItemId == value.Id, "the other values stay values of the use, as a linked group needs them");
        Require(Names(Compile(new([Node("SpawnableGroup") with { ChildGraph = copy }], []))).Length == 0, "the copy compiles");
    }

    // The instances' own nodes take and give a Matrix as well: its four rows are one port.
    private static void InstanceMatrices()
    {
        var failed = new List<string>();
        foreach (var (kind, type) in new[] { ("InstanceOutputProperty", 5), ("InstanceOutputSignal", 6), ("InstanceInputProperty", 5), ("InstanceInputSignal", 6) })
        {
            var (card, start) = (Node(kind, ("name", "Pose"), ("valueType", type)), Node("OnStart"));
            GraphNodeSnapshot group;
            if (kind.Contains("Output"))
            {
                var matrix = Node("MatrixCompose");
                group = Group([matrix, card, start], [new(matrix.Id, card.Id, "value", "value"), .. type == 6 ? new[] { new GraphConnectionSnapshot(start.Id, card.Id, "signal", "then") } : []]);
            }
            else
            {
                var (axes, own) = (Node("MatrixAxes"), Node("InstanceOutputProperty", ("name", "at"), ("valueType", 2)));
                group = Group([card, axes, own], new(card.Id, axes.Id, "matrix", "value"), new(axes.Id, own.Id, "value", "translation"));
            }
            try
            {
                foreach (var graph in new[] { Started(group), Started(Group([group])) })
                {
                    GraphValidator.Validate(graph);
                    var package = Compile(graph);
                    _ = SpawnableGroupPackageBinary.Deserialize(SpawnableGroupPackageBinary.Serialize(package));
                }
            }
            catch (InvalidDataException ex) { failed.Add($"{kind}: {ex.Message}"); }
        }
        Require(failed.Count == 0, "a Matrix in an instance's own nodes: " + string.Join(" | ", failed));
    }

    private static void Places()
    {
        var particle = Node("CpuParticle", []) is var made && made.ChildGraph is null ? made with { ChildGraph = new GraphSnapshot([Node("InputProperty", ("name", "Power"))], []) } : made;
        Refuses("Game I/O in a particle", "Spawnable Group", () => GraphValidator.Validate(new([particle], [])));
        Require(NodeAvailability.IsUsable(GraphNodeDefinition.Find(new GraphNodeKind("CurrentCamera"))!, NodePlace.Spawnable), "Current Camera is offered in a Spawnable Group");
    }

    // ---- Played by Core ----

    private static GraphSnapshot PlayedGraph()
    {
        var (power, ping, both, report, done) = (Node("InputProperty", ("name", "Power")), Node("InputSignal", ("name", "Ping")), Node("Sequence"),
            Node("InstanceOutputSignal", ("name", "report"), ("valueType", 1)), Node("OutputSignal", ("name", "Done")));
        var (hit, echo) = (Node("InputSignal", ("name", "Hit"), ("valueType", 1)), Node("InstanceOutputSignal", ("name", "echo"), ("valueType", 1)));
        return Started(Group([power, ping, both, report, done, hit, echo], new(ping.Id, both.Id, "signal", "then"), new(both.Id, report.Id, "signal", SequenceSchema.OutputId(0)),
            new(both.Id, done.Id, "signal", SequenceSchema.OutputId(1)), new(power.Id, report.Id, "value", "value"), new(hit.Id, echo.Id, "signal", "then"), new(hit.Id, echo.Id, "value", "value")));
    }

    private static void PlaysInputs()
    {
        using var host = new Host(Compile(PlayedGraph()));
        host.Set("Power", 5);
        host.Advance(1);
        host.Advance(2);
        host.Fire("Ping");
        var events = host.Events();
        Require(events.Count(item => item.InGroup) == 1 && events.Single(item => item.InGroup).Value == 5, "a running instance reads the property: " + string.Join(", ", events));
        Require(events.Count(item => !item.InGroup) == 1, "its Output Signal is the effect's: " + string.Join(", ", events));
    }

    // In by a property and by a Signal, out by a property and by a Signal: all 16 values, for one instance.
    private static void PlaysInstanceMatrices()
    {
        var (set, get, hit, echo) = (Node("InstanceInputProperty", ("name", "Set"), ("valueType", 5)), Node("InstanceOutputProperty", ("name", "Get"), ("valueType", 5)),
            Node("InstanceInputSignal", ("name", "Hit"), ("valueType", 6)), Node("InstanceOutputSignal", ("name", "Echo"), ("valueType", 6)));
        var group = Group([set, get, hit, echo], new(set.Id, get.Id, "value", "value"), new(hit.Id, echo.Id, "signal", "then"), new(hit.Id, echo.Id, "value", "value"));
        using var host = new Host(Compile(Started(group)));
        host.Advance(1);
        host.Events();
        var (one, two) = (Enumerable.Range(1, 16).Select(value => (double)value).ToArray(), Enumerable.Range(21, 16).Select(value => (double)value).ToArray());
        host.SetInstance(group.Id, 1, "Set", one);
        host.FireInstance(group.Id, 1, "Hit", two);
        host.Advance(2);
        var sent = host.Events().Where(item => item.InGroup).ToArray();
        Require(sent.Length == 1 && sent[0].Values.SequenceEqual(two), "an instance's Signals carry a Matrix: " + string.Join(" | ", sent.Select(item => string.Join(" ", item.Values))));
        var read = host.GetInstance(group.Id, 1, "Get");
        Require(read.SequenceEqual(one), "an instance's properties hold a Matrix: " + string.Join(" ", read));
    }

    /// <summary>§8.2: the value of a Signal in a running instance, in the same call. Needs the refresh in Core.</summary>
    public static void SignalValues()
    {
        using var host = new Host(Compile(PlayedGraph()));
        host.Advance(1);
        host.Fire("Hit", 7);
        host.Fire("Hit", 8);
        var values = host.Events().Where(item => item.InGroup).Select(item => item.Value).ToArray();
        Require(values.SequenceEqual([7, 8]), "each firing brings its own value to a running instance: " + string.Join(", ", values));
        Console.WriteLine("PASS a Signal's value reaches a running instance in the same call");
    }

    internal sealed record Heard(bool InGroup, uint Port, double Value)
    {
        public double[] Position { get; init; } = [];
        public double[] Values { get; init; } = [];
        public uint Properties { get; init; }
        public bool IsSignal { get; init; }
        public ulong Effect { get; init; }
        public ulong InstanceNumber { get; init; } // #352: over all groups of the effect
    }

    internal sealed class Host : IDisposable
    {
        private readonly IntPtr _library = NativeLibrary.Load(Environment.GetEnvironmentVariable("LIBERAFX_NATIVE_TEST_LIBRARY") is { Length: > 0 } path ? path : PreviewNativeLibrary.ResolveLibraryPath());
        private readonly ulong _host;
        public ulong Handle => _host;

        // What the start sent.
        public IReadOnlyList<Heard> Started { get; }

        public Host(SpawnableGroupPackage package, double[]? owner = null, bool ends = false, Action<ulong>? before = null)
        {
            var bytes = SpawnableGroupPackageBinary.Serialize(package with { AutoDestroyWhenIdle = ends });
            Check(Export<Create>("create")(bytes, (ulong)bytes.Length, 32, 64 * 1024 * 1024, 4096, 10000, out _host), "create");
            if (owner is not null)
            {
                var placed = Export<OwnerMatrix>("set_owner_matrix")(_host, [1, 0, 0, owner[0], 0, 1, 0, owner[1], 0, 0, 1, owner[2]]);
                Check(placed is 7 or 8 ? 0 : placed, "the owner"); // no node reads it, or the root has no ports
            }
            before?.Invoke(_host);
            Advance(0);
            Started = Events();
        }

        private T Export<T>(string name) where T : Delegate => Marshal.GetDelegateForFunctionPointer<T>(NativeLibrary.GetExport(_library, "libera_spawnable_host_" + name));
        public void Advance(int frame) => Check(Export<Step>("advance")(_host, frame / 60.0, frame == 0 ? 0 : 1 / 60.0), "advance");
        public void Set(string name, params double[] values) => Check(Export<SetProperty>("set_game_property")(_host, name, values, (uint)values.Length), "set " + name);
        public void Fire(string name) => Check(Export<FireSignal>("fire_game_signal")(_host, name), "fire " + name);
        public void Fire(string name, params double[] values) => Check(Export<FireValue>("fire_game_signal_value")(_host, name, uint.MaxValue, values, (uint)values.Length), "fire " + name);

        private (byte[] Container, ulong Generation) Target(Guid container, ulong instance)
        {
            var id = container.ToByteArray(bigEndian: true);
            Check(Export<InstanceTarget>("instance_target")(_host, id, instance, out var generation), "an instance's target");
            return (id, generation);
        }
        public void SetInstance(Guid container, ulong instance, string name, double[] values)
        {
            var target = Target(container, instance);
            Check(Export<SetInstanceProperty>("set_instance_property")(_host, target.Generation, target.Container, instance, name, values, (uint)values.Length), "set " + name);
        }
        public void FireInstance(Guid container, ulong instance, string name, double[] values)
        {
            var target = Target(container, instance);
            Check(Export<FireInstanceValue>("fire_instance_signal_value")(_host, target.Generation, target.Container, instance, name, uint.MaxValue, values, (uint)values.Length), "fire " + name);
        }
        public double[] GetInstance(Guid container, ulong instance, string name)
        {
            var (target, values) = (Target(container, instance), new double[16]);
            Check(Export<GetInstanceProperty>("get_instance_property")(_host, target.Generation, target.Container, instance, name, values, out var width), "get " + name);
            return values[..(int)width];
        }

        public IReadOnlyList<Heard> Events()
        {
            var result = new List<Heard>();
            while (true)
            {
                Check(Export<NextEvent>("next_game_io_event")(_host, out var item, out var has), "next event");
                if (has == 0) return result;
                result.Add(new(item.Instance != 0, item.Port, item.Values[0]) { Values = item.Values[..item.Width], Position = item.Position, Properties = item.Properties, IsSignal = item.Kind == 3, Effect = item.Effect, InstanceNumber = item.InstanceNumber });
            }
        }

        // An Output Property that came with an Output Signal (docs/design/game-api.md §8): the C result and the values.
        /// <summary>The names that the effect's Output Signals can have; a buffer that is too short stays as it is.</summary>
        public unsafe string[] SignalNames()
        {
            var copy = Export<CopyNames>("copy_output_signal_names");
            Require(copy(_host, null, 0, out var count) == 0, "ask for the length of the names");
            var bytes = new byte[count];
            fixed (byte* destination = bytes)
            {
                Require(count == 0 || copy(_host, destination, count - 1, out var needed) == 4 && needed == count && bytes.All(item => item == 0), "a short buffer");
                Require(copy(_host, destination, count, out _) == 0, "the names");
            }
            return System.Text.Encoding.UTF8.GetString(bytes).Split('\n', StringSplitOptions.RemoveEmptyEntries);
        }

        [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private unsafe delegate int CopyNames(ulong host, byte* destination, ulong capacity, out ulong count);

        public (int Result, double[] Values) Property(Heard signal, string name)
        {
            var item = new GameEvent { Container = new byte[16], Kind = 3, Values = new double[16], Position = new double[3], Properties = signal.Properties };
            var values = new double[16];
            var result = Export<EventProperty>("game_io_event_property")(_host, item, name, values, out var width);
            return (result, values[..(int)width]);
        }
        public void Stop() => Check(Export<Release>("stop")(_host), "stop");
        public ulong Counter(int index)
        {
            var buffer = new byte[320]; // LiberaEffectStatistics; its counters begin at 128
            BitConverter.TryWriteBytes(buffer, (uint)buffer.Length);
            Check(Export<Statistics>("statistics")(_host, buffer), "statistics");
            return BitConverter.ToUInt64(buffer, 128 + index * 8);
        }

        public void Dispose()
        {
            Check(Export<Release>("release")(_host), "release");
            NativeLibrary.Free(_library);
        }

        private static void Check(int result, string what) => Require(result == 0, $"{what} failed ({result})");

        [StructLayout(LayoutKind.Sequential, Pack = 8)]
        private struct GameEvent
        {
            [MarshalAs(UnmanagedType.ByValArray, SizeConst = 16)] public byte[] Container;
            public ulong Instance;
            public uint Port;
            public byte Kind, Width, IsColor, Reserved;
            [MarshalAs(UnmanagedType.ByValArray, SizeConst = 16)] public double[] Values;
            [MarshalAs(UnmanagedType.ByValArray, SizeConst = 3)] public double[] Position;
            public uint Properties, Reserved2;
            public ulong Effect, InstanceNumber;
        }

        [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Create(byte[] data, ulong bytes, uint active, ulong budget, uint events, uint instructions, out ulong host);
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Step(ulong host, double age, double delta);
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Release(ulong host);
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int EventProperty(ulong host, in GameEvent item, [MarshalAs(UnmanagedType.LPUTF8Str)] string name, [Out] double[] values, out uint width);
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Statistics(ulong host, [In, Out] byte[] value);
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int OwnerMatrix(ulong host, double[] values);
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int SetProperty(ulong host, [MarshalAs(UnmanagedType.LPUTF8Str)] string name, double[] values, uint width);
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int FireSignal(ulong host, [MarshalAs(UnmanagedType.LPUTF8Str)] string name);
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int FireValue(ulong host, [MarshalAs(UnmanagedType.LPUTF8Str)] string name, uint kind, double[] values, uint width);
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int InstanceTarget(ulong host, byte[] container, ulong instance, out ulong generation);
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int SetInstanceProperty(ulong host, ulong generation, byte[] container, ulong instance, [MarshalAs(UnmanagedType.LPUTF8Str)] string name, double[] values, uint width);
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int FireInstanceValue(ulong host, ulong generation, byte[] container, ulong instance, [MarshalAs(UnmanagedType.LPUTF8Str)] string name, uint kind, double[] values, uint width);
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int GetInstanceProperty(ulong host, ulong generation, byte[] container, ulong instance, [MarshalAs(UnmanagedType.LPUTF8Str)] string name, [In, Out] double[] values, out uint width);
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int NextEvent(ulong host, out GameEvent item, out uint has);
    }

    // ---- Helpers ----

    private static string Names(SpawnableGroupPackage package) => string.Join(",", package.GameIoPorts.Select(port => port.Name).Order(StringComparer.Ordinal));
    private static SpawnableGroupPackage Compile(GraphSnapshot graph) => SpawnableGroupPackage.Compile(graph);

    internal static GraphNodeSnapshot Group(GraphNodeSnapshot[] nodes, params GraphConnectionSnapshot[] edges) => Node("SpawnableGroup") with { ChildGraph = new GraphSnapshot(nodes, edges) };

    // On Start spawns the first node.
    private static GraphSnapshot Started(GraphNodeSnapshot group, params GraphNodeSnapshot[] others)
    {
        var start = Node("OnStart");
        return new([start, group, .. others], [new(start.Id, group.Id, "spawn", "then")]);
    }

    internal static GraphNodeSnapshot Node(string kind, params (string Id, object Value)[] values)
    {
        var definition = GraphNodeDefinition.All.Single(item => item.Namespace == "LiberaFx" && (item.TypeName == kind || item.Kind.Value == kind));
        var parameters = values.Select(item =>
        {
            var parameter = definition.Parameters.Single(candidate => candidate.Id == item.Id);
            return new NodeParameterSnapshot(parameter.Id, parameter.Type, JsonSerializer.SerializeToElement(item.Value));
        }).ToArray();
        return new(Guid.NewGuid(), definition.Kind, definition.Name, 0, 0, definition.PortType, definition.PortCategory, Parameters: parameters.Length == 0 ? null : parameters);
    }

    internal static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException("Game I/O inside groups: " + message);
    }

    private static void Refuses(string label, string part, Action action)
    {
        try { action(); }
        catch (InvalidDataException ex)
        {
            Require(ex.Message.Contains(part, StringComparison.Ordinal), $"{label}: the message names '{part}': {ex.Message}");
            return;
        }
        throw new InvalidOperationException("Game I/O inside groups: " + label + " must be refused.");
    }
}
