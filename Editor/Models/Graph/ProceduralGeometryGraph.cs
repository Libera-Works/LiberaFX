using System.Text.Json;
using LiberaFx.Converter.Gpu;

namespace LiberaFx.Models.Graph;

/// <summary>What a Copy to Points node sets.</summary>
public sealed record GeometryCopies(bool Align, uint Seed, float ScaleFrom, float ScaleTo, float[] RotationFrom, float[] RotationTo)
{
    /// <summary>The Point Set whose points it copies to ("" while none is chosen), or null: its Points input.</summary>
    public string? PointSet { get; init; }
    /// <summary>Its index in the table of the scope, once the compiler has bound it (GeometryPointSetBinding).</summary>
    public int PointSetIndex { get; init; } = -1;
    /// <summary>The columns of the scope that get the number of each copy and the place it stands on, when something reads them, or -1 (GeometryCopyAttributes).</summary>
    public int CopyColumn { get; init; } = -1;
    public int CenterColumn { get; init; } = -1;
}

/// <summary>The Point Set whose triangles a Point Set node starts from, or whose lines a Fill node fills ("" while none is chosen).</summary>
public sealed record GeometryMesh(string PointSet)
{
    /// <summary>What a Fill node sets, or null: the triangles of the set itself.</summary>
    public GeometryFill? Fill { get; init; }
    /// <summary>Its index in the table of the scope, once the compiler has bound it (GeometryPointSetBinding).</summary>
    public int PointSetIndex { get; init; } = -1;
}

