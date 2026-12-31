using System.Text.Json;
using System.Text.Json.Serialization;

namespace LiberaFx.Models.Graph;

[JsonConverter(typeof(JsonStringEnumConverter<ParticleTopologyGraphNodeKind>))]
public enum ParticleTopologyGraphNodeKind
{
    Trail,
    Chain,
    SequentialDiagnostic,
    Spatial,
    ShortestPath,
    NeighborPropagation,
    Merge,
    Filter
}

public sealed record ParticleTopologyFilterSettings(int? FilterRelation, double MaxEdgeLength)
{
    public static readonly ParticleTopologyFilterSettings Default = new(null, 0.0);

    public static void Validate(ParticleTopologyFilterSettings s)
    {
        if (!double.IsFinite(s.MaxEdgeLength) || s.MaxEdgeLength < 0 || s.MaxEdgeLength > 1e15)
            throw new InvalidDataException("Filter topology requires finite nonnegative MaxEdgeLength (0..1e15).");
        if (s.FilterRelation is < 0)
            throw new InvalidDataException("Filter topology relation must be nonnegative.");
    }
}

public sealed record ParticleTopologyGraphNode(
    Guid TopologyId,
    ParticleTopologyGraphNodeKind Kind,
    IReadOnlyList<Guid> ParentTopologyIds,
    double X = 0,
    double Y = 0)
{
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    public string? Name { get; init; }

    public uint Relation { get; init; } = 1;

    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    public ParticleTopologySettings? Settings { get; init; }

    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    public ParticleTopologyFilterSettings? FilterSettings { get; init; }
}

public sealed record ParticleTopologyGraphDiagnostic(
    Guid NodeId,
    IReadOnlyList<Guid> ContainerPath,
    ParticleTopologyBackend Backend,
    ParticleTopologyGraph Graph);

public sealed record ParticleTopologyGraph(int Version, IReadOnlyList<ParticleTopologyGraphNode> Nodes)
{
    public const string ParameterId = "liberafxParticleTopologyGraph";
    public const string ParameterType = "particleTopologyGraph";
    public const int CurrentVersion = 1;
    public const int MaxNodes = 64;

    private static readonly JsonSerializerOptions JsonOptions = new(JsonSerializerDefaults.Web);

    public static ParticleTopologyGraphNodeKind ToGraphKind(ParticleTopologyMode mode) => mode switch
    {
        ParticleTopologyMode.Trail => ParticleTopologyGraphNodeKind.Trail,
        ParticleTopologyMode.Chain => ParticleTopologyGraphNodeKind.Chain,
        ParticleTopologyMode.SequentialDiagnostic => ParticleTopologyGraphNodeKind.SequentialDiagnostic,
        ParticleTopologyMode.Spatial => ParticleTopologyGraphNodeKind.Spatial,
        ParticleTopologyMode.ShortestPath => ParticleTopologyGraphNodeKind.ShortestPath,
        ParticleTopologyMode.NeighborPropagation => ParticleTopologyGraphNodeKind.NeighborPropagation,
        _ => throw new InvalidDataException($"Unsupported particle topology mode '{mode}'.")
    };

    public static ParticleTopologyMode? ToLegacyMode(ParticleTopologyGraphNodeKind kind) => kind switch
    {
        ParticleTopologyGraphNodeKind.Trail => ParticleTopologyMode.Trail,
        ParticleTopologyGraphNodeKind.Chain => ParticleTopologyMode.Chain,
        ParticleTopologyGraphNodeKind.SequentialDiagnostic => ParticleTopologyMode.SequentialDiagnostic,
        ParticleTopologyGraphNodeKind.Spatial => ParticleTopologyMode.Spatial,
        ParticleTopologyGraphNodeKind.ShortestPath => ParticleTopologyMode.ShortestPath,
        ParticleTopologyGraphNodeKind.NeighborPropagation => ParticleTopologyMode.NeighborPropagation,
        _ => null
    };

