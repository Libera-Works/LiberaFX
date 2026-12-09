using LiberaFx.Models.Graph;

namespace LiberaFx.Services.Compilation;

// The Attribute Graph's Point Sets (docs/design/point-sets-attributes.md), by name. Each
// is a source definition the runtime evaluates into a Point Set: a Procedural Model (its PFX1
// definition) or the live particles of a CPU particle system of the same scope (by name).
// Tags (node tags on its Point Set Output) publish its points into the World Field like a tagged particle system.
public sealed record PointSetDefinition(string Name, byte[] ProceduralModel, string? ParticleSystem = null)
{
    public IReadOnlyList<string> Tags { get; init; } = [];
    // Topology Points: the topology's name and its rule over particles, a Field or another Point Set.
    public string? Topology { get; init; }
    public TopologyLayer.ParticleRoute? TopologyRoute { get; init; }
    // Engine Mesh: the engine asset identity the host supplies the mesh for.
    public string? EngineMesh { get; init; }
    // #103 phase 5: the engine mesh is a skeletal mesh; the engine supplies its skin and each pose.
    public bool Skinned { get; init; }
    // Point Set Weight between the source and the output: picks favour heavy points.
    public PointSetWeighting? Weighting { get; init; }
    // #105 Procedural Spline: a curve whose points are its knots and primitives its segments.
    public ProceduralCurve? Curve { get; init; }
}

// An attribute lane (Position, Normal, Tangent, UV0, UV1, Color; x..w) mapped to weight 0 at Low and 1 at High.
// Attribute 6 (bone groups, Skeletal Mesh only): the summed skin weight on the named bones ("Name*" = prefix).
public sealed record PointSetWeighting(int Attribute, int Lane, float Low, float High)
{
    public const int BonesAttribute = 6;
    public IReadOnlyList<string> Bones { get; init; } = [];
}

public sealed record PointSetTable(IReadOnlyList<PointSetDefinition> Sets)
{
    public static PointSetTable Empty { get; } = new([]);
    public const string OutputKind = "PointSetOutput";
    public const string ParticlesKind = "PointSetParticles";
    public const string TopologyKind = "PointSetTopology";
    public const string EngineMeshKind = "PointSetEngineMesh";
    public const string SkeletalMeshKind = "PointSetSkeletalMesh";
    public const string WeightKind = "PointSetWeight";
    public const string ProceduralSplineKind = "PointSetProceduralSpline";
    private static readonly string[] WeightAttributes = ["Position", "Normal", "Tangent", "UV0", "UV1", "Color"];
    private static readonly int[] WeightWidths = [3, 3, 4, 2, 2, 4];

    // The node feeding a Point Set Output (through any Point Set Weight) and the weighting, or null when unwired.
    public static (GraphNodeSnapshot Source, PointSetWeighting? Weighting)? Source(GraphSnapshot graph, Guid outputId)
    {
        var edge = graph.Connections.FirstOrDefault(item => item.TargetNodeId == outputId && item.TargetPortId == "model");
        PointSetWeighting? weighting = null;
        for (var hops = 0; edge is not null && hops < 64; hops++)
        {
            var node = graph.Nodes.FirstOrDefault(item => item.Id == edge.SourceNodeId);
            if (node is null) return null;
            if (node.Kind.Value != WeightKind) return (node, weighting);
            if (weighting is not null)
                throw new InvalidDataException($"'{node.Name}': a Point Set has one Point Set Weight; remove the extra one.");
            weighting = Weighting(node);
            edge = graph.Connections.FirstOrDefault(item => item.TargetNodeId == node.Id && item.TargetPortId == "value");
            if (edge is null) throw new InvalidDataException($"'{node.Name}' has no source: connect a Procedural Model, Engine Mesh, Particle Points or Topology Points.");
        }
        return null;
    }

