using System.Text.Json;

namespace LiberaFx.Models.Graph;

/// <summary>What a Copy to Points node sets.</summary>
public sealed record GeometryCopies(bool Align, uint Seed, float ScaleFrom, float ScaleTo, float[] RotationFrom, float[] RotationTo)
{
    /// <summary>The Point Set whose points it copies to ("" while none is chosen), or null: its Points input.</summary>
    public string? PointSet { get; init; }
    /// <summary>Its index in the table of the scope, once the compiler has bound it (GeometryPointSetBinding).</summary>
    public int PointSetIndex { get; init; } = -1;
}

/// <summary>
/// One geometry node that reaches the result. <paramref name="Inputs"/> are indices of earlier rows. One of
/// <paramref name="Shape"/>, <paramref name="Modifier"/> and <paramref name="Copies"/> is set; a Merge has none.
/// </summary>
public sealed record GeometryRow(Guid Id, GraphNodeKind Kind, string Name, IReadOnlyList<int> Inputs, ProceduralRecipe? Shape = null,
    ProceduralModifier? Modifier = null, GeometryCopies? Copies = null)
{
    /// <summary>The name that was given to the node, or null.</summary>
    public string? CustomName => Name == GraphNodeDefinition.Find(Kind)?.Name || string.IsNullOrWhiteSpace(Name) ? null : Name;
}

/// <summary>
/// The graph of a Procedural Model (#192, docs/design/procedural-nodes.md): geometry nodes wired to one Geometry Result.
/// The compiler and the card editor read its rows; the steps of the plan are written from them (GeometryPlanWriter).
/// </summary>
public static class ProceduralGeometryGraph
{
    public const string OperatorPrefix = "libera.nodes.geometry/";
    public const string ResultKind = "GeometryResult";
    /// <summary>The steps of a plan: kLbMaxGeometrySteps in LbGeometryPlan.h.</summary>
    public const int MaximumNodes = 64;
    public const string ShapeKind = "GeometryShape", MergeKind = "GeometryMerge", CopyKind = "GeometryCopyToPoints";
    internal const string PointsPort = "points", PointsFrom = "pointsFrom", PointSet = "pointSet", PointSetIndex = "set", FromPointSet = "pointSet";
    /// <summary>The Point Sets one model can read: kLbMaxGeometryPointSets in LbGeometryPlan.h.</summary>
    public const int MaximumPointSets = 8;
    private const string ShapeOperator = "Shape", MergeOperator = "Merge", CopyOperator = "CopyToPoints";
    internal const double ColumnWidth = 300, ShapeWidth = 400, RowHeight = 280;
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
    public static IReadOnlyList<GeometryRow> Read(GraphSnapshot graph)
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

    /// <summary>
    /// The graph as a recipe. Nodes that do not reach the result are not in it; they stay in the graph. A graph with
    /// branches has its rows in <see cref="ProceduralRecipe.GeometryRows"/>; its modifiers are those of all branches.
    /// </summary>
    public static ProceduralRecipe ToRecipe(GraphSnapshot graph)
    {
        var rows = Read(graph);
        return rows[0].Shape! with
        {
            Modifiers = [.. rows.Select(row => row.Modifier).OfType<ProceduralModifier>()],
            GeometryRows = rows.Skip(1).All(row => row.Modifier is not null) ? null : rows
        };
    }

    /// <summary>The rows of a recipe: one line from its shape on, unless it has rows of its own.</summary>
    internal static IReadOnlyList<GeometryRow> Rows(ProceduralRecipe recipe) => recipe.GeometryRows ??
        [new(ShapeStage, new(ShapeKind), "Geometry Shape", [], recipe), .. recipe.Modifiers.Select((modifier, index) =>
            new GeometryRow(modifier.Id, ModifierDefinition(modifier.Kind).Kind, modifier.Name ?? ModifierDefinition(modifier.Kind).Name, [index], Modifier: modifier))];