    public static ParticleTopologySettings ToAuthoredSettings(ParticleTopologyGraphNode node) =>
        node.Settings is { Kind: not ParticleTopologySettingsKind.Draft } existing
            ? existing with { TopologyId = node.TopologyId, TopologyName = node.Name }
            : node.Kind switch
            {
                ParticleTopologyGraphNodeKind.Trail => new ParticleTopologySettings(
                    ParticleTopologySettingsKind.Trail, ParticleTopologyMode.Trail, ParticleRibbonMode.Single, 1.0)
                {
                    TopologyId = node.TopologyId,
                    TopologyName = node.Name,
                    TrailSettings = CpuRibbonTrailSettings.Default
                },
                ParticleTopologyGraphNodeKind.Spatial => new ParticleTopologySettings(
                    ParticleTopologySettingsKind.Spatial, ParticleTopologyMode.Spatial, ParticleRibbonMode.Single, 1.0)
                {
                    TopologyId = node.TopologyId,
                    TopologyName = node.Name
                },
                ParticleTopologyGraphNodeKind.ShortestPath => new ParticleTopologySettings(
                    ParticleTopologySettingsKind.ShortestPath, ParticleTopologyMode.ShortestPath, ParticleRibbonMode.Single, 1.0)
                {
                    TopologyId = node.TopologyId,
                    TopologyName = node.Name
                },
                ParticleTopologyGraphNodeKind.NeighborPropagation => new ParticleTopologySettings(
                    ParticleTopologySettingsKind.NeighborPropagation, ParticleTopologyMode.NeighborPropagation, ParticleRibbonMode.Single, 1.0)
                {
                    TopologyId = node.TopologyId,
                    TopologyName = node.Name
                },
                _ => new ParticleTopologySettings(
                    ParticleTopologySettingsKind.Diagnostic, ParticleTopologyMode.SequentialDiagnostic, ParticleRibbonMode.Single, 1.0)
                {
                    TopologyId = node.TopologyId,
                    TopologyName = node.Name
                }
            };

    public static ParticleTopologyGraph? Read(IReadOnlyList<NodeParameterSnapshot>? parameters)
    {
        NodeParameterSnapshot? parameter = null;
        if (parameters is not null)
        {
            foreach (var item in parameters)
            {
                if (item is null) throw new InvalidDataException("Invalid particle parameters.");
                if (item.Id != ParameterId) continue;
                if (parameter is not null) throw new InvalidDataException("Duplicate particle topology graph parameter.");
                parameter = item;
            }
        }
        if (parameter is null) return null;
        if (parameter.Type != ParameterType) throw new InvalidDataException("Invalid particle topology graph parameter type.");
        return Parse(parameter.Value);
    }

    public static ParticleTopologyGraph? ReadEffective(IReadOnlyList<NodeParameterSnapshot>? parameters)
    {
        if (Read(parameters) is { } graph)
            return graph;
        if (ParticleTopology.Read(parameters) is not { } legacy)
            return null;
        var node = new ParticleTopologyGraphNode(
            legacy.TopologyId,
            ToGraphKind(legacy.Topology),
            Array.Empty<Guid>())
        {
            Name = legacy.TopologyName,
            Settings = legacy
        };
        return new ParticleTopologyGraph(CurrentVersion, [node]);
    }

    public static ParticleTopologyGraph Parse(JsonElement value)
    {
        ParticleTopologyGraph? graph;
        try
        {
            graph = value.ValueKind == JsonValueKind.Object
                ? value.Deserialize<ParticleTopologyGraph>(JsonOptions)
                : null;
        }
        catch (JsonException ex)
        {
            throw new InvalidDataException("Invalid particle topology graph parameter.", ex);
        }
        if (graph is null) throw new InvalidDataException("Invalid particle topology graph parameter.");
        Validate(graph);
        return graph;
    }

    public static JsonElement Write(ParticleTopologyGraph graph)
    {
        Validate(graph);
        return JsonSerializer.SerializeToElement(graph, JsonOptions);
    }

    public static JsonElement Encode(ParticleTopologyGraph? graph) =>
        graph is null ? default : Write(graph);

