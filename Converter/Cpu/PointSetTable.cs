using LiberaFx.Models.Graph;

namespace LiberaFx.Converter.Cpu;

// The Attribute Graph's Point Sets (docs/design/point-sets-attributes.md), by name. Each
// is a source definition the runtime evaluates into a Point Set: a Procedural Model (its LFGP
// definition) or the live particles of a CPU particle system of the same scope (by name).
// Tags (node tags on its Point Set Output) publish its points into the World Field like a tagged particle system.
public sealed record PointSetDefinition(string Name, byte[] ProceduralModel, string? ParticleSystem = null)
{
    public IReadOnlyList<string> Tags { get; init; } = [];
    // Topology Points: the topology's name and its rule over particles, a Field or another Point Set.
    public string? Topology { get; init; }
    // #193: the merged branch a Constraint link set builds (-1: Topology Points, one branch only).
    public int TopologyBranch { get; init; } = -1;
    public TopologyLayer.ParticleRoute? TopologyRoute { get; init; }
    // #192: the sets that its Procedural Model reads, by index, one for each slot of its plan (table kind 15).
    public IReadOnlyList<int> ModelReads { get; init; } = [];
    // #350: a Line Velocity Field reads how fast the lines' points move.
    public bool Velocities { get; init; }
    // A Procedural Model that changes while playing.
    public bool Changes { get; init; }
    // Engine Mesh: the engine asset identity the host supplies the mesh for.
    public string? EngineMesh { get; init; }
    // #103 phase 5: the engine mesh is a skeletal mesh; the engine supplies its skin and each pose.
    public bool Skinned { get; init; }
    // Point Set Weight between the source and the output: picks favour heavy points.
    public PointSetWeighting? Weighting { get; init; }
    // #105 Procedural Spline: a curve whose points are its knots and primitives its segments.
    public ProceduralCurve? Curve { get; init; }
    // #105 Engine Spline: spline SlotIndex of the slot the game binds (SlotCount sets in all; the first keeps the
    // Point Set's name, the others are "Name#1", "Name#2" …). External Points: the slot of a game point list.
    public string? CurveSlot { get; init; }
    public int SlotIndex { get; init; }
    public int SlotCount { get; init; } = 1;
    public string? PointSlot { get; init; }
    // #165 Bones and sockets: the engine fills PointSlot with the bones of this effect's character (kind 16).
    public BonePointRead? Bones { get; init; }
    // #201 Shared Points: External Points reading a registered shared name instead of a slot (kind 12).
    public SharedPointRead? Shared { get; init; }
    // #106 Point Attributes between the source and the output: an "LFPA" per-point value graph run when the set is built.
    public byte[]? AttributeRule { get; init; }
    // Points that travel in the package: the output's frozen ones (#110, the live source is not read), or those of a card that the
    // converter has them from (BakedPointSources, #116).
    public BakedPoints? Baked { get; init; }
    // #140: something on the CPU reads this set (GpuPointSetSources.CpuReads); a GPU source is read back only then.
    public bool CpuRead { get; init; }
    // #152 Event Points: the event kinds of ParticleSystem the set holds (1 deaths, 2 Emit Event); 0 = its live particles.
    // 4 (#193, alone) = the links that broke in the Constraint of ParticleSystem, or of the constrained set BrokenOf.
    public byte Events { get; init; }
    // #193 Broken links: the card's source name, the constrained set it names (-1: a particle system) and the user
    // columns of PointA and PointB.
    public string BrokenSource { get; init; } = "";
    // #399 Spray (Events 8, alone): ParticleSystem names the water, a Fluid 3D of the scope.
    public PointSetSpray? Spray { get; init; }
    public int BrokenOf { get; init; } = -1;
    public (int A, int B) EndColumns { get; init; } = (-1, -1);
    /// <summary>#347 Event Points with Emit Events: the name of the events that the set reads; null: any.</summary>
    public string? EventName { get; init; }
    // #347 Particle Points and Event Points of particles: the user column (0-based) of the particles' Velocity, only when something reads it.
    public int? VelocityColumn { get; init; }
    // #183 Sort Points between the source and the output: the order (and strips) a topology joins the points in.
    public PointSetSortOrder? Sort { get; init; }
    // #479 the output's Merge Distance: points this close to an earlier one count as one; 0 = every point counts.
    public float MergeDistance { get; init; }
    // #193 Constrain Points between the source and the output: the Constraint owns the set's positions.
    public PointSetConstraint? Constraint { get; init; }
    // #215: the set comes from a Point Set library; its table source goes into the package's library block (kind 17 +
    // key in the table), or, soft, into the library's own .lfxpts file (#244: the package keeps a slot naming the output).
    public Services.PointSets.PointSetLibraryUse? Library { get; init; }
}

/// <summary>#399 the points that a water's surface throws (docs/design/fluid-spray.md): points a second from a square metre
/// at full strength, and the speed (m/s) it starts at. Foam: where the water is churned, in place of the drops it throws. The numbers' limits
/// are Core's (LbFluid3DEvents.h).</summary>
public sealed record PointSetSpray(double Amount, double FromSpeed, bool Foam = false)
{
    /// <summary>In a message: the spray or the foam.</summary>
    public string What => Foam ? "foam" : "spray";
    public const double MaximumAmount = 1_000_000, MinimumSpeed = 0.01, MaximumSpeed = 1000;
}

// #215: the table sources of library sets a compilation wrote (key = SpawnableGroupPackageBinary.LibraryKey(2, payload)).
// #244: Output is the library's Point Set Output; PointKind 1 points, 2 a curve (what a bound .lfxpts file must match).
public sealed record PointSetLibraryPayload(Guid Id, string Name, long Revision, bool Soft, byte[] Key, byte[] Payload)
{
    public string Output { get; init; } = "";
    public byte PointKind { get; init; } = 1;
    // #244: the attribute columns the library output gives (built-in + its Point Attributes), and the ones of them the
    // effect reads (a soft slot lists these; a bound .lfxpts file must give each with the same type).
    public IReadOnlyList<PointAttributeColumns.Column> Columns { get; init; } = [];
    public IReadOnlyList<PointAttributeColumns.Column> Reads { get; init; } = [];
    public static byte PointKindOf(byte[] payload) => payload.Length > 0 && payload[0] == 5 ? (byte)2 : (byte)1;
}

public sealed class PointSetLibraryPayloads
{
    private readonly Dictionary<string, PointSetLibraryPayload> _entries = new(StringComparer.Ordinal);
    public IReadOnlyList<PointSetLibraryPayload> Entries
    {
        get { lock (_entries) return _entries.Values.OrderBy(entry => Convert.ToHexString(entry.Key), StringComparer.Ordinal).ToArray(); }
    }

    public void Add(PointSetLibraryPayload entry)
    {
        lock (_entries)
        {
            var hex = Convert.ToHexString(entry.Key);
            // The same content read hard and soft is stored in the package (hard wins).
            if (!_entries.TryGetValue(hex, out var known) || (known.Soft && !entry.Soft)) _entries[hex] = entry;
        }
    }
}

// #201 (shared-point-sets.md §3): the registry entry an External Points card reads, the names it expands to, and the
// user column (0-based, PointAttributeColumns numbering) each attribute fills; Alive is one of them.
// Conversion (#367): SharedPointConversions.Code; a converted Normal is the point's own normal and fills no column (0).
public sealed record SharedPointRead(Guid Id, string Name, IReadOnlyList<string> Names,
    IReadOnlyList<(string Attribute, int Column, int Conversion)> Columns);

// #165 (bones.md): the card's own list of bones, which counts while the placed effect has none for the slot, and the user
// columns (0-based) that its values fill. Rotation and Velocity have one only when something in the effect reads them: the
// engine then gives the rest pose too. Absolute: the bone's or the socket's own axes, else the turn since the rest pose.
public sealed record BonePointRead(string List, int AliveColumn, int GroupColumn, int? RotationColumn = null, int? VelocityColumn = null, bool Absolute = false);

