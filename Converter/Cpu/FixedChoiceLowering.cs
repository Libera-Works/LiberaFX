using System.Text.Json;
using LiberaFx.Models.Graph;

namespace LiberaFx.Converter.Cpu;

/// <summary>
/// #360 (docs/design/graph-group-inputs.md): settles, once per document and before every other lowering, what the numbers in it
/// decide already. A Select or an Enum Select whose choice is a number keeps only the chosen input, and the default inside a Graph
/// Group gives way to the wire outside. The nodes that only the other side read go with it. This must run on the document as it was
/// authored: later steps stand live values (a game's inputs, a particle's attributes) in as Float nodes, which look like numbers.
/// The precision of the maths nodes (<see cref="MathPrecision"/>, #361) is such a choice too, and the groups in a picture are put in
/// here (<see cref="PictureGroups"/>, #542): the later steps know groups of values that run, and a picture has none.
/// </summary>
public static class FixedChoiceLowering
{
    /// <summary>A graph on the way from the root, with the wires that reach its Group Inputs from outside.</summary>
    private sealed class Scope(GraphSnapshot graph, Scope? parent, IReadOnlyDictionary<Guid, GraphConnectionSnapshot> outside)
    {
        /// <summary>Nodes of the outermost graph that stand for a value of the running effect.</summary>
        public IReadOnlySet<Guid>? Running { get; init; }
        public GraphSnapshot Graph => graph;
        public Scope? Parent => parent;
        public IReadOnlyDictionary<Guid, GraphConnectionSnapshot> Outside => outside;
        private readonly Dictionary<Guid, GraphNodeSnapshot> _nodes = graph.Nodes.ToDictionary(node => node.Id);
        private readonly ILookup<Guid, GraphConnectionSnapshot> _incoming = graph.Connections.ToLookup(edge => edge.TargetNodeId);
        private readonly Dictionary<Guid, Scope> _children = [];
        public GraphNodeSnapshot? Node(Guid id) => _nodes.GetValueOrDefault(id);
        public GraphConnectionSnapshot? Wire(Guid node, string? port) => _incoming[node].FirstOrDefault(edge => edge.TargetPortId == port);
        public GraphConnectionSnapshot? AnyWire(Guid node) => _incoming[node].FirstOrDefault();

        public Scope Child(GraphNodeSnapshot owner)
        {
            if (_children.TryGetValue(owner.Id, out var known)) return known;
            var child = owner.ChildGraph!;
            var wires = new Dictionary<Guid, GraphConnectionSnapshot>();
            // The Emission graph of a particle has its pins on the particle's card, one level further out.
            var emission = ParticleEmission.IsStage(owner.Kind);
            if (owner.Kind == GraphNodeKind.GraphGroup)
                foreach (var input in child.Nodes.Where(node => GroupBoundarySchema.IsInput(node.Kind)))
                    if (Wire(owner.Id, GroupBoundarySchema.InputPortId(input.Id)) is { } wire) wires[input.Id] = wire;
            var up = this;
            if (emission && parent is not null && OwnerId is { } particle)
            {
                up = parent;
                foreach (var input in child.Nodes.Where(node => GroupBoundarySchema.IsInput(node.Kind)))
                    if (parent.Wire(particle, ParticleEmission.PortId(input.Id)) is { } wire) wires[input.Id] = wire;
            }
            return _children[owner.Id] = new(child, up, wires) { OwnerId = owner.Id };
        }
        public Guid? OwnerId { get; init; }
    }

    private readonly record struct Fixed(double Number, bool IsBool);

    /// <param name="running">Nodes that look like a number but stand for a value of the running effect (a wire of a GPU kernel).</param>
    public static GraphSnapshot Lower(GraphSnapshot graph, IReadOnlySet<Guid>? running = null) => Again(MathPrecision.Lower(PictureGroups.Lower(graph)), running);

    /// <summary>The same for a graph whose maths nodes are settled: a node set to exact no longer says so, and would become a fast one.</summary>
    public static GraphSnapshot Again(GraphSnapshot graph, IReadOnlySet<Guid>? running)
    {
        if (!Contains(graph)) return graph;
        return Lower(new Scope(GroupExposedItems.Materialize(graph), null, new Dictionary<Guid, GraphConnectionSnapshot>()) { Running = running }, graph);
    }

    private static bool IsEnumSelect(GraphNodeKind kind) => GraphEnumBranchSchema.TryGetSelector(kind, out _, out _, out _);

    private static bool Contains(GraphSnapshot graph)
    {
        HashSet<Guid>? inputs = null;
        foreach (var node in graph.Nodes)
        {
            if (SelectSchema.IsNode(node.Kind) || IsEnumSelect(node.Kind) || node.ChildGraph is { } child && Contains(child)) return true;
            if (GroupBoundarySchema.IsInput(node.Kind)) (inputs ??= []).Add(node.Id);
        }
        return inputs is not null && graph.Connections.Any(edge => inputs.Contains(edge.TargetNodeId));
    }

