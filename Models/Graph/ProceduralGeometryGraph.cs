using System.Text.Json;

namespace LiberaFx.Models.Graph;

/// <summary>
/// One geometry node that reaches the result. <paramref name="Inputs"/> are indices of earlier rows. Either
/// <paramref name="Shape"/> or <paramref name="Modifier"/> is set.
/// </summary>
internal sealed record GeometryRow(Guid Id, string Name, IReadOnlyList<int> Inputs, ProceduralRecipe? Shape = null, ProceduralModifier? Modifier = null);

/// <summary>
/// The graph of a Procedural Model (#192, docs/design/procedural-nodes.md): geometry nodes wired to one Geometry Result.
/// The compiler and the card editor read it as a <see cref="ProceduralRecipe"/>: a shape and its modifiers in order.
/// </summary>
public static class ProceduralGeometryGraph
{
    public const string OperatorPrefix = "libera.nodes.geometry/";
    public const string ResultKind = "GeometryResult";
    /// <summary>The steps of a plan: kLbMaxGeometrySteps in LbGeometryPlan.h.</summary>
    public const int MaximumNodes = 64;
    private const string ShapeOperator = "Shape", ShapeKind = "GeometryShape";
    private const double ColumnWidth = 300, ShapeWidth = 400, RowHeight = 280;
    private static readonly Guid ShapeStage = new("89e9b18d-9ea2-48c0-bb26-a890000000fe"), ResultStage = new("89e9b18d-9ea2-48c0-bb26-a890000000ff");
    private static readonly string[] Pivots = ["Center", "Base", "Tip", "Origin", "Custom", "Start", "End", "Vertex"];
    private static readonly string[] Axes = ["X", "Y", "Z"];
    private const uint Enabled = 1, CustomPivot = 2, Radial = 4, KeepOriginal = 8, Animated = 16;

    public static bool IsResult(GraphNodeKind kind) => kind.Value == ResultKind;

    /// <summary>The modifier a geometry node runs, or null.</summary>
    public static int? Modifier(GraphNodeKind kind) => ModifierOf(GraphNodeDefinition.Find(kind)?.GeometryOperator);

    /// <summary>A modifier with the values of its node's definition, as a new node has them.</summary>
    public static ProceduralModifier CreateModifier(int kind)
    {
        var definition = ModifierDefinition(kind);
        return Modifier(new NodeValues(new(Guid.NewGuid(), definition.Kind, definition.Name, 0, 0, definition.PortType, definition.PortCategory)), kind);
    }

    private static GraphNodeDefinition ModifierDefinition(int kind) => kind >= 0 && kind < ProceduralResourceSchema.ModifierNames.Length &&
        GraphNodeDefinition.Find(new GraphNodeKind("Geometry" + ProceduralResourceSchema.ModifierNames[kind])) is { } definition ? definition
            : throw new InvalidDataException($"The geometry node of modifier {kind} is missing.");

    /// <summary>The modifier (an index of <see cref="ProceduralResourceSchema.ModifierNames"/>) an operator name runs, or null.</summary>
    public static int? ModifierOf(string? geometryOperator) =>
        geometryOperator?.StartsWith(OperatorPrefix, StringComparison.Ordinal) == true &&
        Array.IndexOf(ProceduralResourceSchema.ModifierNames, geometryOperator[OperatorPrefix.Length..]) is >= 0 and var index ? index : null;

