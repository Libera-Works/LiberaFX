using System.Text.Json;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Mcp;
using LiberaFx.ViewModels.Graph;

namespace LiberaFx.Tests;

/// <summary>A graph plan and a single wire ask one rule: every kind of output is held against every kind of input of the nodes
/// that a place offers, alone and through a reroute, and libera_graph_apply_plan must answer as libera_graph_connect_nodes does.</summary>
internal static class ConnectionRuleTests
{
    /// <summary>What a rule can see of one end of a wire. Ends that are equal here are tried once.</summary>
    private sealed record End(GraphPortCategory Category, string? Type, bool Unnamed, bool Polymorphic, string Special);
    private sealed record Pin(GraphNodeViewModel Node, string? Port, End End);
    private sealed record Difference(NodePlace Place, string What, string Source, string Target, bool Connects, string Reason);

    public static void Run()
    {
        var clock = System.Diagnostics.Stopwatch.StartNew();
        var differences = new List<Difference>();
        // The single wires are asked in one graph that holds a node for every end; the plans go, one by one, into another.
        var catalog = NodeAvailabilityTests.World.Create();
        var world = NodeAvailabilityTests.World.Create();
        var graph = world.Workspace;
        // A pair of ends is tried once, and again only where the place carries their types otherwise.
        var tried = new HashSet<(End, End, bool, bool)>();
        var chained = new HashSet<(string?, string?)>();
        var wrongs = new List<string>();
        int ends = 0, pairs = 0, chains = 0;
        // A node that a plan cannot hold even without a wire (a hidden layer) stands for no end.
        var plannable = new Dictionary<GraphNodeKind, bool>();
        bool Plannable(Pin pin) => plannable.TryGetValue(pin.Node.BaseDefinition.Kind, out var known) ? known :
            plannable[pin.Node.BaseDefinition.Kind] = Applies(graph, Nodes([pin.Node.BaseDefinition.Kind], []), out var why) || Skipped(pin, why);
        bool Skipped(Pin pin, string why) { Console.WriteLine($"  not in a plan: {pin.Node.BaseDefinition.Kind.Value}: {why}"); return false; }
        foreach (var (place, path) in world.Places)
        {
            var single = catalog.Workspace;
            single.EnterScopeGraph(catalog.Places[place]);
            graph.EnterScopeGraph(path);
            bool Carries(End end) => NodeAvailability.Carries(place, end.Category == GraphPortCategory.Signal ? "Signal" : end.Type!);
            // The ends are read from nodes that never enter the graph: hundreds of them there make every edit slow.
            var nodes = graph.CreatableNodeKinds().Where(kind => kind != GraphNodeKind.Comment).Select(kind => GraphNodeDefinition.Find(kind)).OfType<GraphNodeDefinition>()
                .Select(definition => new GraphNodeViewModel(graph, definition, definition.Name, 0, 0, id: Guid.NewGuid(), isPolymorphic: GraphPolymorphism.TryFamily(definition.Kind, out _))).ToArray();
            var outputs = nodes.SelectMany(node => Pins(node, node.Definition.OutputPorts?.Select(port => port.Id), node.Definition.GetOutputPortCategory, node.Definition.GetOutputPortType, true)).GroupBy(pin => pin.End)
                .Select(same => same.FirstOrDefault(Plannable)).OfType<Pin>().ToArray();
            var inputs = nodes.SelectMany(node => Pins(node, node.Definition.InputPorts?.Select(port => port.Id), node.Definition.GetInputPortCategory, node.Definition.GetInputPortType, false)).GroupBy(pin => pin.End)
                .Select(same => same.FirstOrDefault(Plannable)).OfType<Pin>().ToArray();
            var open = outputs.SelectMany(output => inputs.Select(input => (Output: output, Input: input)))
                .Where(pair => !(IsFurtherEnum(pair.Output.End, outputs) || IsFurtherEnum(pair.Input.End, inputs)) || pair.Output.End.Type == pair.Input.End.Type)
                .Where(pair => tried.Add((pair.Output.End, pair.Input.End, Carries(pair.Output.End), Carries(pair.Input.End)))).ToArray();
            var there = new Dictionary<(bool, End), GraphNodeViewModel?>();
            GraphNodeViewModel? In(bool from, Pin pin) => there.TryGetValue((from, pin.End), out var node) ? node : there[(from, pin.End)] = Place(single, pin.Node.BaseDefinition.Kind);
            ends += outputs.Length + inputs.Length;
            Require(outputs.Length > 0 && inputs.Length > 0, $"{place}: a plan can hold none of its nodes.");
            var creatable = graph.CreatableNodeKinds();
            var accepted = new List<(Pin Output, Pin Input)>();
            foreach (var (output, input) in open)
            {
                if (In(true, output) is not { } source || In(false, input) is not { } target) continue; // one of a kind, and there already
                pairs++;
                if (single.CanConnectNodes(source, target, out var error, input.Port, output.Port))
                {
                    accepted.Add((output, input));
                    // #644: what the editor takes is no type error for the compiler. Another wire can still give a type to an output that takes its own from its wires.
                    if (output.End.Special != "open" && WrongTypes(graph, Pairs([(output, input)]), place) is { } wrong) wrongs.Add($"{place}: {Text(output)} -> {Text(input)}: {wrong}");
                }
                else
                {
                    if (Applies(graph, Pairs([(output, input)]), out _)) differences.Add(new(place, "pair", Text(output), Text(input), false, error ?? ""));
                }
            }
            // What a single wire may do goes into plans of many pairs; only the pairs of a plan that is refused are tried one by one.
            foreach (var many in accepted.Chunk(50))
                if (!Applies(graph, Pairs(many), out _))
                    foreach (var (output, input) in many)
                        if (!Applies(graph, Pairs([(output, input)]), out var reason)) differences.Add(new(place, "pair", Text(output), Text(input), true, reason));
            // Through a reroute, whose type comes from its wires, in both orders of the two wires: each type to itself, any two matrices, and two that never fit.
            foreach (var (output, input) in creatable.Contains(new("Reroute")) && creatable.Contains(new("NamedRerouteUsage")) ? open : [])
            {
                var matrices = GraphMatrixTypes.IsMatrix(output.End.Type) && GraphMatrixTypes.IsMatrix(input.End.Type);
                var apart = output.End.Type == "Float" && input.End.Type == "FloatX3";
                if (IsFurtherEnum(output.End, outputs) || output.End.Special.Length + input.End.Special.Length > 0 || output.End.Polymorphic || input.End.Polymorphic || output.End.Category != input.End.Category ||
                    !(output.End.Type == input.End.Type || matrices || apart) || !chained.Add((output.End.Type, input.End.Type))) continue;
                foreach (var named in matrices || apart || output.End.Type == "Float" ? new[] { false, true } : [false])
                    foreach (var backwards in new[] { false, true })
                    {
                        chains++;
                        (int, string?, int, string?)[] wires = [(0, output.Port, 2, "in"), (named ? 3 : 2, "out", 1, input.Port)];
                        if (backwards) Array.Reverse(wires);
                        GraphNodeKind from = output.Node.BaseDefinition.Kind, to = input.Node.BaseDefinition.Kind;
                        var plan = Nodes(named ? [from, to, new("NamedRerouteDeclaration"), new("NamedRerouteUsage")] : [from, to, new("Reroute")], wires);
                        var connects = Connects(graph, plan, out var error);
                        var applies = Applies(graph, plan, out var reason);
                        if (applies != connects) differences.Add(new(place, (named ? "named reroute" : "reroute") + (backwards ? ", last wire first" : ""), Text(output), Text(input), connects, applies ? error ?? "" : reason));
                    }
            }
            Console.WriteLine($"  {place}: {outputs.Length} outputs, {inputs.Length} inputs, {open.Length} new pairs, {clock.Elapsed.TotalSeconds:0.0} s");
        }
        Console.WriteLine($"Connection rule: {ends} different ends, {pairs} pairs, {chains} through reroutes, {differences.Count} differences, {clock.Elapsed.TotalSeconds:0.0} s.");
        if (Environment.GetEnvironmentVariable("LIBERAFX_CONNECTION_RULE_REPORT") is { Length: > 0 } report)
            File.WriteAllLines(report, differences.Select(item => string.Join('\t', item.Place, item.What, item.Connects ? "plan refuses" : "plan accepts", item.Source, item.Target, item.Reason.ReplaceLineEndings(" "))));
        Require(differences.Count == 0, $"A plan and a single wire disagree {differences.Count} times: " + string.Join(Environment.NewLine, differences.Take(20)));
        Require(wrongs.Count == 0, $"The editor takes {wrongs.Count} wires that the compiler refuses:" + Environment.NewLine + string.Join(Environment.NewLine, wrongs.Take(40)));
        OrderOfWires(graph);
        SettledTypes(graph);
    }