    /// <summary>
    /// The modifiers that give a Model its pins: those that reach the result, in order, then the others. A graph that
    /// cannot compile still has them, so a document opens and keeps its wires whatever state the graph is in.
    /// </summary>
    public static IReadOnlyList<ProceduralModifier> PinModifiers(GraphSnapshot graph)
    {
        var reached = Reached(graph);
        var ids = reached.Select(node => node.Id).ToHashSet();
        return [.. reached.Concat(graph.Nodes.Where(node => !ids.Contains(node.Id))).Where(node => Modifier(node.Kind) is not null)
            .Select(node => Modifier(new NodeValues(node, strict: false), Modifier(node.Kind)!.Value))];
    }

    /// <summary>The Copy to Points steps that read a Point Set, one for each set, in the order of the steps: their place is the slot of the plan.</summary>
    internal static GeometryRow[] PointSetRows(IReadOnlyList<GeometryRow> rows)
    {
        var sets = rows.Where(row => row.Copies?.PointSet is not null).DistinctBy(row => row.Copies!.PointSet, StringComparer.Ordinal).ToArray();
        return sets.Length <= MaximumPointSets ? sets
            : throw new InvalidDataException($"A Procedural Model can copy to the points of {MaximumPointSets} Point Sets; it has {sets.Length}.");
    }

    /// <summary>The nodes that reach the result and copy to a Point Set.</summary>
    internal static IEnumerable<GraphNodeSnapshot> PointSetReaders(GraphSnapshot graph) =>
        graph.Nodes.Any(ReadsPointSet) ? Reached(graph).Where(ReadsPointSet) : [];

    private static bool ReadsPointSet(GraphNodeSnapshot node) => node.Kind.Value == CopyKind &&
        node.Parameters?.FirstOrDefault(value => value.Id == PointsFrom)?.Value is { ValueKind: JsonValueKind.String } from && from.GetString() == FromPointSet;

    /// <summary>The inputs that the node reads with its present values.</summary>
    internal static IReadOnlyList<GraphInputPortDefinition> Ports(GraphNodeSnapshot node)
    {
        var definition = GraphNodeDefinition.Find(node.Kind);
        return [.. (definition?.InputPorts ?? []).Where(port => port.EnabledWhen is not { } condition || condition.IsMet(
            node.Parameters?.FirstOrDefault(value => value.Id == condition.Parameter)?.Value ??
            definition!.Parameters.Single(parameter => parameter.Id == condition.Parameter).DefaultValue))];
    }

    /// <summary>The nodes that reach the result, each after its inputs, as far as the wires can be followed.</summary>
    internal static List<GraphNodeSnapshot> Reached(GraphSnapshot graph)
    {
        var nodes = new Dictionary<Guid, GraphNodeSnapshot>();
        foreach (var node in graph.Nodes) nodes.TryAdd(node.Id, node);
        var incoming = graph.Connections.ToLookup(edge => edge.TargetNodeId);
        var reached = new List<GraphNodeSnapshot>();
        var seen = new HashSet<Guid>();
        var open = new Stack<(GraphNodeSnapshot Node, Queue<GraphNodeSnapshot> Sources)>();
        void Enter(GraphNodeSnapshot node)
        {
            if (seen.Add(node.Id))
                open.Push((node, new(Ports(node).SelectMany(port =>
                    incoming[node.Id].Where(edge => edge.TargetPortId == port.Id).Select(edge => nodes.GetValueOrDefault(edge.SourceNodeId)).OfType<GraphNodeSnapshot>()))));
        }
        if (graph.Nodes.FirstOrDefault(node => IsResult(node.Kind)) is { } result) Enter(result);
        while (open.TryPeek(out var current))
            if (current.Sources.TryDequeue(out var source)) Enter(source);
            else if (!IsResult(open.Pop().Node.Kind)) reached.Add(current.Node);
        return reached;
    }