// #183 Sort Points (Core point_set::SortOrder). Key: 0 keep, 1 along Axis, 2 angle around Axis through Center, 3
// distance from Center, 4 attribute value. Strips: 0 one, 1 Parts equal runs, 2 by the strip attribute rounded to Step.
public sealed record PointSetSortOrder(int Key, int Axis, bool Descending, double[] Center, int Attribute, int Lane,
    int Strips, int Parts, int StripAttribute, int StripLane, float StripStep);

// An attribute lane (Position, Normal, Tangent, UV0, UV1, Color; x..w) mapped to weight 0 at Low and 1 at High.
// Attribute 6 (bone groups, Skeletal Mesh only): the summed skin weight on the named bones ("Name*" = prefix).
// Attribute 7 (#101 material sections): 1 in the named sections ("Name*" = prefix, "#k" = section k), else 0.
public sealed record PointSetWeighting(int Attribute, int Lane, float Low, float High)
{
    public const int BonesAttribute = 6, SectionsAttribute = 7, VolumeAttribute = 8;
    /// <summary>Attribute 8 (#192, the inside of a shape): a triangle weighs the volume of its pyramid to the middle.</summary>
    public static PointSetWeighting Volume { get; } = new(VolumeAttribute, 0, 0, 1);
    // Bone names (attribute 6) or section names (attribute 7).
    public IReadOnlyList<string> Names { get; init; } = [];
    public bool HasNames => Attribute is BonesAttribute or SectionsAttribute;
}

public sealed record PointSetTable(IReadOnlyList<PointSetDefinition> Sets)
{
    public static PointSetTable Empty { get; } = new([]);
    // #107 user attribute columns of the scope, in first-declared order: column k is runtime attribute
    // PointAttributeColumns.FirstColumn + k on every set; a set whose Point Attributes do not declare it reads zeros.
    public IReadOnlyList<PointAttributeColumns.Column> Columns { get; init; } = [];
    // #215: library sources the compilation wrote as table kind 17 (filled while the CPU programs are written).
    public PointSetLibraryPayloads LibraryPayloads { get; init; } = new();
    // #534: the columns that the host graphs read, which are lowered before the table is written (HostPointSetLowering).
    public IReadOnlySet<string> HostReads { get; init; } = new HashSet<string>();

    // The runtime attribute number of a user column, or throws with a readable message.
    public int ColumnAttribute(string name, string reader)
    {
        for (var index = 0; index < Columns.Count; index++)
            if (Columns[index].Name == name) return PointAttributeColumns.FirstColumn + index;
        throw new InvalidDataException(name.Length == 0
            ? $"'{reader}' needs an attribute name."
            : $"'{reader}' reads attribute '{name}', which no Point Set of this effect has. Declare '{name}' on a Point Attributes card's Render Output, or use a source that brings it.");
    }

    public PointAttributeColumns.Column? FindColumn(string name) => Columns.FirstOrDefault(column => column.Name == name);
    public const string OutputKind = "PointSetOutput";
    public const string ParticlesKind = "PointSetParticles";
    public const string EventsKind = "PointSetEvents";
    public const string TopologyKind = "PointSetTopology";
    public const string EngineMeshKind = "PointSetEngineMesh";
    public const string SkeletalMeshKind = "PointSetSkeletalMesh";
    public const string WeightKind = "PointSetWeight";
    public const string SortKind = "PointSetSort";
    public const string AttributesKind = PointAttributeCompilation.OwnerKind;
    public const string ProceduralSplineKind = "PointSetProceduralSpline";
    public const string EngineSplineKind = "PointSetEngineSpline";
    public const string ExternalPointsKind = "PointSetExternalPoints";
    public const int MaxSplinesPerSlot = 16;

    // The name of spline `index` of an Engine Spline Point Set.
    public static string SplineName(string name, int index) => index == 0 ? name : $"{name}#{index}";
    private static readonly string[] WeightAttributes = ["Position", "Normal", "Tangent", "UV0", "UV1", "Color"];
    private static readonly int[] WeightWidths = [3, 3, 4, 2, 2, 4];

    // The node feeding a Point Set Output (through any Point Set Weight and Point Attributes) and the weighting, or null
    // when unwired.
    public static (GraphNodeSnapshot Source, PointSetWeighting? Weighting)? Source(GraphSnapshot graph, Guid outputId) =>
        Chain(graph, outputId) is { } chain ? (chain.Source, chain.Weighting) : null;

    /// <summary>A source card that can be read without its graph: one that takes another card (<see cref="IBakedPointSource.TakesSource"/>) has those in its child graph.</summary>
    public static GraphNodeSnapshot Alone(GraphSnapshot graph, GraphNodeSnapshot card, int depth = 0)
    {
        if (BakedPointSources.Find(card.Kind.Value) is not { TakesSource: true }) return card;
        if (depth == 64) throw new InvalidDataException($"'{card.Name}' takes its own lines. Connect something else.");
        // In the order of its inputs; a card on two of them counts once.
        var given = graph.Connections.Where(item => item.TargetNodeId == card.Id).OrderBy(item => item.TargetPortId, StringComparer.Ordinal)
            .Select(edge => graph.Nodes.FirstOrDefault(item => item.Id == edge.SourceNodeId)).OfType<GraphNodeSnapshot>().DistinctBy(item => item.Id);
        return card with { ChildGraph = new([.. given.Select(item => Alone(graph, item, depth + 1))], []) };
    }

    // #110: the frozen LFBK of a Point Set Output with Use Frozen on, or null when it is off.
    public static byte[]? FrozenData(GraphNodeSnapshot output)
    {
        if (Effective(output, "useFrozen").ValueKind != System.Text.Json.JsonValueKind.True) return null;
        var data = Effective(output, "frozenData");
        var text = data.ValueKind == System.Text.Json.JsonValueKind.String ? data.GetString() ?? "" : "";
        if (text.Length == 0)
            throw new InvalidDataException($"Point Set '{Text(output).Trim()}': Use Frozen is on but nothing is frozen. Press Freeze, or turn Use Frozen off.");
        try
        {
            var bytes = Convert.FromBase64String(text);
            if (Services.Bake.BakeFile.Read(bytes).Header.Kind == Services.Bake.BakeFile.BakeKind.PointSet) return bytes;
        }
        catch (Exception error) when (error is InvalidDataException or FormatException) // damaged
        {
            throw new InvalidDataException($"Point Set '{Text(output).Trim()}': this editor cannot read the frozen points. Press Freeze again, or turn Use Frozen off. ({error.Message})", error);
        }
        throw new InvalidDataException($"Point Set '{Text(output).Trim()}': the frozen data is not a Point Set.");
    }

    // The Point Attributes card between a Point Set Output and its source, or null.
    public static GraphNodeSnapshot? Attributes(GraphSnapshot graph, Guid outputId) => Chain(graph, outputId)?.Attributes;

    // #193: the Constrain Points card between a Point Set Output and its source, or null (at most one).
    public static GraphNodeSnapshot? Constrain(GraphSnapshot graph, Guid outputId)
    {
        GraphNodeSnapshot? found = null;
        var edge = graph.Connections.FirstOrDefault(item => item.TargetNodeId == outputId && item.TargetPortId == "model");
        for (var hops = 0; edge is not null && hops < 64; hops++)
        {
            var node = graph.Nodes.FirstOrDefault(item => item.Id == edge.SourceNodeId);
            if (node is null) break;
            if (node.Kind.Value == PointSetConstraintCompilation.Kind)
            {
                if (found is not null) throw new InvalidDataException($"'{node.Name}': a Point Set has one Constrain Points card; remove the extra one.");
                found = node;
            }
            edge = graph.Connections.FirstOrDefault(item => item.TargetNodeId == node.Id && item.TargetPortId == "value");
        }
        return found;
    }