    private static string? WrongTypes(GraphWorkspaceViewModel graph, LiberaGraphEditPlan plan, NodePlace place)
    {
        try { graph.ApplyPlan(plan); }
        catch (Exception exception) when (exception is InvalidOperationException or ArgumentException or InvalidDataException) { return null; } // the plans' own check tells it
        var wrong = GraphTypeDiagnostics.Analyze(graph.CreateCurrentSnapshot(), includeChildren: false, place: place);
        graph.History.Undo();
        return wrong.Count == 0 ? null : $"{wrong[0].SourceType}, expected {wrong[0].ExpectedType}";
    }

    // #644: a node that takes its type from its wires is held to it once they have given it, also through a reroute and a second such node.
    private static void SettledTypes(GraphWorkspaceViewModel graph)
    {
        graph.EnterScopeGraph([]);
        GraphNodeKind number = new("Float"), vector = new("FloatX3"), add = new("Add"), abs = new("Abs"), make = new("ScalarToVector3"), lerp = new("Lerp"), cross = new("CrossVector3"), reroute = new("Reroute");
        string? Out(GraphNodeKind kind) => GraphNodeDefinition.Find(kind)!.OutputPorts is { } ports ? ports[0].Id : null;
        foreach (var (fits, kinds, wires) in new (bool, GraphNodeKind[], (int, string?, int, string?)[])[]
                 {
                     (false, [vector, add, make], [(0, Out(vector), 1, "a"), (1, Out(add), 2, "a")]),
                     (false, [vector, add, reroute, make], [(0, Out(vector), 1, "a"), (1, Out(add), 2, "in"), (2, "out", 3, "a")]),
                     (false, [vector, add, abs, lerp], [(0, Out(vector), 1, "a"), (1, Out(add), 2, "a"), (2, Out(abs), 3, "c")]),
                     (false, [number, abs, cross], [(0, Out(number), 1, "a"), (1, Out(abs), 2, "a")]),
                     (true, [number, add, cross, vector], [(0, Out(number), 1, "a"), (1, Out(add), 2, "a"), (3, Out(vector), 1, "b")]),
                     (true, [number, add, abs, lerp], [(0, Out(number), 1, "a"), (1, Out(add), 2, "a"), (2, Out(abs), 3, "c")]),
                 })
        {
            var plan = Nodes(kinds, wires);
            var text = string.Join(", ", wires.Select(wire => $"{kinds[wire.Item1].Value} -> {kinds[wire.Item3].Value}.{wire.Item4}"));
            Require(Connects(graph, plan, out var error) == fits, $"Wire by wire ({text}): {error ?? "accepted"}");
            Require(Applies(graph, plan, out var reason) == fits, $"In a plan ({text}): {reason}");
            if (fits) Require(WrongTypes(graph, plan, NodePlace.Effect) is null, $"A type problem ({text}).");
        }
    }