/// <summary>
/// One geometry node that reaches the result. <paramref name="Inputs"/> are indices of earlier rows. One of
/// <paramref name="Shape"/>, <paramref name="Modifier"/>, <paramref name="Copies"/>, <paramref name="Sweep"/> and
/// <paramref name="Mesh"/> is set, or <see cref="Part"/> or <see cref="Keeps"/>; a Merge has none.
/// </summary>
public sealed record GeometryRow(Guid Id, GraphNodeKind Kind, string Name, IReadOnlyList<int> Inputs, ProceduralRecipe? Shape = null,
    ProceduralModifier? Modifier = null, GeometryCopies? Copies = null, GeometrySweep? Sweep = null,
    GeometryMesh? Mesh = null)
{
    /// <summary>What a Part node selects, or null.</summary>
    public GeometryPart? Part { get; init; }
    /// <summary>A Keep Part node: only the selected part stays, or with <see cref="Rest"/> only the other one.</summary>
    public bool Keeps { get; init; }
    public bool Rest { get; init; }
    /// <summary>The values that can be pins of the Model, or null.</summary>
    public ProceduralModifier? Pins => Modifier ?? Sweep?.Pins(Id, CustomName);
    /// <summary>The Point Set that the node reads, or null.</summary>
    public string? PointSet => Sweep is { Path: GeometrySweep.PointSetPath } sweep ? sweep.PointSet : Mesh?.PointSet ?? Copies?.PointSet;
    /// <summary>Its index in the table of the scope, or -1.</summary>
    public int PointSetIndex => Sweep?.PointSetIndex ?? Mesh?.PointSetIndex ?? Copies?.PointSetIndex ?? -1;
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
    public const string ShapeKind = "GeometryShape", MergeKind = "GeometryMerge", CopyKind = "GeometryCopyToPoints", SweepKind = "GeometrySweep", RevolveKind = "GeometryRevolve", MeshKind = "GeometryPointSet", FillKind = "GeometryFill", PartKind = "GeometryPart", KeepKind = "GeometryKeepPart";
    internal const string PointsPort = "points", PointsFrom = "pointsFrom", PointSet = "pointSet", PointSetIndex = "set", FromPointSet = "pointSet", Path = "path", Follows = "follows", PathCurves = "pathCurves", PathCorners = "pathCorners", CopyColumn = "copyColumn", CenterColumn = "centerColumn";
    private const string ShapeOperator = "Shape", MergeOperator = "Merge", CopyOperator = "CopyToPoints", SweepOperator = "Sweep", RevolveOperator = "Revolve", MeshOperator = "PointSet", FillOperator = "Fill", PartOperator = "Part", KeepOperator = "KeepPart";
    internal const double ColumnWidth = 300, ShapeWidth = 400, RowHeight = 280;
    private static readonly Guid ShapeStage = new("89e9b18d-9ea2-48c0-bb26-a890000000fe"), ResultStage = new("89e9b18d-9ea2-48c0-bb26-a890000000ff");
    private static readonly string[] Pivots = ["Center", "Base", "Tip", "Origin", "Custom", "Start", "End", "Vertex"];
    private static readonly string[] Axes = ["X", "Y", "Z"];
    private const uint Enabled = 1, CustomPivot = 2, Radial = 4, KeepOriginal = 8, Animated = 16;

    public static bool IsResult(GraphNodeKind kind) => kind.Value == ResultKind;

    /// <summary>The modifier a geometry node runs, or null.</summary>
    public static int? Modifier(GraphNodeKind kind) => ModifierOf(GraphNodeDefinition.Find(kind)?.GeometryOperator);

    /// <summary>The number under which the pins of a node stand (<see cref="ProceduralResourceSchema.ModelStageNames"/>), or null.</summary>
    public static int? PinStage(GraphNodeKind kind) => PinStageOf(GraphNodeDefinition.Find(kind)?.GeometryOperator);

    internal static int? PinStageOf(string? geometryOperator) =>
        geometryOperator == OperatorPrefix + SweepOperator ? ProceduralResourceSchema.SweepStage :
        geometryOperator == OperatorPrefix + RevolveOperator ? ProceduralResourceSchema.RevolveStage : ModifierOf(geometryOperator);

    /// <summary>The values of a node of the model that can be pins, or null.</summary>
    internal static float[]? PinValues(ProceduralRecipe recipe, Guid id) => Rows(recipe).FirstOrDefault(row => row.Id == id)?.Pins?.Values;

    /// <summary>A modifier with the values of its node's definition, as a new node has them.</summary>
    public static ProceduralModifier CreateModifier(int kind)
    {
        var definition = ModifierDefinition(kind);
        return Modifier(new NodeValues(new(Guid.NewGuid(), definition.Kind, definition.Name, 0, 0, definition.PortType, definition.PortCategory)), kind);
    }

    private static readonly Lazy<IReadOnlyDictionary<string, GraphNodeDefinition>> ByOperator = new(() =>
        GraphNodeDefinition.Core.Where(item => item.GeometryOperator is not null).ToDictionary(item => item.GeometryOperator!, StringComparer.Ordinal));

    /// <summary>The geometry node that runs an operator, by the name behind <see cref="OperatorPrefix"/>, or null.</summary>
    public static GraphNodeDefinition? Definition(string name) => ByOperator.Value.GetValueOrDefault(OperatorPrefix + name);

    /// <summary>The geometry nodes that a model can start from: they read no other one. In the order of the lists.</summary>
    public static IReadOnlyList<GraphNodeDefinition> SourceNodes => [.. GraphNodeDefinition.Core.Where(item => item is { GeometryOperator: not null, InputPorts.Count: 0 })];

    private static GraphNodeDefinition ModifierDefinition(int kind) => kind >= 0 && kind < ProceduralResourceSchema.ModifierNames.Length &&
        Definition(ProceduralResourceSchema.ModifierNames[kind]) is { } definition ? definition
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
        return rows;
    }

    /// <summary>
    /// The graph as a recipe. Nodes that do not reach the result are not in it; they stay in the graph. A graph with
    /// branches has its rows in <see cref="ProceduralRecipe.GeometryRows"/>; its modifiers are those of all branches.
    /// </summary>
    public static ProceduralRecipe ToRecipe(GraphSnapshot graph)
    {
        var rows = Read(graph);
        return (rows[0].Shape ?? new ProceduralRecipe()) with
        {
            Modifiers = [.. rows.Select(row => row.Modifier).OfType<ProceduralModifier>()],
            GeometryRows = rows[0].Shape is not null && rows.Skip(1).All(row => row.Modifier is not null) ? null : rows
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
        return [.. reached.Concat(graph.Nodes.Where(node => !ids.Contains(node.Id))).Where(node => PinStage(node.Kind) is not null)
            .Select(node => new NodeValues(node, strict: false)).Select(values => PinStage(values.Node.Kind) is ProceduralResourceSchema.SweepStage or ProceduralResourceSchema.RevolveStage
                ? Swept(values).Pins(values.Node.Id, values.CustomName) : Modifier(values, Modifier(values.Node.Kind)!.Value))];
    }

    /// <summary>The steps that read a Point Set, one for each set, in the order of the steps: their place is the slot of the plan.</summary>
    internal static GeometryRow[] PointSetRows(IReadOnlyList<GeometryRow> rows) =>
        [.. rows.Where(row => row.PointSet is not null).DistinctBy(row => row.PointSet, StringComparer.Ordinal)];

    /// <summary>The nodes that reach the result and read a Point Set.</summary>
    internal static IEnumerable<GraphNodeSnapshot> PointSetReaders(GraphSnapshot graph) =>
        graph.Nodes.Any(ReadsPointSet) ? Reached(graph).Where(ReadsPointSet) : [];

    private static bool ReadsPointSet(GraphNodeSnapshot node) => node.Kind.Value switch
    {
        CopyKind => Says(node, PointsFrom),
        SweepKind or RevolveKind => Says(node, Path),
        MeshKind or FillKind => true,
        _ => false
    };

    /// <summary>#651: what a Fill node sets, or null while one of its values is not usable.</summary>
    internal static GeometryMesh? FillOf(GraphNodeSnapshot node)
    {
        try { return Row(node, []).Mesh; }
        catch (InvalidDataException) { return null; } // the export names it
    }

    private static bool Says(GraphNodeSnapshot node, string parameter) =>
        node.Parameters?.FirstOrDefault(value => value.Id == parameter)?.Value is { ValueKind: JsonValueKind.String } from && from.GetString() == FromPointSet;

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
        : row.Sweep is { } sweep ? sweep.Revolves ? RevolveValues(sweep, row.Kind) : Values(sweep, row.Kind)
        : row.Mesh is { } mesh ? [Value(PointSet, "string", mesh.PointSet), .. mesh.Fill?.Values() ?? []]
        : row.Part is { } part ?
        [
            Value("by", "string", GeometryPart.Rules[part.By]), Value("center", "vector3", part.Center), Value("size", "vector3", part.Size),
            Value("direction", "vector3", part.Direction), Value("angle", "float", part.Angle), Value("uvFrom", "vector2", part.UvFrom), Value("uvTo", "vector2", part.UvTo),
            Value("first", "int", part.First), Value("run", "int", part.Run), Value("every", "int", part.Every), Value("rest", "bool", part.Rest)
        ]
        : row.Keeps ? [Value("rest", "bool", row.Rest)]
        : [];

    private static NodeParameterSnapshot[] RevolveValues(GeometrySweep sweep, GraphNodeKind kind) =>
    [
        Value(Path, "string", GeometrySweep.Profiles[Array.IndexOf(GeometrySweep.ProfilePaths, sweep.Path)]),
        .. sweep.Path == GeometrySweep.PointSetPath ? new[] { Value(PointSet, "string", sweep.PointSet) } : [], Value("height", "float", sweep.Length),
        Value("innerRadius", "float", sweep.PathRadius), Value("outerRadius", "float", sweep.PathRadiusTo),
        Value("radiusOrHeight", "float", sweep.Radius), new("radiusCurve", "curve", sweep.RadiusCurve.ToJson()),
        Value("segments", "int", (int)sweep.Segments), Value("sides", "int", (int)sweep.Sides),
        Value("sweepDegrees", "float", sweep.SweepDegrees), Value("capped", "bool", sweep.Capped), Value("flipped", "bool", sweep.Flipped),
        Value("twist", "float", sweep.Twist), new("twistCurve", "curve", sweep.TwistCurve.ToJson()),
        Value("start", "float", sweep.Start), Value("end", "float", sweep.End),
        Value("textureV", "string", sweep.Tile ? "tile" : "stretch"), Value("tileLength", "float", sweep.TileLength),
        .. ProceduralGraph.ExposedValue(kind, sweep.Exposed) is { } exposed ? new[] { exposed } : []
    ];

    private static NodeParameterSnapshot[] Values(GeometrySweep sweep, GraphNodeKind kind) =>
    [
        Value(Path, "string", GeometrySweep.Paths[sweep.Path]),
        .. sweep.Path == GeometrySweep.PointSetPath ? new[] { Value(PointSet, "string", sweep.PointSet) } : [], Value("length", "float", sweep.Length),
        Value("pathRadius", "float", sweep.PathRadius), Value("pathRadiusTo", "float", sweep.PathRadiusTo), Value("turns", "float", sweep.Turns),
        Value("segments", "int", (int)sweep.Segments),
        Value("section", "string", GeometrySweep.Sections[sweep.Section]), Value("sides", "int", (int)sweep.Sides),
        Value("sweepDegrees", "float", sweep.SweepDegrees), Value("capped", "bool", sweep.Capped),
        Value("radius", "float", sweep.Radius), new("radiusCurve", "curve", sweep.RadiusCurve.ToJson()),
        Value("twist", "float", sweep.Twist), new("twistCurve", "curve", sweep.TwistCurve.ToJson()),
        Value("start", "float", sweep.Start), Value("end", "float", sweep.End),
        Value("textureV", "string", sweep.Tile ? "tile" : "stretch"), Value("tileLength", "float", sweep.TileLength),
        .. ProceduralGraph.ExposedValue(kind, sweep.Exposed) is { } exposed ? new[] { exposed } : []
    ];

    internal static NodeParameterSnapshot Value(string id, string type, object value) => new(id, type, JsonSerializer.SerializeToElement(value));

    /// <summary>The values of a Shape that somebody adds. A Shape saved without values is a square (its definition), so all are written.</summary>
    internal static NodeParameterSnapshot[] NewShapeValues() => Values(ShapeCards.Recipe(ShapeCards.First));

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
        Add("smoothBelow", "int", (int)modifier.SmoothBelow);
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
            case MeshOperator: return row with { Mesh = Mesh(values) };
            case FillOperator: return row with { Mesh = Mesh(values) with { Fill = Fill(values) } };
            case PartOperator: return row with { Part = Part(values) };
            case KeepOperator: return row with { Keeps = true, Rest = values.Flag("rest") };
            case SweepOperator or RevolveOperator:
                var sweep = Swept(values);
                sweep.Validate(node.Name);
                return row with { Sweep = sweep };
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

    private static GeometryMesh Mesh(NodeValues values) => new(values.Text(PointSet).Trim()) { PointSetIndex = (int)values.Number(PointSetIndex) };

    private static GeometryFill Fill(NodeValues values)
    {
        var fill = new GeometryFill
        {
            EveryInnerLine = values.Choice("holes", GeometryFill.HoleRules) == 1,
            Precision = values.Number("precision"),
            InnerPoints = values.Flag("innerPoints"),
            Distance = values.Number("distance"),
            Flipped = values.Flag("flipped")
        };
        fill.Validate(values.Node.Name);
        return fill;
    }

    private static GeometryPart Part(NodeValues values)
    {
        var part = new GeometryPart
        {
            By = values.Choice("by", GeometryPart.Rules), Center = values.Vector("center"), Size = values.Vector("size"),
            Direction = values.Vector("direction"), Angle = values.Number("angle"), UvFrom = values.Vector("uvFrom"), UvTo = values.Vector("uvTo"),
            First = values.Whole("first"), Run = values.Whole("run"), Every = values.Whole("every"), Rest = values.Flag("rest")
        };
        part.Validate(values.Node.Name);
        return part;
    }

    private static GeometryCopies Copies(NodeValues values)
    {
        var copies = new GeometryCopies(values.Flag("align"), unchecked((uint)values.Whole("seed")), values.Number("scaleFrom"),
            values.Number("scaleTo"), values.Vector("rotationFrom"), values.Vector("rotationTo"))
        {
            PointSet = ReadsPointSet(values.Node) ? values.Text(PointSet).Trim() : null,
            PointSetIndex = (int)values.Number(PointSetIndex),
            CopyColumn = (int)values.Number(CopyColumn),
            CenterColumn = (int)values.Number(CenterColumn)
        };
        if (copies.ScaleFrom < 0 || copies.ScaleTo < 0) throw new InvalidDataException($"'{values.Node.Name}' needs scales that are not negative.");
        return copies;
    }

    private static GeometrySweep Swept(NodeValues values) => PinStage(values.Node.Kind) == ProceduralResourceSchema.RevolveStage ? Shared(values) with
    {
        Revolves = true,
        Flipped = values.Flag("flipped"),
        Path = GeometrySweep.ProfilePaths[values.Choice(Path, GeometrySweep.Profiles)],
        Length = values.Number("height"),
        PathRadius = values.Number("innerRadius"),
        PathRadiusTo = values.Number("outerRadius"),
        Radius = values.Number("radiusOrHeight")
    } : Shared(values) with
    {
        Path = values.Choice(Path, GeometrySweep.Paths),
        Length = values.Number("length"),
        PathRadius = values.Number("pathRadius"),
        PathRadiusTo = values.Number("pathRadiusTo"),
        Turns = values.Number("turns"),
        Section = values.Choice("section", GeometrySweep.Sections),
        Radius = values.Number("radius")
    };

    private static GeometrySweep Shared(NodeValues values) => new()
    {
        PointSet = values.Text(PointSet).Trim(),
        PointSetIndex = (int)values.Number(PointSetIndex),
        Follows = values.Flag(Follows),
        Curves = values.Whole(PathCurves),
        Corners = values.Whole(PathCorners),
        Segments = values.Count("segments"),
        Sides = values.Count("sides"),
        SweepDegrees = values.Number("sweepDegrees"),
        Capped = values.Flag("capped"),
        RadiusCurve = values.Curve("radiusCurve"),
        Twist = values.Number("twist"),
        TwistCurve = values.Curve("twistCurve"),
        Start = values.Number("start"),
        End = values.Number("end"),
        Tile = values.Choice("textureV", ["stretch", "tile"]) == 1,
        TileLength = values.Number("tileLength"),
        Exposed = ProceduralGraph.ExposedBits(values.Node.Kind, values.Node.Parameters)
    };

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
            Name = values.CustomName,
            Exposed = ProceduralGraph.ExposedBits(values.Node.Kind, values.Node.Parameters),
            Kind = kind,
            Axis = values.Has("axis") ? values.Choice("axis", Axes) : 1,
            Flags = Bit("enabled", Enabled) | Bit("customPivot", CustomPivot) | Bit("radial", Radial) |
                Bit("keepOriginal", KeepOriginal) | Bit("animated", Animated),
            Count = values.Has("count") ? values.Count("count") : 1,
            // 32 bits without a sign, as in the packet.
            Seed = values.Has("seed") ? unchecked((uint)values.Whole("seed")) : 1,
            SmoothBelow = values.Has("smoothBelow") ? values.Count("smoothBelow") : 0,
            Values = numbers
        };
    }

    /// <summary>The saved values of a node, or the defaults of its definition; not strict: also for a value that is not valid.</summary>
    private sealed class NodeValues(GraphNodeSnapshot node, bool strict = true)
    {
        public GraphNodeSnapshot Node => node;
        public GraphNodeDefinition Definition { get; } = GraphNodeDefinition.Find(node.Kind)!;

        public string? CustomName => Node.Name == Definition.Name ? null : Node.Name;
        public bool Has(string id) => Definition.Parameters.Any(parameter => parameter.Id == id);
        public bool Flag(string id) => Read(id).GetBoolean();
        public int Whole(string id) => Read(id).GetInt32();
        public string Text(string id) => Read(id).GetString() ?? "";
        public GpuCurveData Curve(string id) => CurveParameter.Parse(Read(id));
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
            new($"'{node.Name}' has an invalid value for {Definition.Parameters.Single(parameter => parameter.Id == id).Name}." +
                (node.Parameters?.FirstOrDefault(item => item.Id == id) is { } saved ? CurveParameter.Why(saved.Type, saved.Value) : ""));
        private JsonElement Read(string id)
        {
            var parameter = Definition.Parameters.Single(item => item.Id == id);
            if (node.Parameters?.FirstOrDefault(item => item.Id == id) is not { } saved) return parameter.DefaultValue;
            return NodeParameter.IsValidValue(parameter.Type, saved.Value) ? saved.Value : strict ? throw Invalid(id) : parameter.DefaultValue;
        }
    }
}