    /// <param name="authored">The same graph before the values of each use came in: a value replaces the wire of a default.</param>
    private static GraphSnapshot Lower(Scope scope, GraphSnapshot authored)
    {
        var graph = scope.Graph;
        var before = authored.Nodes.ToDictionary(node => node.Id);
        var nodes = graph.Nodes.Select(node => node.ChildGraph is null ? node : node with { ChildGraph = Lower(scope.Child(node), before[node.Id].ChildGraph!) }).ToList();
        var edges = graph.Connections.ToList();
        var unread = authored.Connections.Except(edges).Select(edge => edge.SourceNodeId).ToList();
        void Cut(Predicate<GraphConnectionSnapshot> which)
        {
            unread.AddRange(edges.Where(edge => which(edge)).Select(edge => edge.SourceNodeId));
            edges.RemoveAll(which);
        }
        Cut(edge => scope.Outside.ContainsKey(edge.TargetNodeId));
        IReadOnlyDictionary<Guid, GraphNodeDefinition>? types = null;
        foreach (var node in graph.Nodes)
        {
            if (Choice(scope, node, []) is not { } port) continue;
            var type = (types ??= GraphPolymorphism.Resolve(graph))[node.Id].PortType;
            var chosen = scope.Wire(node.Id, port);
            // The delayed clock of a branch starts when the branch is chosen; only the running selection knows that.
            // And what else depends on a branch, a Signal or a write, does not run while another branch is chosen.
            if (IsEnumSelect(node.Kind) && (chosen is not null && ReadsBranchTime(scope, chosen.SourceNodeId, []) || !OnlyGivesValues(scope, node, port))) continue;
            if (Value(node, type, chosen is null ? Unwired(node, port, type) : null) is not { } value) continue;
            nodes[nodes.FindIndex(item => item.Id == node.Id)] = value;
            Cut(edge => edge.TargetNodeId == node.Id && edge.TargetPortId != port);
            var passes = value.Kind.Value == "Reroute";
            for (var index = 0; index < edges.Count; index++)
                if (edges[index].TargetNodeId == node.Id) edges[index] = edges[index] with { TargetPortId = passes ? "in" : null };
                else if (edges[index].SourceNodeId == node.Id) edges[index] = edges[index] with { SourcePortId = passes ? "out" : null };
        }
        Drop(nodes, edges, unread);
        return graph with { Nodes = nodes.ToArray(), Connections = edges.ToArray(), ExposedItems = null }; // their values are in the cards by now
    }

    /// <summary>The node that stands for a settled choice, under its id: a value of its type that takes the chosen wire or number.</summary>
    private static GraphNodeSnapshot? Value(GraphNodeSnapshot node, string type, JsonElement? number)
    {
        var kind = type switch
        {
            "Float" or "FloatX2" or "FloatX3" or "FloatX4" or "Bool" => type,
            "Color" => GraphNodeDefinition.All.Single(item => item.TypeName == "Color" && item.Namespace == "LiberaFx").Kind.Value,
            _ => "Reroute" // a Matrix or a Point Set: no number of its own
        };
        var passes = kind == "Reroute";
        if (passes && number is not null) return null;
        var definition = GraphNodeDefinition.Find(new GraphNodeKind(kind))!;
        var parameter = definition.Parameters.FirstOrDefault(item => item.Id == "value");
        return new GraphNodeSnapshot(node.Id, definition.Kind, node.Name, node.X, node.Y, definition.PortType, definition.PortCategory,
            Parameters: passes || parameter is null ? null : [new(parameter.Id, parameter.Type, number ?? parameter.DefaultValue.Clone())]);
    }

    private static JsonElement? Unwired(GraphNodeSnapshot node, string port, string type)
    {
        if (IsEnumSelect(node.Kind))
            return GraphNodeDefinition.Find(node.Kind)!.InputPorts!.Single(item => item.Id == port).DefaultValue ?? GraphEnumBranchSchema.DefaultValue(type);
        if (type == "Bool") return JsonSerializer.SerializeToElement(false);
        var number = SelectSchema.Number(node, port);
        var width = type switch { "Float" => 1, "FloatX2" => 2, "FloatX3" => 3, "FloatX4" or "Color" => 4, _ => 0 };
        return width == 1 ? JsonSerializer.SerializeToElement(number) : JsonSerializer.SerializeToElement(Enumerable.Repeat(number, width));
    }