    // A number that scales a vector, by a wire of its own and through reroutes: the compiler converts it, so no order of the wires refuses it.
    private static void OrderOfWires(GraphWorkspaceViewModel graph)
    {
        graph.EnterScopeGraph([]);
        GraphNodeKind number = new("Float"), vector = new("FloatX3"), multiply = new("Multiply");
        string? Output(GraphNodeKind kind) => GraphNodeDefinition.Find(kind)!.OutputPorts is { } ports ? ports[0].Id : null;
        (int, string?, int, string?) shape = (1, Output(vector), 2, "a");
        foreach (var (kinds, wires) in new[]
                 {
                     (new[] { number, vector, multiply }, new[] { shape, (0, Output(number), 2, "b") }),
                     ([number, vector, multiply, new("Reroute")], [shape, (0, Output(number), 3, "in"), (3, "out", 2, "b")]),
                     ([number, vector, multiply, new("NamedRerouteDeclaration"), new("NamedRerouteUsage")], [shape, (0, Output(number), 3, "in"), (4, "out", 2, "b")])
                 })
            foreach (var order in Orders(wires))
            {
                var plan = Nodes(kinds, order);
                var text = string.Join(", ", order.Select(wire => $"{kinds[wire.Item1].Value} -> {kinds[wire.Item3].Value}.{wire.Item4}"));
                Require(Connects(graph, plan, out var error), $"Wire by wire ({text}): {error}");
                Require(Applies(graph, plan, out var reason), $"In a plan ({text}): {reason}");
                graph.ApplyPlan(plan);
                Require(GraphTypeDiagnostics.Analyze(graph.CreateCurrentSnapshot(), includeChildren: false).Count == 0, $"A type problem after a plan ({text}).");
                graph.History.Undo();
            }

        static IEnumerable<T[]> Orders<T>(T[] items) => items.Length < 2 ? [items] :
            items.SelectMany((item, index) => Orders(items.Where((_, other) => other != index).ToArray()).Select(rest => (T[])[item, .. rest]));
    }