    private static PointSetWeighting Weighting(GraphNodeSnapshot node)
    {
        var low = Number(node, "low", 0);
        var high = Number(node, "high", 1);
        if (!float.IsFinite(low) || !float.IsFinite(high) || high < low)
            throw new InvalidDataException($"'{node.Name}': High must be at least Low.");
        if (Parameter(node, "attribute") == "Bones")
        {
            var bones = Parameter(node, "bones").Split(',', StringSplitOptions.RemoveEmptyEntries | StringSplitOptions.TrimEntries)
                .Distinct(StringComparer.Ordinal).ToArray();
            if (bones.Length == 0) throw new InvalidDataException($"'{node.Name}': name the bones, for example Hand_L*.");
            if (bones.Length > 256 || bones.Any(bone => System.Text.Encoding.UTF8.GetByteCount(bone) > 256 || bone == "*"))
                throw new InvalidDataException($"'{node.Name}': use at most 256 bone names of up to 256 bytes (a lone * is not a name).");
            return new PointSetWeighting(PointSetWeighting.BonesAttribute, 0, low, high) { Bones = bones };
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
    public int IndexOf(string name)
    {
        for (var index = 0; index < Sets.Count; index++) if (Sets[index].Name == name) return index;
        return -1;
    }

    public static IReadOnlyList<string> Names(GraphSnapshot root) =>
        GraphLayers.Find(root, GraphLayer.Attribute)?.ChildGraph?.Nodes
            .Where(node => node.Kind.Value == OutputKind).Select(node => Text(node).Trim())
            .Where(name => name.Length > 0).Distinct(StringComparer.Ordinal).ToArray() ?? [];

    public static PointSetTable Extract(GraphSnapshot root)
    {
        var derived = WorldFieldTable.DerivedTopologies(root);
        if (GraphLayers.Find(root, GraphLayer.Attribute)?.ChildGraph is not { } graph)
        {
            if (derived.Count == 0) return Empty;
            graph = new GraphSnapshot([], []);
        }
        var incoming = graph.Connections.ToLookup(edge => edge.TargetNodeId);
        var sets = new List<PointSetDefinition>();
        // Derived Fields from a topology read its lines through a hidden Topology Points set with their internal tag.
        foreach (var (hiddenName, hiddenTopology, tag) in derived)
            sets.Add(new PointSetDefinition(hiddenName, []) { Tags = [tag], Topology = hiddenTopology });
        foreach (var output in graph.Nodes.Where(node => node.Kind.Value == OutputKind))
        {
            var name = Text(output).Trim();
            if (name.Length == 0) throw new InvalidDataException("A Point Set Output needs a Point Set name.");
            if (sets.Any(set => set.Name == name))
                throw new InvalidDataException($"Two Point Set Outputs are named '{name}'. Point Set names must be unique.");
            var (model, weighting) = Source(graph, output.Id)
                ?? throw new InvalidDataException($"Point Set '{name}' has no source: connect a Procedural Model, Procedural Spline, Engine Mesh, Skeletal Mesh, Particle Points or Topology Points to its Source input.");
            if (weighting?.Attribute == PointSetWeighting.BonesAttribute && model.Kind.Value != SkeletalMeshKind)
                throw new InvalidDataException($"Point Set '{name}': weighting by bones needs a Skeletal Mesh source.");
            var tags = GraphLayers.ReadTags(output);
            foreach (var tag in tags)
                if (LiberaTag.Error(tag) is { } error) throw new InvalidDataException($"Point Set '{name}': {error}");
            tags = tags.Distinct(StringComparer.Ordinal).OrderBy(tag => tag, StringComparer.Ordinal).ToArray();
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
            if (model.Kind.Value == ParticlesKind)
            {
                var system = Parameter(model, "system").Trim();
                if (system.Length == 0) throw new InvalidDataException($"Point Set '{name}': choose the CPU particle system of its Particle Points.");
                sets.Add(new PointSetDefinition(name, [], system) { Tags = tags, Weighting = weighting });
                continue;
            }
            if (ProceduralResourceSchema.Name(model.Kind) != "ProceduralModel")
                throw new InvalidDataException($"Point Set '{name}' needs a Procedural Model, Engine Mesh, Particle Points or Topology Points as its Source.");
            if (incoming[model.Id].Any())
                throw new InvalidDataException($"Point Set '{name}': connected Procedural Model parameters are not supported yet; set them in its Flow.");
            var definition = GraphNodeDefinition.Find(model.Kind)!;
            sets.Add(new PointSetDefinition(name, Convert.FromBase64String(ProceduralDefinitionWriter.Encode("ProceduralModel",
                ProceduralResourceSchema.ReadEffective(definition, model.Parameters), model, incoming))) { Tags = tags, Weighting = weighting });
        }
        // Topology rules resolve against the whole table: their Source may name another Point Set.
        if (sets.Any(set => set.Topology is not null))
        {
            var table = new PointSetTable(sets);
            for (var index = 0; index < sets.Count; index++)
                if (sets[index].Topology is { } topology)
                {
                    var route = TopologyLayer.PointSetRoute(root, topology, sets[index].Name, table);
                    if (route.PointSet >= 0 && sets[route.PointSet].Topology is not null)
                        throw new InvalidDataException($"Point Set '{sets[index].Name}': topology '{topology}' is built from Topology Points '{sets[route.PointSet].Name}'. Build it from particles, a Field or a mesh Point Set.");
                    sets[index] = sets[index] with { TopologyRoute = route };
                }
        }
        return new PointSetTable(sets);
    }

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
}