    // #193: the Constraint Shape cards between a Point Set Output and its source, from the source on.
    public static IReadOnlyList<GraphNodeSnapshot> ConstraintShapeCards(GraphSnapshot graph, Guid outputId)
    {
        var found = new List<GraphNodeSnapshot>();
        var edge = graph.Connections.FirstOrDefault(item => item.TargetNodeId == outputId && item.TargetPortId == "model");
        for (var hops = 0; edge is not null && hops < 64; hops++)
        {
            var node = graph.Nodes.FirstOrDefault(item => item.Id == edge.SourceNodeId);
            if (node is null) break;
            if (node.Kind.Value == PointSetConstraintCompilation.ShapeKind) found.Insert(0, node);
            edge = graph.Connections.FirstOrDefault(item => item.TargetNodeId == node.Id && item.TargetPortId == "value");
        }
        return found;
    }

    private static float MergeDistance(GraphNodeSnapshot output) =>
        Effective(output, "mergeDistance") is { ValueKind: System.Text.Json.JsonValueKind.Number } number && (float)number.GetDouble() is var value &&
        float.IsFinite(value) && value >= 0 ? value
            : throw new InvalidDataException($"Point Set '{Text(output).Trim()}': Merge Distance is a distance, 0 or more.");

    // #183: the Sort Points card between a Point Set Output and its source, or null.
    public static PointSetSortOrder? SortOrder(GraphSnapshot graph, Guid outputId) => Chain(graph, outputId)?.Sort;

    private static (GraphNodeSnapshot Source, PointSetWeighting? Weighting, GraphNodeSnapshot? Attributes, PointSetSortOrder? Sort)? Chain(GraphSnapshot graph, Guid outputId)
    {
        var edge = graph.Connections.FirstOrDefault(item => item.TargetNodeId == outputId && item.TargetPortId == "model");
        PointSetWeighting? weighting = null;
        GraphNodeSnapshot? attributes = null;
        PointSetSortOrder? sort = null;
        for (var hops = 0; edge is not null && hops < 64; hops++)
        {
            var node = graph.Nodes.FirstOrDefault(item => item.Id == edge.SourceNodeId);
            if (node is null) return null;
            if (node.Kind.Value == SortKind)
            {
                if (sort is not null)
                    throw new InvalidDataException($"'{node.Name}': a Point Set has one Sort Points card; remove the extra one.");
                sort = Sort(node);
            }
            else if (node.Kind.Value == WeightKind)
            {
                if (weighting is not null)
                    throw new InvalidDataException($"'{node.Name}': a Point Set has one Point Set Weight; remove the extra one.");
                weighting = Weighting(node);
            }
            else if (node.Kind.Value == AttributesKind)
            {
                if (attributes is not null)
                    throw new InvalidDataException($"'{node.Name}': a Point Set has one Point Attributes card; put everything in one graph.");
                attributes = node;
            }
            else if (node.Kind.Value is PointSetConstraintCompilation.Kind or PointSetConstraintCompilation.ShapeKind)
            {
                // #193: read by Constrain() and ConstraintShapeCards(); it changes positions only, after everything else.
            }
            else return (Alone(graph, node), weighting, attributes, sort);
            edge = graph.Connections.FirstOrDefault(item => item.TargetNodeId == node.Id && item.TargetPortId == "value");
            if (edge is null) throw new InvalidDataException($"'{node.Name}' has no source: connect a Procedural Model, Point File, Engine Mesh, Particle Points or Topology Points.");
        }
        return null;
    }

    // #183 Sort Points: the card's settings, checked.
    private static PointSetSortOrder Sort(GraphNodeSnapshot node)
    {
        static int Lane(string text) => text switch { "x" => 0, "y" => 1, "z" => 2, "w" => 3, _ => -1 };
        int Attribute(string id) => Array.IndexOf(WeightAttributes, EffectiveValue(node, id).GetString() ?? "");
        var key = (EffectiveValue(node, "sortBy").GetString() ?? "") switch
        {
            "keep" => 0, "axis" => 1, "angle" => 2, "distance" => 3, "attribute" => 4,
            var other => throw new InvalidDataException($"'{node.Name}': unknown Sort by '{other}'.")
        };
        var axis = Lane(EffectiveValue(node, "axis").GetString() ?? "");
        if (axis is < 0 or > 2) throw new InvalidDataException($"'{node.Name}': the axis is X, Y or Z.");
        var centerValue = EffectiveValue(node, "center");
        var center = centerValue.ValueKind == System.Text.Json.JsonValueKind.Array
            ? centerValue.EnumerateArray().Select(item => item.ValueKind == System.Text.Json.JsonValueKind.Number ? item.GetDouble() : double.NaN).ToArray()
            : [0d, 0, 0];
        if (center.Length != 3 || center.Any(value => !double.IsFinite(value) || Math.Abs(value) > float.MaxValue))
            throw new InvalidDataException($"'{node.Name}' needs a finite center.");
        var attribute = Attribute("attribute");
        var lane = Lane(EffectiveValue(node, "lane").GetString() ?? "");
        if (key == 4 && (attribute < 0 || lane < 0 || lane >= WeightWidths[attribute]))
            throw new InvalidDataException($"'{node.Name}': choose an attribute and one of its channels to sort by.");
        var strips = (EffectiveValue(node, "strips").GetString() ?? "") switch
        {
            "one" => 0, "parts" => 1, "attribute" => 2,
            var other => throw new InvalidDataException($"'{node.Name}': unknown Split into strips '{other}'.")
        };
        var parts = EffectiveValue(node, "parts") is { ValueKind: System.Text.Json.JsonValueKind.Number } partsValue ? partsValue.GetDouble() : 1;
        if (strips == 1 && (parts is < 1 or > 65536 || parts != Math.Floor(parts)))
            throw new InvalidDataException($"'{node.Name}': Parts is a whole number from 1 to 65536.");
        var stripAttribute = Attribute("stripAttribute");
        var stripLane = Lane(EffectiveValue(node, "stripLane").GetString() ?? "");
        var step = EffectiveValue(node, "stripStep") is { ValueKind: System.Text.Json.JsonValueKind.Number } stepValue ? stepValue.GetSingle() : 1f;
        if (strips == 2 && (stripAttribute < 0 || stripLane < 0 || stripLane >= WeightWidths[stripAttribute] || !float.IsFinite(step) || step <= 0))
            throw new InvalidDataException($"'{node.Name}': choose the strip attribute, one of its channels and a Strip step above 0.");
        return new PointSetSortOrder(key, axis, EffectiveValue(node, "descending").ValueKind == System.Text.Json.JsonValueKind.True,
            center, Math.Max(attribute, 0), Math.Max(lane, 0), strips, strips == 1 ? (int)parts : 1,
            Math.Max(stripAttribute, 0), Math.Max(stripLane, 0), strips == 2 ? step : 1f);
    }

    private static PointSetWeighting Weighting(GraphNodeSnapshot node)
    {
        var low = Number(node, "low", 0);
        var high = Number(node, "high", 1);
        if (!float.IsFinite(low) || !float.IsFinite(high) || high < low)
            throw new InvalidDataException($"'{node.Name}': High must be at least Low.");
        if (Parameter(node, "attribute") is "Bones" or "Sections")
        {
            var sections = Parameter(node, "attribute") == "Sections";
            var names = Parameter(node, sections ? "sections" : "bones").Split(',', StringSplitOptions.RemoveEmptyEntries | StringSplitOptions.TrimEntries)
                .Distinct(StringComparer.Ordinal).ToArray();
            if (names.Length == 0)
                throw new InvalidDataException(sections ? $"'{node.Name}': name the sections, for example Visor or #1." : $"'{node.Name}': name the bones, for example Hand_L*.");
            if (names.Length > 256 || names.Any(name => System.Text.Encoding.UTF8.GetByteCount(name) > 256 || name == "*"))
                throw new InvalidDataException($"'{node.Name}': use at most 256 names of up to 256 bytes (a lone * is not a name).");
            return new PointSetWeighting(sections ? PointSetWeighting.SectionsAttribute : PointSetWeighting.BonesAttribute, 0, low, high) { Names = names };
        }
        var attribute = Array.IndexOf(WeightAttributes, Parameter(node, "attribute") is { Length: > 0 } text ? text : "Color");
        if (attribute < 0) throw new InvalidDataException($"'{node.Name}' has an unknown attribute.");
        var lane = (Parameter(node, "lane") is { Length: > 0 } laneText ? laneText : "x") switch
        {
            "x" => 0, "y" => 1, "z" => 2, "w" => 3, _ => throw new InvalidDataException($"'{node.Name}' has an unknown channel.")
        };
        if (lane >= WeightWidths[attribute])
            throw new InvalidDataException($"'{node.Name}': {WeightAttributes[attribute]} has only {WeightWidths[attribute]} channels.");
        return new PointSetWeighting(attribute, lane, low, high);
    }
    public static bool IsEngineMeshKind(string kind) => kind is EngineMeshKind or SkeletalMeshKind;
    // Engine Mesh identities the package needs (the engine supplies each).
    public IReadOnlyList<string> EngineMeshes => Sets.Select(set => set.EngineMesh).OfType<string>().Distinct(StringComparer.Ordinal).ToArray();