    private static IEnumerable<Pin> Pins(GraphNodeViewModel node, IEnumerable<string>? ports,
        Func<string?, GraphPortCategory> category, Func<string?, string?> type, bool output)
    {
        var special = node.IsNamedRerouteDeclaration ? "declaration" : node.IsNamedRerouteUsage ? "usage" : node.IsReroute ? "reroute" :
            SelectSchema.IsNode(node.BaseDefinition.Kind) ? "select" : "";
        foreach (var id in ports is null ? new string?[] { null } : ports.ToArray<string?>())
            if (type(id) is not null)
            {
                // Of a node that takes its type from its wires, a pin whose type they do not change is an end of its own.
                if (node.IsPolymorphic && GraphPolymorphism.TryFamily(node.BaseDefinition.Kind, out var family))
                    special = output
                        ? family.Variants.Values.Select(variant => variant.GetOutputPortType(id)).Distinct().Count() > 1 ? "open" : "fixed"
                        : family.DomainInputs.Contains(id ?? "") ? family.FallbackType + (family.BroadcastInputs.Contains(id ?? "") ? " spread" : "") : "fixed";
                yield return new(node, id, new(category(id), type(id), id is null, node.IsPolymorphic,
                    special == "select" ? "select" + (id == SelectSchema.ChooserPort ? " chooser" : "") : special));
            }
    }

    private static string Name(Pin pin) => $"{pin.Node.BaseDefinition.Kind.Value}.{pin.Port}";
    private static string Text(Pin pin) => $"{pin.End.Type}{(pin.End.Polymorphic ? "*" : "")}{(pin.End.Special.Length > 0 ? $" [{pin.End.Special}]" : "")} ({Name(pin)})";