    /// <summary>The rows the result reads, each after its inputs; the last one is the result. Wires decide the order, not the saved order.</summary>
    internal static IReadOnlyList<GeometryRow> Read(GraphSnapshot graph)
    {
        var nodes = new Dictionary<Guid, GraphNodeSnapshot>();
        foreach (var node in graph.Nodes)
            if (!nodes.TryAdd(node.Id, node))
                throw new InvalidDataException($"'{node.Name}' has the same id as '{nodes[node.Id].Name}': the file is damaged.");
        var results = graph.Nodes.Where(node => IsResult(node.Kind)).ToArray();
        if (results.Length != 1)
            throw new InvalidDataException($"The graph of a Procedural Model needs one Geometry Result node; it has {results.Length}.");
        var incoming = graph.Connections.ToLookup(edge => edge.TargetNodeId);
        GraphNodeSnapshot? Source(GraphNodeSnapshot target, string port)
        {
            var edges = incoming[target.Id].Where(edge => edge.TargetPortId == port).ToArray();
            if (edges.Length == 0) return null;
            return edges.Length == 1 && edges[0].SourcePortId == "value" && nodes.TryGetValue(edges[0].SourceNodeId, out var source)
                ? source : throw new InvalidDataException($"'{target.Name}' takes one geometry in its '{PortName(target, port)}' input.");
        }

        var rows = new List<GeometryRow>();
        var made = new Dictionary<Guid, int>();
        var reading = new HashSet<Guid>();
        var open = new Stack<(GraphNodeSnapshot Node, GraphNodeSnapshot[] Sources)>();
        void Enter(GraphNodeSnapshot node)
        {
            if (!reading.Add(node.Id))
                throw new InvalidDataException($"'{node.Name}' reads its own value: the geometry nodes are wired in a circle.");
            open.Push((node, Sources(node, port => Source(node, port))));
        }
        Enter(Source(results[0], "geometry") ?? throw new InvalidDataException($"Wire a geometry node to '{results[0].Name}'."));
        // A list, not recursion: a saved chain can be longer than the thread's stack is deep.
        while (open.TryPeek(out var current))
        {
            if (current.Sources.FirstOrDefault(source => !made.ContainsKey(source.Id)) is { } next)
            {
                Enter(next);
                continue;
            }
            open.Pop();
            made.Add(current.Node.Id, rows.Count);
            rows.Add(Row(current.Node, current.Sources.Select(source => made[source.Id]).ToArray()));
        }
        if (rows.Count > MaximumNodes)
            throw new InvalidDataException($"The graph of a Procedural Model can have {MaximumNodes} nodes; it has {rows.Count}.");
        return rows;
    }

    /// <summary>The graph as a recipe. Nodes that do not reach the result are not in it; they stay in the graph.</summary>
    public static ProceduralRecipe ToRecipe(GraphSnapshot graph)
    {
        var rows = Read(graph);
        return rows[0].Shape! with { Modifiers = [.. rows.Skip(1).Select(row => row.Modifier!)] };
    }

    /// <summary>
    /// The modifiers that give a Model its pins: those that reach the result, in order, then the others. A graph that
    /// cannot compile still has them, so a document opens and keeps its wires whatever state the graph is in.
    /// </summary>
    public static IReadOnlyList<ProceduralModifier> PinModifiers(GraphSnapshot graph)
    {
        var line = Line(graph);
        var inLine = line.Select(node => node.Id).ToHashSet();
        return [.. line.Concat(graph.Nodes.Where(node => !inLine.Contains(node.Id))).Where(node => Modifier(node.Kind) is not null)
            .Select(node => Modifier(new NodeValues(node, strict: false), Modifier(node.Kind)!.Value))];
    }

    // The nodes that reach the result, from the shape on, as far as the wires can be followed.
    private static List<GraphNodeSnapshot> Line(GraphSnapshot graph)
    {
        var nodes = new Dictionary<Guid, GraphNodeSnapshot>();
        foreach (var node in graph.Nodes) nodes.TryAdd(node.Id, node);
        var sources = new Dictionary<Guid, Guid>();
        foreach (var edge in graph.Connections.Where(edge => edge.TargetPortId == "geometry")) sources.TryAdd(edge.TargetNodeId, edge.SourceNodeId);
        var line = new List<GraphNodeSnapshot>();
        var seen = new HashSet<Guid>();
        for (var at = graph.Nodes.FirstOrDefault(node => IsResult(node.Kind)); at is not null && seen.Add(at.Id);
             at = sources.TryGetValue(at.Id, out var source) ? nodes.GetValueOrDefault(source) : null)
            if (!IsResult(at.Kind)) line.Add(at);
        line.Reverse();
        return line;
    }