    public PointSetDefinition? Find(string name) => Sets.FirstOrDefault(set => set.Name == name);
    // A tagged Point Set is a World Field source even when nothing in the scope samples it.
    public bool PublishesToWorldField => Sets.Any(set => set.Tags.Count > 0);
    // #193: a Constrain Points card reads a Field where the Owner Matrix places its points (shared points are in the world).
    public bool ReadsField => Sets.Any(set => set.Constraint is { Field.Length: > 0 } && set.Shared is null);
    public int IndexOf(string name)
    {
        for (var index = 0; index < Sets.Count; index++) if (Sets[index].Name == name) return index;
        return -1;
    }

    public static IReadOnlyList<string> Names(GraphSnapshot root)
    {
        if (GraphLayers.Find(root, GraphLayer.Attribute)?.ChildGraph is not { } graph) return [];
        graph = ShapeCards.Expand(graph);
        var names = new List<string>();
        foreach (var output in graph.Nodes.Where(node => node.Kind.Value == OutputKind))
        {
            var name = Text(output).Trim();
            if (name.Length == 0) continue;
            // An Engine Spline holding several splines names each one.
            var splines = Source(graph, output.Id) is ({ } source, _) && source.Kind.Value == EngineSplineKind ? SplineCount(source) : 1;
            for (var index = 0; index < splines; index++) names.Add(SplineName(name, index));
        }
        return names.Distinct(StringComparer.Ordinal).ToArray();
    }

    private static int SplineCount(GraphNodeSnapshot node) =>
        Math.Clamp((int)Math.Round(Effective(node, "count").GetDouble()), 1, MaxSplinesPerSlot);