    // The rule asks only whether two enum types are the same: two of them stand for all, and each is held against itself.
    private static bool IsFurtherEnum(End end, Pin[] all) => end.Type!.StartsWith("enum:", StringComparison.Ordinal) &&
        !all.Select(pin => pin.End.Type!).Where(type => type.StartsWith("enum:", StringComparison.Ordinal)).Distinct().Order(StringComparer.Ordinal).Take(2).Contains(end.Type);

    private static LiberaGraphEditPlan Pairs(IReadOnlyList<(Pin Output, Pin Input)> pairs) => Nodes(
        pairs.SelectMany(pair => new[] { pair.Output.Node.BaseDefinition.Kind, pair.Input.Node.BaseDefinition.Kind }).ToArray(),
        pairs.Select((pair, index) => (index * 2, pair.Output.Port, index * 2 + 1, pair.Input.Port)).ToArray());

    private static GraphNodeViewModel? Place(GraphWorkspaceViewModel graph, GraphNodeKind kind)
    {
        try { return graph.CreateNode(kind, 0, 0, GraphPolymorphism.TryFamily(kind, out _)); }
        catch (Exception exception) when (exception is InvalidOperationException or ArgumentException or InvalidDataException) { return null; }
    }

    private static LiberaGraphEditPlan Nodes(IReadOnlyList<GraphNodeKind> kinds, IReadOnlyList<(int From, string? Output, int To, string? Input)> wires)
    {
        var nodes = kinds.Select((kind, index) => new LiberaGraphNodeSpec("n" + index, kind, "N" + index, index * 300, 0,
            kind.Value.StartsWith("NamedReroute", StringComparison.Ordinal) ? [new("name", "string", JsonSerializer.SerializeToElement(
                kind.Value == "NamedRerouteDeclaration" && kinds.Take(index).Contains(kind) ? "another " + index : "shared"))] : null,
            IsPolymorphic: GraphPolymorphism.TryFamily(kind, out _))).ToList();
        if (kinds.Any(kind => kind.Value == "NamedRerouteUsage") && kinds.All(kind => kind.Value != "NamedRerouteDeclaration")) // a usage needs its declaration
            nodes.Add(new("declaration", new("NamedRerouteDeclaration"), "D", 0, 300, [new("name", "string", JsonSerializer.SerializeToElement("shared"))]));
        return new(nodes, wires.Select(wire => new LiberaGraphConnectionSpec("n" + wire.From, "n" + wire.To, wire.Input, wire.Output)).ToArray());
    }

    private static bool Applies(GraphWorkspaceViewModel graph, LiberaGraphEditPlan plan, out string reason)
    {
        reason = "";
        try { graph.ApplyPlan(plan); }
        catch (Exception exception) when (exception is InvalidOperationException or ArgumentException or InvalidDataException) { reason = exception.Message; return false; }
        Require(graph.History.Undo(), "A plan is one undo step.");
        return true;
    }

    // The same nodes, and then wire by wire.
    private static bool Connects(GraphWorkspaceViewModel graph, LiberaGraphEditPlan plan, out string? error)
    {
        var there = graph.Nodes.Select(node => node.Id).ToHashSet();
        graph.ApplyPlan(plan with { Connections = [] });
        var steps = 1;
        var added = graph.Nodes.Where(node => !there.Contains(node.Id)).ToArray();
        error = null;
        var all = true;
        foreach (var wire in plan.Connections)
        {
            GraphNodeViewModel Node(string key) => added[plan.Nodes.Select(node => node.Key).ToList().IndexOf(key)];
            all = graph.TryConnectNodes(Node(wire.SourceKey), Node(wire.TargetKey), out error, wire.TargetPortId, wire.SourcePortId);
            if (!all) break;
            steps++;
        }
        for (; steps > 0; steps--) graph.History.Undo();
        return all;
    }

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }
}