    /// <summary>The input that a Select or an Enum Select always takes, or null while something running decides.</summary>
    private static string? Choice(Scope scope, GraphNodeSnapshot node, HashSet<(Scope, Guid)> path)
    {
        if (SelectSchema.IsNode(node.Kind))
        {
            var chooser = scope.Wire(node.Id, SelectSchema.ChooserPort) is { } wire ? Trace(scope, wire, path)
                : new Fixed(SelectSchema.Number(node, SelectSchema.ChooserPort), false);
            if (chooser is not { } value || !double.IsFinite(value.Number)) return null;
            var count = DynamicPinSchema.Effective(GraphNodeDefinition.Find(node.Kind)!, node.Parameters).InputPorts!.Count(port => SelectSchema.IsValuePort(port.Id));
            double number = (float)value.Number; // the CPU and the GPU both choose by a Float
            if (SelectSchema.Number(node, SelectSchema.RangeParameter) == 1) number -= Math.Floor(number / count) * count;
            return "in" + (int)Math.Clamp(Math.Floor(number), 0, count - 1);
        }
        if (!GraphEnumBranchSchema.TryGetSelector(node.Kind, out _, out _, out var cases)) return null;
        return scope.Wire(node.Id, "selector") is { } selector && Trace(scope, selector, path) is { } chosen && cases.Any(item => item.Value == chosen.Number)
            ? GraphEnumBranchSchema.CasePortId((int)chosen.Number) : null;
    }

    /// <summary>The number at the other end of a wire, if nothing running is in between: through reroutes, group pins and settled choices.</summary>
    private static Fixed? Trace(Scope scope, GraphConnectionSnapshot wire, HashSet<(Scope, Guid)> path)
    {
        if (scope.Node(wire.SourceNodeId) is not { } node || scope.Running?.Contains(node.Id) == true || !path.Add((scope, node.Id))) return null;
        try
        {
            switch (node.Kind.Value)
            {
                case "Reroute" or "NamedRerouteDeclaration":
                    return scope.AnyWire(node.Id) is { } before ? Trace(scope, before, path) : null;
                case "NamedRerouteUsage":
                    var name = Text(node, "name");
                    return name.Length > 0 && scope.Graph.Nodes.FirstOrDefault(item => item.Kind.Value == "NamedRerouteDeclaration" && Text(item, "name") == name) is { } declared &&
                        scope.AnyWire(declared.Id) is { } source ? Trace(scope, source, path) : null;
            }
            if (GroupBoundarySchema.IsInput(node.Kind))
                return scope.Outside.TryGetValue(node.Id, out var outer) ? Trace(scope.Parent!, outer, path) : Own();
            if (node.Kind.Value is "Float" or "Int32" or "Bool" || GraphEnumBranchSchema.TryGetValueDefinition(node.Kind, out _)) return Own();
            if (node.Kind == GraphNodeKind.GraphGroup && node.ChildGraph is { } child)
                return child.Nodes.FirstOrDefault(item => GroupBoundarySchema.IsOutput(item.Kind) && GroupBoundarySchema.OutputPortId(item.Id) == wire.SourcePortId) is { } output &&
                    scope.Child(node) is var inner && inner.AnyWire(output.Id) is { } result ? Trace(inner, result, path) : null;
            if (Choice(scope, node, path) is not { } port) return null;
            if (scope.Wire(node.Id, port) is { } chosen) return Trace(scope, chosen, path);
            return SelectSchema.IsNode(node.Kind) ? new Fixed(SelectSchema.Number(node, port), false) : null;

            // Its own wire, or the number on it.
            Fixed? Own() => scope.AnyWire(node.Id) is { } input ? Trace(scope, input, path) : Number(node);
        }
        finally { path.Remove((scope, node.Id)); }
    }

    private static Fixed? Number(GraphNodeSnapshot node)
    {
        var value = node.Parameters?.FirstOrDefault(item => item.Id == "value")?.Value ??
            GraphNodeDefinition.Find(node.Kind)?.Parameters.FirstOrDefault(item => item.Id == "value")?.DefaultValue;
        return value?.ValueKind switch
        {
            JsonValueKind.Number => new Fixed(value.Value.GetDouble(), false),
            JsonValueKind.True => new Fixed(1, true),
            JsonValueKind.False => new Fixed(0, true),
            _ => null
        };
    }

    private static string Text(GraphNodeSnapshot node, string parameter) =>
        node.Parameters?.FirstOrDefault(item => item.Id == parameter)?.Value is { ValueKind: JsonValueKind.String } value ? value.GetString()?.Trim() ?? "" : "";

