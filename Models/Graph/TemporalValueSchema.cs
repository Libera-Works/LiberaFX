using System.Text.Json;

namespace LiberaFx.Models.Graph;

/// <summary>Typed, instance-owned snapshots of the previous completed simulation update.</summary>
public static class TemporalValueSchema
{
    public const int ProjectFormatVersion = 29;
    public const string TypeParameter = "enum:6de117f0-f386-4cc6-a43d-920000000005";
    public static readonly string[] Types = ["Float", "FloatX2", "FloatX3", "FloatX4", "Matrix"];
    public static bool IsPrevious(GraphNodeKind kind) => kind.Value == "PreviousValue";
    public static bool IsContext(GraphNodeKind kind) => kind.Value == "EmitterContext";
    public static bool IsRuntime(GraphNodeKind kind) => kind.Value.StartsWith("TemporalPrevious", StringComparison.Ordinal);
    public static bool IsValid(GraphNodeKind kind) => kind.Value == "TemporalPreviousValid";
    public static bool Contains(GraphSnapshot graph) => graph.Nodes.Any(n => IsPrevious(n.Kind) || IsContext(n.Kind) ||
        n.ChildGraph is { } child && Contains(child));
    public static void ValidateContext(GraphSnapshot graph, bool inEmission = false)
    {
        foreach (var node in graph.Nodes)
        {
            if (IsContext(node.Kind) && !inEmission)
                throw new InvalidDataException("Emitter Context belongs inside a CPU or GPU Emission graph.");
            if (IsPrevious(node.Kind)) _ = Type(node.Parameters);
            if (node.ChildGraph is { } child)
                ValidateContext(child, ParticleEmission.IsStage(node.Kind) || inEmission && node.Kind == GraphNodeKind.GraphGroup);
        }
    }
    public static string Type(IReadOnlyList<NodeParameterSnapshot>? parameters)
    {
        var parameter = parameters?.SingleOrDefault(p => p.Id == "valueType");
        var type = parameter is null ? "Float" : parameter.Type == TypeParameter && parameter.Value.ValueKind == JsonValueKind.Number && parameter.Value.TryGetInt32(out var index) &&
            index >= 0 && index < Types.Length ? Types[index] : null;
        return type is not null && Types.Contains(type) ? type : throw new InvalidDataException("Previous Value requires Float, Vector2, Vector3, Vector4 or Matrix.");
    }

    public static GraphNodeDefinition Effective(GraphNodeDefinition definition, IReadOnlyList<NodeParameterSnapshot>? parameters)
    {
        if (!IsPrevious(definition.Kind)) return definition;
        var type = Type(parameters);
        return definition with
        {
            InputPorts = [new("value", "Value", type, GraphPortCategory.Parameter), new("reset", "Reset", "Signal", GraphPortCategory.Signal)],
            OutputPorts = [new("value", "Previous", type, GraphPortCategory.Parameter), new("current", "Current snapshot", type, GraphPortCategory.Parameter),
                new("hasPrevious", "Has previous", "Bool", GraphPortCategory.Parameter)]
        };
    }