    /// <param name="derivedNumbers">WorldFieldTable.DerivedNumbers of the whole effect, when <paramref name="root"/> is an
    /// effect placed in it.</param>
    public static PointSetTable Extract(GraphSnapshot root, IReadOnlyDictionary<Guid, int>? derivedNumbers = null)
    {
        var derived = WorldFieldTable.DerivedTopologies(root, derivedNumbers);
        // #193: the ◆ topologies Constraint Solvers link with are built by hidden Topology Points sets too.
        var constraints = CpuParticleCompilation.ConstraintTopologies(root);
        var copies = GeometryCopyAttributes.Read(root);
        if (GraphLayers.Find(root, GraphLayer.Attribute)?.ChildGraph is not { } graph)
        {
            if (copies.Count == 0 && derived.Count == 0 && constraints.Count == 0 && WorldFieldTable.DerivedCurves(root, derivedNumbers).Count == 0) return Empty;
            graph = new GraphSnapshot([], []);
        }
        graph = ShapeCards.Expand(graph); // #192: a shape card is a source and its output in one
        // #215: library-reading External Points become the library's nodes (marked with their library).
        graph = Services.PointSets.PointSetLibrary.Lower(graph);
        var libraryUses = new Dictionary<string, Services.PointSets.PointSetLibraryUse>(StringComparer.Ordinal);
        var incoming = graph.Connections.ToLookup(edge => edge.TargetNodeId);
        var sets = new List<PointSetDefinition>();
        var reading = new List<(int Set, GraphNodeSnapshot Model)>();
        // Fields from a topology read its lines through a hidden Topology Points set with their internal tag.
        foreach (var (hiddenName, hiddenTopology, tags, velocities) in derived)
            sets.Add(new PointSetDefinition(hiddenName, []) { Tags = tags, Topology = hiddenTopology, Velocities = velocities });
        foreach (var (hiddenName, hiddenTopology, branch) in constraints)
            sets.Add(new PointSetDefinition(hiddenName, []) { Topology = hiddenTopology, TopologyBranch = branch });
        var ruleStarts = new List<(int Start, GraphNodeSnapshot? Rule, PointSetSortOrder? Sort, float Merge)>();
        // #107: the user columns every Point Attributes card declares, numbered once for the scope.
        var columns = new List<PointAttributeColumns.Column>(copies);
        var reads = new Lazy<IReadOnlySet<string>>(() => Services.PointSets.PointSetLibraryColumns.Reads(root));
        foreach (var output in graph.Nodes.Where(node => node.Kind.Value == OutputKind))
        {
            var name = Text(output).Trim();
            if (name.Length == 0) throw new InvalidDataException("A Point Set Output needs a Point Set name.");
            if (sets.Any(set => set.Name == name))
                throw new InvalidDataException($"Two Point Set Outputs are named '{name}'. Point Set names must be unique.");
            if (FrozenData(output) is { } frozen)
            {
                var frozenTags = GraphLayers.ReadTags(output);
                foreach (var tag in frozenTags)
                    if (LiberaTag.Error(tag) is { } error) throw new InvalidDataException($"Point Set '{name}': {error}");
                ruleStarts.Add((sets.Count, null, SortOrder(graph, output.Id), MergeDistance(output)));
                sets.Add(new PointSetDefinition(name, [])
                {
                    Tags = frozenTags.Distinct(StringComparer.Ordinal).OrderBy(tag => tag, StringComparer.Ordinal).ToArray(),
                    Baked = Declared(BakedPoints.Of(frozen)),
                    Weighting = Source(graph, output.Id)?.Weighting
                });
                continue;
            }
            var (model, weighting) = Source(graph, output.Id)
                ?? throw new InvalidDataException($"Point Set '{name}' has no source: connect a Procedural Model, Procedural Spline, Point File, Text, Engine Mesh, Skeletal Mesh, Engine Spline, External Points, Particle Points or Topology Points to its Source input.");
            if (EmitShapeLowering.IsFilled(output)) weighting = PointSetWeighting.Volume;
            if (Services.PointSets.PointSetLibrary.Use(model) is { } libraryUse) libraryUses[name] = libraryUse;
            if (weighting?.Attribute == PointSetWeighting.BonesAttribute && model.Kind.Value != SkeletalMeshKind)
                throw new InvalidDataException($"Point Set '{name}': weighting by bones needs a Skeletal Mesh source.");
            // #101: sections are a mesh's sub-meshes (a Procedural Model is one section, #0).
            if (weighting?.Attribute == PointSetWeighting.SectionsAttribute && !IsEngineMeshKind(model.Kind.Value) && ProceduralResourceSchema.Name(model.Kind) != "ProceduralModel")
                throw new InvalidDataException($"Point Set '{name}': weighting by sections needs a mesh source (Engine Mesh, Skeletal Mesh or Procedural Model).");
            // Every set this output makes (an Engine Spline's several) takes the output's Point Attributes.
            var attributes = Attributes(graph, output.Id);
            if (attributes is not null)
                Declare(PointAttributeColumns.Of(attributes));
            ruleStarts.Add((sets.Count, attributes, SortOrder(graph, output.Id), MergeDistance(output)));
            var tags = GraphLayers.ReadTags(output);
            foreach (var tag in tags)
                if (LiberaTag.Error(tag) is { } error) throw new InvalidDataException($"Point Set '{name}': {error}");
            tags = tags.Distinct(StringComparer.Ordinal).OrderBy(tag => tag, StringComparer.Ordinal).ToArray();
            if (BakedPointSources.Find(model.Kind.Value) is { } bakedSource)
            {
                if (bakedSource.Curve(model, name) is { } lines)
                {
                    Declare(lines.Parts?.Attributes ?? []);
                    sets.Add(new PointSetDefinition(name, []) { Tags = tags, Curve = lines, Weighting = weighting });
                    continue;
                }
                sets.Add(new PointSetDefinition(name, []) { Tags = tags, Weighting = weighting, Baked = Declared(bakedSource.Points(model, name)) });
                continue;
            }
            if (IsEngineMeshKind(model.Kind.Value))
            {
                var skinned = model.Kind.Value == SkeletalMeshKind;
                var mesh = Parameter(model, "mesh").Trim();
                if (mesh.Length == 0)
                    throw new InvalidDataException($"Point Set '{name}': choose the mesh asset of its {(skinned ? "Skeletal Mesh" : "Engine Mesh")}.");
                if (System.Text.Encoding.UTF8.GetByteCount(mesh) > 1024) throw new InvalidDataException($"Point Set '{name}': the mesh asset identity is longer than 1024 bytes.");
                if (sets.Any(set => set.EngineMesh == mesh && set.Skinned != skinned))
                    throw new InvalidDataException($"Point Set '{name}': '{mesh}' is used both as an Engine Mesh and as a Skeletal Mesh.");
                sets.Add(new PointSetDefinition(name, []) { Tags = tags, EngineMesh = mesh, Skinned = skinned, Weighting = weighting });
                continue;
            }
            if (model.Kind.Value is EngineSplineKind or ExternalPointsKind)
            {
                if (weighting?.Attribute == PointSetWeighting.BonesAttribute)
                    throw new InvalidDataException($"Point Set '{name}': weighting by bones needs a Skeletal Mesh source.");
                if (model.Kind.Value == ExternalPointsKind && IsShared(model))
                {
                    sets.Add(new PointSetDefinition(name, []) { Tags = tags, Shared = SharedRead(model, name, columns), Weighting = weighting });
                    continue;
                }
                var slot = (Effective(model, "slot").GetString() ?? "").Trim();
                if (slot.Length == 0) throw new InvalidDataException($"Point Set '{name}': name the slot the game fills.");
                if (System.Text.Encoding.UTF8.GetByteCount(slot) > 1000) throw new InvalidDataException($"Point Set '{name}': the slot name is too long.");
                if (model.Kind.Value == ExternalPointsKind)
                {
                    if (IsBones(model))
                    {
                        var bones = BoneRead(model, name, columns, reads.Value);
                        // A placed effect fills a slot once, so two cards cannot want different bones in it.
                        if (bones.List.Length > 0 && sets.FirstOrDefault(set => set.PointSlot == slot && set.Bones is { List.Length: > 0 } other && other.List != bones.List) is { } clash)
                            throw new InvalidDataException($"The Point Sets '{clash.Name}' and '{name}' fill slot '{slot}' with different bones. Give one of them another slot.");
                        sets.Add(new PointSetDefinition(name, []) { Tags = tags, PointSlot = slot, Bones = bones, Weighting = weighting });
                        continue;
                    }
                    sets.Add(new PointSetDefinition(name, []) { Tags = tags, PointSlot = slot, Weighting = weighting });
                    continue;
                }
                var count = Effective(model, "count").GetDouble();
                if (count is < 1 or > MaxSplinesPerSlot || Math.Truncate(count) != count)
                    throw new InvalidDataException($"Point Set '{name}': Most splines is a whole number from 1 to {MaxSplinesPerSlot}.");
                if (sets.Any(set => set.CurveSlot == slot))
                    throw new InvalidDataException($"Point Set '{name}': slot '{slot}' is used by two Engine Splines. Raise Most splines on one instead.");
                for (var index = 0; index < (int)count; index++)
                {
                    var splineName = SplineName(name, index);
                    if (sets.Any(set => set.Name == splineName))
                        throw new InvalidDataException($"Two Point Sets are named '{splineName}'. Point Set names must be unique.");
                    sets.Add(new PointSetDefinition(splineName, []) { Tags = tags, CurveSlot = slot, SlotIndex = index, SlotCount = (int)count, Weighting = weighting });
                }
                continue;
            }
            if (model.Kind.Value == TopologyKind)
            {
                var topology = Parameter(model, "topology").Trim();
                if (topology.Length == 0) throw new InvalidDataException($"Point Set '{name}': choose the topology of its Topology Points.");
                sets.Add(new PointSetDefinition(name, []) { Tags = tags, Topology = topology, Weighting = weighting });
                continue;
            }
            if (model.Kind.Value == ProceduralSplineKind)
            {
                if (weighting?.Attribute == PointSetWeighting.BonesAttribute)
                    throw new InvalidDataException($"Point Set '{name}': weighting by bones needs a Skeletal Mesh source.");
                var curve = ProceduralSplineKnots.Parse(Effective(model, "curveType").GetString() ?? "",
                    Effective(model, "closed").ValueKind == System.Text.Json.JsonValueKind.True, Effective(model, "knots").GetString() ?? "", name);
                sets.Add(new PointSetDefinition(name, []) { Tags = tags, Curve = curve, Weighting = weighting });
                continue;
            }
            if (model.Kind.Value is ParticlesKind or EventsKind)
            {
                var system = Parameter(model, "system").Trim();
                var events = model.Kind.Value == EventsKind ? EventKinds(model, name) : (byte)0;
                if (events == SprayEvents)
                {
                    var foam = EffectiveValue(model, "events").GetString() == FoamEventsValue;
                    if (system.Length == 0) throw new InvalidDataException($"Point Set '{name}': choose the Fluid 3D whose {(foam ? "foam" : "spray")} its Event Points holds.");
                    double Number(string id, double least, double most) => Effective(model, id) is { ValueKind: System.Text.Json.JsonValueKind.Number } number &&
                        number.GetDouble() is var value && value >= least && value <= most ? value
                        : throw new InvalidDataException($"Point Set '{name}': {(id == "amount" ? "Amount" : "From speed")} of its Event Points must be from {least} to {most}.");
                    sets.Add(new PointSetDefinition(name, [], system)
                    {
                        Tags = tags, Weighting = weighting, Events = events, Spray = new(Number("amount", 0, PointSetSpray.MaximumAmount),
                            Number("fromSpeed", PointSetSpray.MinimumSpeed, PointSetSpray.MaximumSpeed), foam)
                    });
                    continue;
                }
                if (system.Length == 0)
                    throw new InvalidDataException(events == BrokenEvents
                        ? $"Point Set '{name}': choose the particle system or the Point Set whose broken links its Event Points holds."
                        : $"Point Set '{name}': choose the particle system of its {(events != 0 ? "Event Points" : "Particle Points")}.");
                if (events == BrokenEvents)
                {
                    int EndColumn(string column)
                    {
                        var at = columns.FindIndex(item => item.Name == column);
                        if (at < 0)
                        {
                            columns.Add(new PointAttributeColumns.Column(column, 1));
                            return columns.Count - 1;
                        }
                        return columns[at].Width == 1 ? at
                            : throw new InvalidDataException($"Point Set '{name}': attribute '{column}' must be a Float; Broken links writes it.");
                    }
                    sets.Add(new PointSetDefinition(name, [])
                    {
                        Tags = tags, Weighting = weighting, Events = events, BrokenSource = system, EndColumns = (EndColumn(PointAColumn), EndColumn(PointBColumn))
                    });
                    continue;
                }
                // #347: the particles' own Velocity, when something reads it; a Point Attributes card that makes one keeps its own.
                int? velocity = null;
                if (reads.Value.Contains(VelocityAttribute) && !(attributes is not null && PointAttributeColumns.Of(attributes).Any(column => column.Name == VelocityAttribute)))
                {
                    Declare([new PointAttributeColumns.Column(VelocityAttribute, 3)]);
                    velocity = columns.FindIndex(column => column.Name == VelocityAttribute);
                }
                sets.Add(new PointSetDefinition(name, [], system) { Tags = tags, Weighting = weighting, Events = events, VelocityColumn = velocity, EventName = EventName(model, events) });
                continue;
            }
            if (ProceduralResourceSchema.Name(model.Kind) != "ProceduralModel")
                throw new InvalidDataException($"Point Set '{name}' needs a Procedural Model, Point File, Engine Mesh, Particle Points or Topology Points as its Source.");
            if (incoming[model.Id].Any())
                throw new InvalidDataException($"Point Set '{name}': connected Procedural Model parameters are not supported yet; set them in its Flow.");
            if (GeometryPointSetBinding.ReadsPointSets(model)) reading.Add((sets.Count, model));
            model = GeometryCopyAttributes.Bind(model, copies.Count == 0 ? [] : columns);
            var recipe = ProceduralResourceSchema.ReadEffective(model);
            sets.Add(new PointSetDefinition(name, ProceduralDefinitionWriter.EncodeModel(recipe, model, incoming))
            {
                Tags = tags, Weighting = weighting, Changes = GeometryBudget.Changing(ProceduralGeometryGraph.Rows(recipe), _ => 0)[^1]
            });
        }
        if (columns.Count > PointAttributeColumns.MaximumColumns)
            throw new InvalidDataException($"The Point Sets declare more than {PointAttributeColumns.MaximumColumns} attributes in all. Share names between Point Sets or remove some.");
        for (var range = 0; range < ruleStarts.Count; range++)
        {
            var end = range + 1 < ruleStarts.Count ? ruleStarts[range + 1].Start : sets.Count;
            // #183: Sort Points does not reorder a curve; its knots are already in order along it.
            if (ruleStarts[range].Sort is { } sort)
                for (var index = ruleStarts[range].Start; index < end; index++)
                {
                    if (sets[index].Curve is not null || sets[index].CurveSlot is not null)
                        throw new InvalidDataException($"Point Set '{sets[index].Name}': a spline's points are already in order along it. Remove Sort Points.");
                    sets[index] = sets[index] with { Sort = sort };
                }
            if (ruleStarts[range].Merge > 0)
                for (var index = ruleStarts[range].Start; index < end; index++)
                {
                    if (sets[index].Curve is not null || sets[index].CurveSlot is not null)
                        throw new InvalidDataException($"Point Set '{sets[index].Name}': Merge Distance joins the points of a surface or a cloud, and a spline has only its knots. Set it to 0; for fewer points on the spline, let fewer particles sample it.");
                    sets[index] = sets[index] with { MergeDistance = ruleStarts[range].Merge };
                }
            if (ruleStarts[range].Rule is not { } owner) continue;
            // #491: a spline makes the Normal from its frame at every place, so a value at its knots would be read by nobody.
            if (PointAttributeCompilation.WritesNormal(owner))
                for (var index = ruleStarts[range].Start; index < end; index++)
                    if (sets[index].Curve is not null || sets[index].CurveSlot is not null)
                        throw new InvalidDataException($"Point Set '{sets[index].Name}': the Normal of a spline comes from its curve, so Point Attributes cannot write it. Turn the knots with their Roll, or declare an attribute of your own, for example 'Direction:Float3', and read that.");
            var rule = PointAttributeCompilation.Compile(owner, columns);
            for (var index = ruleStarts[range].Start; index < end; index++) sets[index] = sets[index] with { AttributeRule = rule };
        }
        // #215: the sets read from a Point Set library (their source is stored once, in the library block).
        if (libraryUses.Count != 0)
            for (var index = 0; index < sets.Count; index++)
                if (libraryUses.TryGetValue(sets[index].Name, out var use))
                    sets[index] = sets[index] with { Library = use };
        // Curve Fields (#105) read a curve Point Set (an Engine Spline's extra splines too) through their internal tag.
        foreach (var (curveName, tag) in WorldFieldTable.DerivedCurves(root, derivedNumbers))
        {
            var found = false;
            for (var index = 0; index < sets.Count; index++)
            {
                var set = sets[index];
                if (set.Name != curveName && !(set.CurveSlot is not null && set.Name.StartsWith(curveName + "#", StringComparison.Ordinal))) continue;
                if (set.Curve is null && set.CurveSlot is null)
                    throw new InvalidDataException($"Curve Field: Point Set '{curveName}' is not a curve. Use a Procedural Spline or an Engine Spline.");
                if (set.Curve?.Strips is { Count: > 1 })
                    throw new InvalidDataException($"Curve Field: Point Set '{curveName}' holds several curves, and a Curve Field follows one.");
                sets[index] = set with { Tags = [.. set.Tags, tag] };
                found = true;
            }
            if (!found) throw new InvalidDataException($"Curve Field: there is no Point Set named '{curveName}'.");
        }
        // Topology rules resolve against the whole table: their Source may name another Point Set.
        if (sets.Any(set => set.Topology is not null))
        {
            var table = new PointSetTable(sets);
            for (var index = 0; index < sets.Count; index++)
                if (sets[index].Topology is { } topology)
                {
                    var route = TopologyLayer.PointSetRoute(root, topology, sets[index].Name, table, sets[index].TopologyBranch);
                    if (route.PointSet >= 0 && sets[route.PointSet].Topology is not null)
                        throw new InvalidDataException($"Point Set '{sets[index].Name}': topology '{topology}' is built from Topology Points '{sets[route.PointSet].Name}'. Build it from particles, a Field or a mesh Point Set.");
                    if (sets[index].Velocities && route.Gpu)
                        throw new InvalidDataException($"Line Velocity Field: the lines of topology '{topology}' are made by GPU particles, whose velocity it cannot read. Use a CPU particle system for the heads of the lines; GPU particles can still read the Field.");
                    sets[index] = sets[index] with { TopologyRoute = route };
                }
        }
        // #193 Constrain Points: the card's settings, checked against the set's source, then its link sets and columns.
        foreach (var output in graph.Nodes.Where(node => node.Kind.Value == OutputKind))
        {
            var shapes = ConstraintShapeCards(graph, output.Id);
            var name = Text(output).Trim();
            if (Constrain(graph, output.Id) is not { } card)
            {
                if (shapes.Count > 0)
                    throw new InvalidDataException($"'{shapes[0].Name}' of Point Set '{name}' belongs to a Constraint. Put Constrain Points into the same chain, or remove the shape.");
                continue;
            }
            var index = sets.FindIndex(set => set.Name == name);
            if (index < 0) continue;
            var set = sets[index];
            if (set.ParticleSystem is not null || set.Events != 0 || set.Topology is not null || set.Curve is not null || set.CurveSlot is not null || set.Skinned)
                throw new InvalidDataException($"Point Set '{name}': Constrain Points works on a Procedural Model, Engine Mesh, External Points, shared points or frozen points. Particles use the Constraint Solver in their Update; splines, Skeletal Meshes and Topology Points cannot be constrained yet.");
            sets[index] = set with { Constraint = PointSetConstraintCompilation.Resolve(PointSetConstraintCompilation.Read(card, shapes, name), sets, index, columns) };
        }
        // #193: Topology Points of a constrained set's ◆ end their lines at broken links; the Constraint's own link sets do not.
        for (var index = 0; index < sets.Count; index++)
            if (sets[index] is { TopologyRoute: { } torn, Topology: { } joined })
                sets[index] = sets[index] with
                {
                    TopologyRoute = torn with
                    {
                        Tear = sets[index].TopologyBranch >= 0 ? 0 : torn.PointSet < 0 ? torn.Tear : sets[torn.PointSet].Constraint?.Tears(joined) == true ? 1u : 0u
                    }
                };
        // #193 Broken links: the Constraint they come from (a set's card is known only now).
        for (var index = 0; index < sets.Count; index++)
            if (sets[index].Events == BrokenEvents) sets[index] = BrokenLinks(root, sets, index);
        ReadModels(sets, reading);
        // #140: GPU sources are read back only when something on the CPU reads them.
        for (var index = 0; index < sets.Count; index++)
        {
            sets[index] = sets[index] with { CpuRead = LiberaFx.Services.Gpu.GpuPointSetSources.CpuReads(root, sets, index) };
            if (sets[index] is { Spray: not null, CpuRead: true } spray)
                throw new InvalidDataException($"Point Set '{spray.Name}' holds the {spray.Spray.What} of '{spray.ParticleSystem}': only GPU particles can read it. A CPU particle, a World Field tag, a topology or a CPU Emission reads it now.");
        }
        return new PointSetTable(sets) { Columns = columns };

        // A Point Attributes card may write a column that its source brings: one type, and the card's value stays.
        void Declare(IEnumerable<PointAttributeColumns.Column> declared)
        {
            foreach (var column in declared)
                if (columns.FirstOrDefault(item => item.Name == column.Name) is not { } known) columns.Add(column);
                else if (known.Width != column.Width)
                    throw new InvalidDataException($"Attribute '{column.Name}' is {known.Type} on one Point Set and {column.Type} on another. Give it one type.");
        }

        BakedPoints Declared(BakedPoints baked)
        {
            Declare(baked.Columns);
            return baked;
        }
    }