    /// <summary>
    /// The graph of a recipe. <paramref name="ownStages"/>: the modifier ids already are this owner's node ids; otherwise
    /// each becomes <see cref="ProceduralPixelGraph.StageId"/>. Nodes of <paramref name="previous"/> keep their places. What
    /// did not reach its result (comments, nodes without a wire) stays; a modifier that is no longer in the recipe goes.
    /// </summary>
    public static GraphSnapshot FromRecipe(ProceduralRecipe recipe, Guid owner, GraphSnapshot? previous = null, bool ownStages = true)
    {
        var oldLine = previous is null ? [] : Line(previous);
        var oldResult = previous?.Nodes.FirstOrDefault(node => IsResult(node.Kind));
        var oldShape = oldLine.FirstOrDefault(node => node.Kind.Value == ShapeKind);
        var shape = GraphNodeDefinition.Find(new GraphNodeKind(ShapeKind)) ?? throw new InvalidDataException("The geometry node 'Shape' is missing.");
        var result = GraphNodeDefinition.Find(new GraphNodeKind(ResultKind)) ?? throw new InvalidDataException("The geometry node 'Result' is missing.");
        (Guid Id, GraphNodeDefinition Definition, string Name, NodeParameterSnapshot[] Values)[] line =
        [
            (oldShape?.Id ?? ProceduralPixelGraph.StageId(owner, ShapeStage), shape, oldShape?.Name ?? shape.Name, Values(recipe)),
            .. recipe.Modifiers.Select(modifier =>
            {
                var definition = ModifierDefinition(modifier.Kind);
                return (ownStages ? modifier.Id : ProceduralPixelGraph.StageId(owner, modifier.Id), definition,
                    string.IsNullOrWhiteSpace(modifier.Name) ? definition.Name : modifier.Name, Values(modifier, definition));
            }),
            (oldResult?.Id ?? ProceduralPixelGraph.StageId(owner, ResultStage), result, oldResult?.Name ?? result.Name, [])
        ];
        var gone = oldLine.Select(node => node.Id).Concat(line.Select(node => node.Id)).ToHashSet();
        if (oldResult is not null) gone.Add(oldResult.Id);
        var kept = previous?.Nodes.Where(node => !gone.Contains(node.Id)).ToArray() ?? [];
        var old = previous?.Nodes.GroupBy(node => node.Id).ToDictionary(group => group.Key, group => group.First()) ?? [];
        var lineIds = line.Select(node => node.Id).ToHashSet();
        var nodes = new List<GraphNodeSnapshot>();
        var edges = new List<GraphConnectionSnapshot>();
        foreach (var (id, definition, name, values) in line)
        {
            var source = nodes.LastOrDefault();
            // A new node goes right of the one it reads, on a free place, and so does a result that is in its way. The old
            // places of the result and of removed nodes are free.
            var (x, y) = source is null ? (80d, 80d) : (source.X + (source.Kind.Value == ShapeKind ? ShapeWidth : ColumnWidth), source.Y);
            if (old.TryGetValue(id, out var saved) && !(source is not null && IsResult(definition.Kind) && saved.X < x)) (x, y) = (saved.X, saved.Y);
            else if (previous is not null)
                while (nodes.Concat(previous.Nodes.Where(node => node.Id != id && node.Id != oldResult?.Id && (kept.Contains(node) || lineIds.Contains(node.Id)))).Any(node => Math.Abs(node.X - x) < ColumnWidth - 20 && Math.Abs(node.Y - y) < RowHeight - 20)) y += RowHeight;
            if (source is not null) edges.Add(new(source.Id, id, "geometry", "value"));
            nodes.Add(new(id, definition.Kind, name, x, y, definition.PortType, definition.PortCategory, Parameters: values));
        }
        nodes.AddRange(kept);
        var ids = nodes.Select(node => node.Id).ToHashSet();
        var keptIds = kept.Select(node => node.Id).ToHashSet();
        edges.AddRange(previous?.Connections.Where(edge => keptIds.Contains(edge.TargetNodeId) && ids.Contains(edge.SourceNodeId)) ?? []);
        return (previous ?? new GraphSnapshot([], [])) with { Nodes = nodes.ToArray(), Connections = edges.ToArray() };
    }

    private static NodeParameterSnapshot Value(string id, string type, object value) => new(id, type, JsonSerializer.SerializeToElement(value));