    public static void Validate(ParticleTopologyGraph graph)
    {
        ArgumentNullException.ThrowIfNull(graph);
        if (graph.Version != CurrentVersion)
            throw new InvalidDataException($"Unsupported particle topology graph version {graph.Version}.");
        if (graph.Nodes is null || graph.Nodes.Count is < 1 or > MaxNodes)
            throw new InvalidDataException($"Particle topology graph requires 1..{MaxNodes} nodes.");

        var byId = new Dictionary<Guid, int>(graph.Nodes.Count);
        for (var i = 0; i < graph.Nodes.Count; i++)
        {
            var node = graph.Nodes[i] ?? throw new InvalidDataException("Invalid topology graph node.");
            if (node.TopologyId == Guid.Empty)
                throw new InvalidDataException("Every topology graph node requires a non-empty TopologyId.");
            if (!byId.TryAdd(node.TopologyId, i))
                throw new InvalidDataException($"Duplicate TopologyId '{node.TopologyId:D}' in topology graph.");
            if (!double.IsFinite(node.X) || !double.IsFinite(node.Y))
                throw new InvalidDataException("Topology Graph node coordinates must be finite.");
            if (node.ParentTopologyIds is null)
                throw new InvalidDataException("Topology Graph node ParentTopologyIds cannot be null.");
            if (node.FilterSettings is { } filter)
                ParticleTopologyFilterSettings.Validate(filter);
        }

        var inDegree = new int[graph.Nodes.Count];
        var dependents = Enumerable.Range(0, graph.Nodes.Count).Select(_ => new List<int>()).ToArray();
        for (var i = 0; i < graph.Nodes.Count; i++)
        {
            var node = graph.Nodes[i];
            var seenParents = new HashSet<Guid>();
            foreach (var parentId in node.ParentTopologyIds)
            {
                if (parentId == node.TopologyId)
                    throw new InvalidDataException($"Topology node '{node.TopologyId:D}' cannot depend on itself.");
                if (!byId.TryGetValue(parentId, out var parentIndex))
                    throw new InvalidDataException($"Topology node '{node.TopologyId:D}' references missing parent '{parentId:D}'.");
                if (!seenParents.Add(parentId))
                    throw new InvalidDataException($"Topology node '{node.TopologyId:D}' lists duplicate parent '{parentId:D}'.");
                inDegree[i]++;
                dependents[parentIndex].Add(i);
            }

            switch (node.Kind)
            {
                case ParticleTopologyGraphNodeKind.Chain:
                case ParticleTopologyGraphNodeKind.Trail:
                case ParticleTopologyGraphNodeKind.SequentialDiagnostic:
                case ParticleTopologyGraphNodeKind.Spatial:
                case ParticleTopologyGraphNodeKind.Merge:
                case ParticleTopologyGraphNodeKind.Filter:
                case ParticleTopologyGraphNodeKind.ShortestPath:
                case ParticleTopologyGraphNodeKind.NeighborPropagation:
                    break;
                default:
                    throw new InvalidDataException($"Unsupported topology node kind '{node.Kind}'.");
            }
        }

        _ = ScheduleIndices(graph.Nodes.Count, inDegree, dependents);
    }

    public static IReadOnlyList<ParticleTopologyGraphNode> Schedule(ParticleTopologyGraph graph)
    {
        Validate(graph);
        var byId = graph.Nodes
            .Select((node, index) => (node.TopologyId, index))
            .ToDictionary(item => item.TopologyId, item => item.index);
        var inDegree = new int[graph.Nodes.Count];
        var dependents = Enumerable.Range(0, graph.Nodes.Count).Select(_ => new List<int>()).ToArray();
        for (var i = 0; i < graph.Nodes.Count; i++)
        {
            foreach (var parentId in graph.Nodes[i].ParentTopologyIds)
            {
                inDegree[i]++;
                dependents[byId[parentId]].Add(i);
            }
        }
        var order = ScheduleIndices(graph.Nodes.Count, inDegree, dependents);
        return order.Select(idx => graph.Nodes[idx]).ToArray();
    }

    private static int[] ScheduleIndices(int count, int[] inDegree, List<int>[] dependents)
    {
        var order = new int[count];
        var emitted = new bool[count];
        for (var step = 0; step < count; step++)
        {
            var next = -1;
            for (var i = 0; i < count; i++)
            {
                if (!emitted[i] && inDegree[i] == 0)
                {
                    next = i;
                    break;
                }
            }
            if (next < 0)
                throw new InvalidDataException("Particle topology graph contains a cycle.");
            emitted[next] = true;
            order[step] = next;
            foreach (var child in dependents[next])
                inDegree[child]--;
        }
        return order;
    }

    public static IReadOnlyList<ParticleTopologyGraphDiagnostic> DescribeGraphs(GraphSnapshot graph)
    {
        var list = new List<ParticleTopologyGraphDiagnostic>();
        var path = new List<Guid>();
        Visit(graph, 0);
        return list.AsReadOnly();

        void Visit(GraphSnapshot current, int depth)
        {
            if (current is null || current.Nodes is null || depth > 12)
                throw new InvalidDataException("Invalid particle topology graph hierarchy.");
            foreach (var node in current.Nodes)
            {
                if (node is null) throw new InvalidDataException("Invalid particle topology graph node.");
                if (ParticleTopology.IsContainer(node.Kind) && ReadEffective(node.Parameters) is { } topologyGraph)
                {
                    var backend = Services.Gpu.GpuParticleEditorService.IsGpu(node.Kind) || RunsOnSetting.IsOnGpu(node)
                        ? ParticleTopologyBackend.GPU
                        : ParticleTopologyBackend.CPU;
                    list.Add(new(node.Id, path.ToArray(), backend, topologyGraph));
                }
                if (node.ChildGraph is not { } child) continue;
                path.Add(node.Id);
                Visit(child, depth + 1);
                path.RemoveAt(path.Count - 1);
            }
        }
    }
}