    // #192: the sets that the Procedural Model of a set reads: known when all of them are. A circle has no first one.
    private static void ReadModels(List<PointSetDefinition> sets, List<(int Set, GraphNodeSnapshot Model)> reading)
    {
        if (reading.Count == 0) return;
        var table = new PointSetTable(sets);
        foreach (var (index, model) in reading)
            sets[index] = sets[index] with { ModelReads = GeometryPointSetBinding.ReadBySource(model, table) };
        var open = reading.Select(item => item.Set).ToList();
        while (open.Count > 0)
        {
            var ready = open.Where(index => !sets[index].ModelReads.Any(open.Contains)).ToArray();
            if (ready.Length > 0) { open.RemoveAll(ready.Contains); continue; }
            // Every one that is left reads another one that is left: follow them until one comes again.
            var path = new List<int>();
            for (var at = open[0]; !path.Contains(at); at = sets[at].ModelReads.First(open.Contains)) path.Add(at);
            var (first, other) = (sets[path[^1]].ModelReads.First(open.Contains), path[^1]);
            throw new InvalidDataException(first == other
                ? $"Point Set '{sets[first].Name}': its Procedural Model reads '{sets[first].Name}' itself."
                : $"The Point Sets '{sets[first].Name}' and '{sets[other].Name}' are in a circle: each needs the other one first.");
        }
    }