    private static NodeParameterSnapshot[] Values(ProceduralRecipe shape) =>
    [
        Value("shape", "string", ProceduralResourceSchema.ShapeNames[shape.Shape]),
        Value("segmentsU", "int", (int)shape.SegmentsU), Value("segmentsV", "int", (int)shape.SegmentsV),
        Value("size", "vector3", shape.Size), Value("innerRadius", "float", shape.InnerRadius),
        Value("sweepDegrees", "float", shape.SweepDegrees), Value("turns", "float", shape.Turns), Value("tubeRadius", "float", shape.TubeRadius),
        Value("capped", "bool", shape.Capped), Value("pivotMode", "string", Pivots[shape.PivotMode]),
        Value("pivot", "vector3", shape.Pivot), Value("pivotVertex", "int", (int)shape.PivotVertex)
    ];

    private static NodeParameterSnapshot[] Values(ProceduralModifier modifier, GraphNodeDefinition definition)
    {
        var result = new List<NodeParameterSnapshot>();
        void Add(string id, string type, object value)
        {
            if (definition.Parameters.Any(parameter => parameter.Id == id)) result.Add(Value(id, type, value));
        }
        Add("enabled", "bool", (modifier.Flags & Enabled) != 0);
        Add("animated", "bool", (modifier.Flags & Animated) != 0);
        Add("axis", "string", Axes[modifier.Axis]);
        Add("count", "int", (int)modifier.Count);
        Add("seed", "int", unchecked((int)modifier.Seed));
        Add("keepOriginal", "bool", (modifier.Flags & KeepOriginal) != 0);
        Add("radial", "bool", (modifier.Flags & Radial) != 0);
        Add("customPivot", "bool", (modifier.Flags & CustomPivot) != 0);
        for (var index = 0; index < modifier.Values.Length; index++)
            if (ProceduralResourceSchema.ModelParameterName(modifier.Kind, index) is { } name)
                Add(ProceduralGraph.ParameterId(name), "float", modifier.Values[index]);
        if (ProceduralGraph.ExposedValue(definition.Kind, modifier.Exposed) is { } exposed) result.Add(exposed);
        return [.. result];
    }

    private static string PortName(GraphNodeSnapshot node, string port) =>
        GraphNodeDefinition.Find(node.Kind)?.InputPorts?.FirstOrDefault(item => item.Id == port)?.Name ?? port;

    private static string Operator(GraphNodeSnapshot node) =>
        GraphNodeDefinition.Find(node.Kind)?.GeometryOperator is { } name && name.StartsWith(OperatorPrefix, StringComparison.Ordinal)
            ? name[OperatorPrefix.Length..]
            : throw new InvalidDataException(UnknownNodes.IsUnknown(node.Kind)
                ? $"'{node.Name}' is an unknown node: its definition ({node.Kind.Value}) is not installed."
                : $"'{node.Name}' cannot be used in the graph of a Procedural Model yet.");

    private static GraphNodeSnapshot[] Sources(GraphNodeSnapshot node, Func<string, GraphNodeSnapshot?> source)
    {
        _ = Operator(node); // a node of another kind has ports of its own, and says what it is first
        return [.. (GraphNodeDefinition.Find(node.Kind)!.InputPorts ?? []).Select(port => source(port.Id) ??
            throw new InvalidDataException($"'{node.Name}' needs a geometry in its '{port.Name}' input."))];
    }

    private static GeometryRow Row(GraphNodeSnapshot node, int[] inputs)
    {
        var values = new NodeValues(node);
        var row = new GeometryRow(node.Id, node.Name, inputs);
        if (Operator(node) == ShapeOperator) return row with { Shape = Shape(values) };
        var kind = ModifierOf(values.Definition.GeometryOperator) ??
            throw new InvalidDataException($"'{node.Kind.Value}' names an unknown geometry operator '{values.Definition.GeometryOperator}'.");
        var modifier = Modifier(values, kind);
        // On a shape of one square: how many vertices the model has is checked for the whole of it.
        values.Checked(new ProceduralRecipe { Shape = 14, SegmentsU = 1, SegmentsV = 1, Modifiers = [modifier] });
        return row with { Modifier = modifier };
    }