    public static GraphSnapshot Lower(GraphSnapshot graph)
    {
        var nodes = new List<GraphNodeSnapshot>();
        var edges = new List<GraphConnectionSnapshot>();
        var inputs = new Dictionary<Guid, Guid>();
        var resets = new Dictionary<Guid, Guid>();
        var outputs = new Dictionary<(Guid, string), GraphRuntimeOutput>();
        foreach (var original in graph.Nodes)
        {
            var node = original.ChildGraph is { } nested ? original with { ChildGraph = Lower(nested) } : original;
            if (!IsPrevious(node.Kind)) { nodes.Add(node); continue; }
            var type = Type(node.Parameters);
            Guid Id(string role) => ParticleEmission.DerivedId(node.Id, "history:" + role);
            GraphNodeSnapshot Node(string name, Guid id) => ParticleEmission.Node(name, id, node.X, node.Y);
            var valid = Node("TemporalPreviousValid", Id("valid"));
            nodes.Add(valid);
            outputs[(node.Id, "hasPrevious")] = new(valid.Id, "value");
            var resetTargets = new List<Guid> { valid.Id };
            GraphNodeSnapshot Runtime(string runtimeType, Guid id, int mode)
            {
                var runtime = Node(runtimeType, id) with { Parameters = [new("mode", "int", JsonSerializer.SerializeToElement(mode))] };
                nodes.Add(runtime); resetTargets.Add(id); return runtime;
            }
            var currentId = Id("current");
            if (type == "Matrix")
            {
                var split = Node("MatrixBreak", Id("input"));
                var previous = Node("MatrixCompose", node.Id);
                var current = Node("MatrixCompose", currentId);
                nodes.AddRange([split, previous, current]); inputs[node.Id] = split.Id;
                for (var row = 0; row < 4; ++row)
                {
                    var before = Runtime("TemporalPreviousVector4", Id("previous-row" + row), 0);
                    var now = Runtime("TemporalPreviousVector4", Id("current-row" + row), 1);
                    edges.AddRange([new(split.Id, before.Id, "value", "row" + row), new(split.Id, now.Id, "value", "row" + row),
                        new(before.Id, previous.Id, "row" + row, "value"), new(now.Id, current.Id, "row" + row, "value")]);
                }
            }
            else
            {
                var name = type == "Float" ? "TemporalPreviousFloat" : "TemporalPreviousVector" + type[^1];
                var previous = Runtime(name, node.Id, 0);
                var current = Runtime(name, currentId, 1);
                inputs[node.Id] = previous.Id;
                foreach (var input in graph.Connections.Where(e => e.TargetNodeId == node.Id && e.TargetPortId == "value"))
                    edges.Add(input with { TargetNodeId = current.Id });
            }
            outputs[(node.Id, "value")] = new(node.Id, "value");
            outputs[(node.Id, "current")] = new(currentId, "value");
            if (graph.Connections.Any(e => e.TargetNodeId == node.Id && e.TargetPortId == "reset"))
            {
                var reset = Node("Signal", Id("reset")); nodes.Add(reset); resets[node.Id] = reset.Id;
                Fanout(nodes, edges, reset.Id, null, resetTargets.Select(id => new GraphConnectionSnapshot(reset.Id, id, "reset")).ToArray());
            }
        }
        foreach (var edge in graph.Connections)
        {
            var updated = edge;
            if (inputs.TryGetValue(edge.TargetNodeId, out var input))
            {
                if (edge.TargetPortId == "reset") updated = edge with { TargetNodeId = resets[edge.TargetNodeId], TargetPortId = null };
                else updated = edge with { TargetNodeId = input, TargetPortId = graph.Nodes.Single(n => n.Id == edge.TargetNodeId).Parameters is { } p && Type(p) == "Matrix" ? "matrix" : "value" };
            }
            edges.Add(updated);
        }
        return graph with { Nodes = nodes, Connections = edges.Select(e =>
            outputs.TryGetValue((e.SourceNodeId, e.SourcePortId ?? "value"), out var source)
                ? e with { SourceNodeId = source.NodeId, SourcePortId = source.PortId } : e).ToArray() };
    }

    internal static void Fanout(List<GraphNodeSnapshot> nodes, List<GraphConnectionSnapshot> edges, Guid sourceId,
        string? sourcePort, IReadOnlyList<GraphConnectionSnapshot> destinations)
    {
        for (var i = 0; i < destinations.Count - 1; ++i)
        {
            var sequence = ParticleEmission.Node("Sequence", ParticleEmission.DerivedId(sourceId, "history-fanout:" + i), 0, 0);
            nodes.Add(sequence); edges.Add(new(sourceId, sequence.Id, "signal", sourcePort));
            edges.Add(destinations[i] with { SourceNodeId = sequence.Id, SourcePortId = "then_0" });
            sourceId = sequence.Id; sourcePort = "then_1";
        }
        if (destinations.Count != 0) edges.Add(destinations[^1] with { SourceNodeId = sourceId, SourcePortId = sourcePort });
    }
}