    /// <summary>Whether an effect reads points that the game or other effects hand over (its own graph; not that of effects
    /// placed in it). They are places in the game's world and count from the origin of the effect the game plays.</summary>
    internal static bool ReadsGivenPoints(GraphSnapshot root) =>
        GraphLayers.Find(root, GraphLayer.Attribute)?.ChildGraph is { } graph && graph.Nodes.Any(node => node.Kind.Value == ExternalPointsKind && EffectiveValue(node, "source").GetString() != "library");

    // #201: External Points set to read a shared name.
    public static bool IsShared(GraphNodeSnapshot node) => (EffectiveValue(node, "source").GetString() ?? "slot") == "shared";

    // #165: External Points set to read bones and sockets of the character the effect is placed on.
    public static bool IsBones(GraphNodeSnapshot node) => EffectiveValue(node, "source").GetString() == "bones";
    public const string GroupAttribute = "Group", RotationAttribute = "Rotation", VelocityAttribute = "Velocity";
    public const string AbsoluteRotationParameter = "absoluteRotation";
    public const int MaxBoneListBytes = 4096; // Core bone_points::kLbMaxListBytes

    private static BonePointRead BoneRead(GraphNodeSnapshot model, string name, List<PointAttributeColumns.Column> columns, IReadOnlySet<string> reads)
    {
        var list = Parameter(model, "bones").Trim();
        if (list.Contains('\0')) throw new InvalidDataException($"Point Set '{name}': the list of bones has a character that is no text.");
        if (System.Text.Encoding.UTF8.GetByteCount(list) > MaxBoneListBytes)
            throw new InvalidDataException($"Point Set '{name}': the list of bones is longer than {MaxBoneListBytes} bytes.");
        int Column(string attribute, int width = 1)
        {
            var index = columns.FindIndex(item => item.Name == attribute);
            if (index >= 0 && columns[index].Width != width)
                throw new InvalidDataException($"Point Set '{name}': bones give the attribute '{attribute}' as a {PointAttributeColumns.Types[width - 1]}, and another Point Set makes it a {columns[index].Type}. Rename that one.");
            if (index >= 0) return index;
            columns.Add(new PointAttributeColumns.Column(attribute, width));
            return columns.Count - 1;
        }
        int? Read(string attribute, int width) => reads.Contains(attribute) ? Column(attribute, width) : null;
        return new BonePointRead(list, Column(SharedPointNames.AliveAttribute), Column(GroupAttribute), Read(RotationAttribute, 4), Read(VelocityAttribute, 3),
            EffectiveValue(model, AbsoluteRotationParameter).ValueKind == System.Text.Json.JsonValueKind.True);
    }

    // The registry entry an External Points card means: its id, then the name it last saw (a recreated list).
    public static SharedPointName? SharedEntry(GraphNodeSnapshot node) =>
        SharedPointNames.Resolve(Guid.TryParse(Parameter(node, "shared"), out var id) ? id : Guid.Empty, Parameter(node, "sharedName").Trim());

    // #201: resolves the card's shared name and gives each attribute (and Alive) a user column of the scope.
    private static SharedPointRead SharedRead(GraphNodeSnapshot model, string name, List<PointAttributeColumns.Column> columns)
    {
        var seen = Parameter(model, "sharedName").Trim();
        var entry = SharedEntry(model) ?? throw new InvalidDataException(Parameter(model, "shared").Length == 0 && seen.Length == 0
            ? $"Point Set '{name}': choose the shared name its External Points reads."
            : $"Point Set '{name}': shared name '{(seen.Length > 0 ? seen : Parameter(model, "shared"))}' is not registered in this project. Register it, or choose another.");
        var read = new List<(string, int, int)>();
        int Conversion(SharedPointAttribute item)
        {
            try { return SharedPointConversions.Code(item); }
            catch (InvalidDataException ex) { throw new InvalidDataException($"Point Set '{name}': shared name '{entry.Name}': {ex.Message}"); }
        }
        foreach (var (column, conversion) in entry.Attributes
                     .Select(item => (new PointAttributeColumns.Column(item.Name, item.Width), Conversion(item)))
                     .Append((new PointAttributeColumns.Column(SharedPointNames.AliveAttribute, 1), 0)))
        {
            if (column.Name == SharedPointConversions.Normal)
            {
                read.Add((column.Name, 0, conversion));
                continue;
            }
            var index = columns.FindIndex(item => item.Name == column.Name);
            if (index >= 0 && columns[index].Width != column.Width)
                throw new InvalidDataException($"Attribute '{column.Name}' is {columns[index].Type} here and {column.Type} on shared name '{entry.Name}'. Give it one type.");
            if (index < 0)
            {
                index = columns.Count;
                columns.Add(column);
            }
            read.Add((column.Name, index, conversion));
        }
        return new SharedPointRead(entry.Id, entry.Name, SharedPointNames.Expand(entry), read);
    }

    // A Point Set Output's Point Set name ("Mesh" when unset).
    public static string OutputName(GraphNodeSnapshot node) => Text(node).Trim();