    /// <summary>
    /// Whether the branches that are not chosen only compute values for this Enum Select. At runtime a branch holds back all that
    /// depends on it (VfxProgram.CustomNodeCompilation), also nodes that send Signals or write; those would run once the choice is gone.
    /// </summary>
    private static bool OnlyGivesValues(Scope scope, GraphNodeSnapshot select, string chosen)
    {
        var edges = scope.Graph.Connections;
        var always = new HashSet<Guid>(); // what the chosen branch and the choice itself read
        foreach (var port in new[] { chosen, "selector" }) if (scope.Wire(select.Id, port) is { } wire) Upstream(scope, wire.SourceNodeId, always);
        var others = new HashSet<Guid>();
        foreach (var edge in edges.Where(edge => edge.TargetNodeId == select.Id && edge.TargetPortId != chosen && edge.TargetPortId != "selector"))
            Upstream(scope, edge.SourceNodeId, others);
        others.ExceptWith(always);
        return Closed(scope, others, edge => edge.TargetNodeId == select.Id);
    }

    private static bool Closed(Scope scope, HashSet<Guid> nodes, Func<GraphConnectionSnapshot, bool> isEnd)
    {
        foreach (var id in nodes)
        {
            var node = scope.Node(id)!;
            if (scope.Graph.Connections.Any(edge => edge.SourceNodeId == id && !nodes.Contains(edge.TargetNodeId) && !isEnd(edge))) return false;
            if (!GroupBoundarySchema.IsInput(node.Kind)) { if (!IsOnlyValue(node)) return false; continue; }
            if (!scope.Outside.TryGetValue(id, out var outer)) continue;
            var before = new HashSet<Guid>();
            Upstream(scope.Parent!, outer.SourceNodeId, before);
            if (!Closed(scope.Parent!, before, edge => edge == outer)) return false;
        }
        return true;
    }

    private static void Upstream(Scope scope, Guid id, HashSet<Guid> into)
    {
        if (!into.Add(id)) return;
        foreach (var edge in scope.Graph.Connections.Where(edge => edge.TargetNodeId == id)) Upstream(scope, edge.SourceNodeId, into);
    }

    private static bool ReadsBranchTime(Scope scope, Guid id, HashSet<Guid> seen)
    {
        if (!seen.Add(id) || scope.Node(id) is not { } node) return false;
        return node.Kind == GraphEnumBranchSchema.BranchTime.Kind || node.ChildGraph is { } child && HasBranchTime(child) ||
            node.Kind.Value == "NamedRerouteUsage" && scope.Graph.Nodes.Any(item => item.Kind == GraphEnumBranchSchema.BranchTime.Kind) ||
            GroupBoundarySchema.IsInput(node.Kind) && scope.Parent is { } parent && HasBranchTime(parent.Graph) ||
            scope.Graph.Connections.Any(edge => edge.TargetNodeId == id && ReadsBranchTime(scope, edge.SourceNodeId, seen));
    }

    private static bool HasBranchTime(GraphSnapshot graph) =>
        graph.Nodes.Any(node => node.Kind == GraphEnumBranchSchema.BranchTime.Kind || node.ChildGraph is { } child && HasBranchTime(child));

    /// <summary>
    /// Removes the values that only a removed wire read. Nothing else that is unread goes: an author may be building it. A card that is
    /// more than its value (a game's input, a Signal, a group) stays too.
    /// </summary>
    private static void Drop(List<GraphNodeSnapshot> nodes, List<GraphConnectionSnapshot> edges, List<Guid> unread)
    {
        var waiting = new Stack<Guid>(unread);
        while (waiting.TryPop(out var id))
        {
            if (edges.Any(edge => edge.SourceNodeId == id) || nodes.FirstOrDefault(node => node.Id == id) is not { } node || !IsOnlyValue(node)) continue;
            nodes.Remove(node);
            foreach (var edge in edges.Where(edge => edge.TargetNodeId == id)) waiting.Push(edge.SourceNodeId);
            edges.RemoveAll(edge => edge.TargetNodeId == id);
        }
    }

    private static bool IsOnlyValue(GraphNodeSnapshot node)
    {
        if (node.ChildGraph is not null || GroupBoundarySchema.IsInput(node.Kind) || node.Kind.Value == "NamedRerouteDeclaration" ||
            InnerGameIoLowering.IsCard(node.Kind) || GraphNodeDefinition.Find(node.Kind) is not { } definition || GameIoSchema.IsInstanceNode(node.Kind) ||
            VariableSchema.IsDeclaration(node.Kind) || UnknownNodes.IsUnknown(definition)) return false;
        return definition.PortCategory == GraphPortCategory.Parameter &&
            (definition.InputPorts ?? []).All(port => definition.GetInputPortCategory(port.Id) == GraphPortCategory.Parameter) &&
            (definition.OutputPorts ?? []).All(port => definition.GetOutputPortCategory(port.Id) == GraphPortCategory.Parameter);
    }
}