    /// <summary>
    /// The graph of a recipe that is one line. <paramref name="ownStages"/>: the modifier ids already are this owner's node
    /// ids; otherwise each becomes <see cref="ProceduralPixelGraph.StageId"/>.
    /// </summary>
    public static GraphSnapshot FromRecipe(ProceduralRecipe recipe, Guid owner, bool ownStages = true)
    {
        if (recipe.GeometryRows is not null)
            throw new InvalidDataException("A model with branches is edited in its graph, not as a list of modifiers.");
        var nodes = new List<GraphNodeSnapshot>();
        void Add(Guid id, GraphNodeDefinition definition, string? name, NodeParameterSnapshot[] values) =>
            nodes.Add(new(id, definition.Kind, string.IsNullOrWhiteSpace(name) ? definition.Name : name,
                80 + ColumnWidth * nodes.Count + (nodes.Count > 0 ? ShapeWidth - ColumnWidth : 0), 80,
                definition.PortType, definition.PortCategory, Parameters: values));
        GraphNodeDefinition Definition(string kind) => GraphNodeDefinition.Find(new GraphNodeKind(kind)) ??
            throw new InvalidDataException($"The geometry node '{kind}' is missing.");
        Add(ProceduralPixelGraph.StageId(owner, ShapeStage), Definition(ShapeKind), null, Values(recipe));
        foreach (var modifier in recipe.Modifiers)
            Add(ownStages ? modifier.Id : ProceduralPixelGraph.StageId(owner, modifier.Id), ModifierDefinition(modifier.Kind), modifier.Name,
                Values(modifier, ModifierDefinition(modifier.Kind)));
        Add(ProceduralPixelGraph.StageId(owner, ResultStage), Definition(ResultKind), null, []);
        return new(nodes.ToArray(), [.. nodes.Skip(1).Select((node, index) => new GraphConnectionSnapshot(nodes[index].Id, node.Id, "geometry", "value"))]);
    }

    /// <summary>The parameters that a row gives its node.</summary>
    internal static NodeParameterSnapshot[] Values(GeometryRow row) =>
        row.Shape is { } shape ? Values(shape)
        : row.Modifier is { } modifier ? Values(modifier, GraphNodeDefinition.Find(row.Kind)!)
        : row.Copies is { } copies ?
        [
            Value("align", "bool", copies.Align), Value("scaleFrom", "float", copies.ScaleFrom), Value("scaleTo", "float", copies.ScaleTo),
            Value("rotationFrom", "vector3", copies.RotationFrom), Value("rotationTo", "vector3", copies.RotationTo),
            Value("seed", "int", unchecked((int)copies.Seed)),
            .. copies.PointSet is { } set ? new[] { Value(PointsFrom, "string", FromPointSet), Value(PointSet, "string", set) } : []
        ]
        : [];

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
        var merge = Operator(node) == MergeOperator; // a node of another kind has ports of its own, and says what it is first
        var ports = Ports(node);
        var found = new List<GraphNodeSnapshot>();
        foreach (var port in ports)
        {
            if (source(port.Id) is { } input) found.Add(input);
            // A Merge leaves out its empty inputs; every other node needs all of them.
            else if (!merge) throw new InvalidDataException($"'{node.Name}' needs a geometry in its '{port.Name}' input.");
        }
        return ports.Count == 0 || found.Count > 0 ? [.. found] : throw new InvalidDataException($"'{node.Name}' needs a geometry in one of its inputs.");
    }

    private static GeometryRow Row(GraphNodeSnapshot node, int[] inputs)
    {
        var values = new NodeValues(node);
        var row = new GeometryRow(node.Id, node.Kind, node.Name, inputs);
        switch (Operator(node))
        {
            case ShapeOperator: return row with { Shape = Shape(values) };
            case MergeOperator: return row;
            case CopyOperator: return row with { Copies = Copies(values) };
        }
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

    private static GeometryCopies Copies(NodeValues values)
    {
        var copies = new GeometryCopies(values.Flag("align"), unchecked((uint)values.Whole("seed")), values.Number("scaleFrom"),
            values.Number("scaleTo"), values.Vector("rotationFrom"), values.Vector("rotationTo"))
        {
            PointSet = ReadsPointSet(values.Node) ? values.Text(PointSet).Trim() : null,
            PointSetIndex = (int)values.Number(PointSetIndex)
        };
        if (copies.ScaleFrom < 0 || copies.ScaleTo < 0) throw new InvalidDataException($"'{values.Node.Name}' needs scales that are not negative.");
        return copies;
    }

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
        public string Text(string id) => Read(id).GetString() ?? "";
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