    private static string Text(GraphNodeSnapshot node) =>
        node.Parameters?.FirstOrDefault(parameter => parameter.Id == "name")?.Value is { ValueKind: System.Text.Json.JsonValueKind.String } value
            ? value.GetString() ?? "" : "Mesh";

    private static float Number(GraphNodeSnapshot node, string id, float fallback) =>
        node.Parameters?.FirstOrDefault(parameter => parameter.Id == id)?.Value is { ValueKind: System.Text.Json.JsonValueKind.Number } value
            ? value.GetSingle() : fallback;

    // A parameter's value, or the node definition's default when the snapshot does not carry it.
    internal static System.Text.Json.JsonElement EffectiveValue(GraphNodeSnapshot node, string id) => Effective(node, id);
    private static System.Text.Json.JsonElement Effective(GraphNodeSnapshot node, string id) =>
        node.Parameters?.FirstOrDefault(parameter => parameter.Id == id)?.Value
        ?? GraphNodeDefinition.Find(node.Kind)?.Parameters.FirstOrDefault(parameter => parameter.Id == id)?.DefaultValue
        ?? default;

    private static string Parameter(GraphNodeSnapshot node, string id) =>
        node.Parameters?.FirstOrDefault(parameter => parameter.Id == id)?.Value is { ValueKind: System.Text.Json.JsonValueKind.String } value
            ? value.GetString() ?? "" : "";

    // #193: Event Points of broken links (Core kLbEventBroken) and the Float attributes its points carry.
    public const byte BrokenEvents = 4;
    // #399 the water of a Fluid 3D is the source, not particles.
    public const byte SprayEvents = 8;
    public const string SprayEventsValue = "spray", FoamEventsValue = "foam";
    /// <summary>Whether the value of Events names what a water makes: its spray or its foam.</summary>
    public static bool OfWater(string? events) => events is SprayEventsValue or FoamEventsValue;
    public const string BrokenEventsValue = "broken", PointAColumn = "PointA", PointBColumn = "PointB";

    /// <summary>Whether the runtime needs to know where this effect's Point Sets stand: a tagged one is a source of Fields,
    /// a Derived Field follows one, and a Constrain Points card reads a Field there (<see cref="PublishesToWorldField"/>,
    /// <see cref="ReadsField"/>, before the table exists). An effect placed in it has Point Sets of its own.</summary>
    internal static bool StandsInWorld(GraphSnapshot root) =>
        GraphLayers.Find(root, GraphLayer.Attribute)?.ChildGraph is { } graph &&
            (graph.Nodes.Any(node => GraphLayers.ReadTags(node).Count > 0) || PointSetConstraintCompilation.FieldReads(graph).Any()) ||
        WorldFieldTable.DerivedNumbers(EffectNodeSchema.WithoutCopies(root)).Count > 0;

    /// <summary>#398: whether a Spawnable Group's CPU world may need the effect's Point Sets, before any lowering: a node reads
    /// one, or draws a topology, which may stand on one. The groups in it are scopes of their own.</summary>
    internal static bool MayRead(GraphSnapshot group) => Services.Gpu.GpuPointSetBinding.Reads(group) || GeometryPointSetBinding.ReadsPointSets(group) || Reads(group);
    private static bool Reads(GraphSnapshot graph) => graph.Nodes.Any(node => node.Kind != GraphNodeKind.SpawnableGroup &&
        (GraphLayers.ContainsPointSets(new([node], [])) || TopologyLayer.Text(node, TopologyLayer.DrawParameter).Length > 0 ||
            node.ChildGraph is { } child && Reads(child)));

    /// <summary>The Point Sets of a scope that have Constrain Points: Event Points can hold their broken links.</summary>
    public static IReadOnlyList<string> ConstrainedNames(GraphSnapshot root) =>
        GraphLayers.Find(root, GraphLayer.Attribute)?.ChildGraph is { } graph
            ? graph.Nodes.Where(node => node.Kind.Value == OutputKind && HasConstrain(graph, node.Id)).Select(OutputName)
                .Where(name => name.Length > 0).Distinct(StringComparer.Ordinal).ToArray()
            : [];

    private static bool HasConstrain(GraphSnapshot graph, Guid output)
    {
        try { return Constrain(graph, output) is not null; }
        catch (InvalidDataException) { return false; } // compiling reports why the chain is invalid
    }

    private static PointSetDefinition BrokenLinks(GraphSnapshot root, List<PointSetDefinition> sets, int index)
    {
        var set = sets[index];
        var source = set.BrokenSource;
        var systems = WorldFieldTable.ScopeParticleSystems(root).Where(node => node.Name == source).Take(2).ToArray();
        var of = sets.FindIndex(item => item.Name == source);
        if (systems.Length != 0 && of >= 0)
            throw new InvalidDataException($"Point Set '{set.Name}' reads the broken links of '{source}', which names both a particle system and a Point Set. Rename one of them.");
        if (of >= 0)
        {
            var constraint = sets[of].Constraint
                ?? throw new InvalidDataException($"Point Set '{set.Name}' reads the broken links of Point Set '{source}', which has no Constraint. Put Constrain Points between its source and its Point Set Output.");
            if (constraint.BreakStretch == 0)
                throw new InvalidDataException($"Point Set '{set.Name}' reads the broken links of Point Set '{source}', but its Constrain Points never breaks a link. Set Break Stretch above 1.");
            return set with { BrokenOf = of };
        }
        if (systems.Length == 0 && Services.Gpu.GpuPointSetSources.GroupWith(root, scope => WorldFieldTable.ScopeParticleSystems(scope).Any(node => node.Name == source)) is { } group)
            throw new InvalidDataException($"Point Set '{set.Name}' reads the broken links of '{source}', which is inside the Spawnable Group '{group}'. Broken links are read only from a system outside of the groups. Move '{source}' and the particles that read '{set.Name}' out of the group.");
        if (systems.Length == 0)
            throw new InvalidDataException($"Point Set '{set.Name}' reads the broken links of '{source}', which is not a particle system or a Point Set of this effect.");
        if (systems.Length > 1) throw new InvalidDataException($"Point Set '{set.Name}': more than one particle system is named '{source}'. Rename one.");
        var solvers = ParticleConnect.Constraints(systems[0]).Select(ParticleConnect.Solver).OfType<GraphNodeSnapshot>().ToArray();
        if (solvers.Length == 0)
            throw new InvalidDataException($"Point Set '{set.Name}' reads the broken links of '{source}', which has no Constraint. Add a Constraint to its Connect.");
        if (!solvers.Any(CpuParticleCompilation.Breaks))
            throw new InvalidDataException($"Point Set '{set.Name}' reads the broken links of '{source}', but its Constraints never break a link. Set Break Stretch above 1.");
        return set with { ParticleSystem = source };
    }

    private static string? EventName(GraphNodeSnapshot node, byte events) => (events & 2) != 0 &&
        EffectiveValue(node, EventNames.Parameter) is { ValueKind: System.Text.Json.JsonValueKind.String } name && name.GetString()!.Trim() is { Length: > 0 } text ? text : null;

    /// <summary>#347: Particle Points, and Event Points of particles: their points have the particles' Velocity. Broken links have none, and spray and foam have their speed in UV1.</summary>
    public static bool HasVelocity(GraphNodeSnapshot node) => node.Kind.Value == ParticlesKind ||
        node.Kind.Value == EventsKind && EffectiveValue(node, "events").GetString() is not (BrokenEventsValue or SprayEventsValue or FoamEventsValue);

    // #152 Event Points: the Events choice as the runtime's kind mask (1 deaths, 2 Emit Event; 4 broken links).
    public static byte EventKinds(GraphNodeSnapshot node, string name) => (EffectiveValue(node, "events").GetString() ?? "death") switch
    {
        "death" => 1,
        "emitted" => 2,
        "all" => 3,
        BrokenEventsValue => BrokenEvents,
        SprayEventsValue or FoamEventsValue => SprayEvents,
        var other => throw new InvalidDataException($"Point Set '{name}': unknown Events '{other}'.")
    };
}