    private static ProceduralRecipe Shape(NodeValues values) => values.Checked(new ProceduralRecipe
    {
        Shape = values.Choice("shape", ProceduralResourceSchema.ShapeNames),
        SegmentsU = values.Count("segmentsU"),
        SegmentsV = values.Count("segmentsV"),
        Size = values.Vector("size"),
        InnerRadius = values.Number("innerRadius"),
        SweepDegrees = values.Number("sweepDegrees"),
        Turns = values.Number("turns"),
        TubeRadius = values.Number("tubeRadius"),
        Capped = values.Flag("capped"),
        PivotMode = (uint)values.Choice("pivotMode", Pivots),
        Pivot = values.Vector("pivot"),
        PivotVertex = values.Count("pivotVertex")
    });

    private static ProceduralModifier Modifier(NodeValues values, int kind)
    {
        uint Bit(string id, uint bit) => values.Has(id) && values.Flag(id) ? bit : 0;
        var numbers = new float[16];
        for (var index = 0; index < numbers.Length; index++)
            if (ProceduralResourceSchema.ModelParameterName(kind, index) is { } name)
                numbers[index] = values.Number(ProceduralGraph.ParameterId(name));
        return new ProceduralModifier
        {
            Id = values.Node.Id,
            Name = values.Node.Name == values.Definition.Name ? null : values.Node.Name,
            Exposed = ProceduralGraph.ExposedBits(values.Node.Kind, values.Node.Parameters),
            Kind = kind,
            Axis = values.Has("axis") ? values.Choice("axis", Axes) : 1,
            Flags = Bit("enabled", Enabled) | Bit("customPivot", CustomPivot) | Bit("radial", Radial) |
                Bit("keepOriginal", KeepOriginal) | Bit("animated", Animated),
            Count = values.Has("count") ? values.Count("count") : 1,
            // 32 bits without a sign, as in the packet.
            Seed = values.Has("seed") ? unchecked((uint)values.Whole("seed")) : 1,
            Values = numbers
        };
    }

    /// <summary>The saved values of a node, or the defaults of its definition; not strict: also for a value that is not valid.</summary>
    private sealed class NodeValues(GraphNodeSnapshot node, bool strict = true)
    {
        public GraphNodeSnapshot Node => node;
        public GraphNodeDefinition Definition { get; } = GraphNodeDefinition.Find(node.Kind)!;

        public bool Has(string id) => Definition.Parameters.Any(parameter => parameter.Id == id);
        public bool Flag(string id) => Read(id).GetBoolean();
        public int Whole(string id) => Read(id).GetInt32();
        public uint Count(string id) => Whole(id) is >= 0 and var value ? (uint)value : strict ? throw Invalid(id) : 1u;
        public float Number(string id) => Finite(id, Read(id).GetSingle());
        public float[] Vector(string id) => [.. Read(id).EnumerateArray().Select(value => Finite(id, value.GetSingle()))];
        public int Choice(string id, string[] names) => Array.IndexOf(names, Read(id).GetString()) is >= 0 and var index ? index : strict ? throw Invalid(id) : 0;

        /// <summary>The limits of the recipe, with the name of the node.</summary>
        public ProceduralRecipe Checked(ProceduralRecipe recipe)
        {
            try { ProceduralResourceSchema.Validate(recipe, "ProceduralModel"); }
            catch (InvalidDataException error) { throw new InvalidDataException($"'{node.Name}': {error.Message}", error); }
            return recipe;
        }

        private float Finite(string id, float value) => float.IsFinite(value) && Math.Abs(value) <= 1000000 ? value : strict ? throw Invalid(id) : 0;
        private InvalidDataException Invalid(string id) =>
            new($"'{node.Name}' has an invalid value for {Definition.Parameters.Single(parameter => parameter.Id == id).Name}.");
        private JsonElement Read(string id)
        {
            var parameter = Definition.Parameters.Single(item => item.Id == id);
            if (node.Parameters?.FirstOrDefault(item => item.Id == id) is not { } saved) return parameter.DefaultValue;
            return NodeParameter.IsValidValue(parameter.Type, saved.Value) ? saved.Value : strict ? throw Invalid(id) : parameter.DefaultValue;
        }
    }
}
