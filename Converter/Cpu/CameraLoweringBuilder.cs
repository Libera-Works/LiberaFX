using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using LiberaFx.Models.Graph;

namespace LiberaFx.Converter.Cpu;

/// <summary>
/// Adds lowered nodes beside one authored node for the camera lowerings (#128, docs/design/camera-views.md): ids
/// derive from a namespace, the authored node and a role, so a compile is deterministic and a second pass reuses them.
/// </summary>
internal sealed class CameraLoweringBuilder(string space, GraphNodeSnapshot near, List<GraphNodeSnapshot> nodes,
    List<GraphConnectionSnapshot> edges)
{
    internal readonly record struct Source(Guid Node, string? Port);

    public Guid Id(string role) =>
        new(SHA256.HashData(Encoding.UTF8.GetBytes($"LiberaFx.{space}.v1:{near.Id:D}:{role}")).AsSpan(0, 16), true);

    private static GraphNodeDefinition Definition(string kind) =>
        GraphNodeDefinition.All.FirstOrDefault(item => item.Kind.Value == kind) ??
        GraphNodeDefinition.All.FirstOrDefault(item => item.Namespace == "LiberaFx" && item.TypeName == kind) ??
        throw new InvalidOperationException($"Missing node definition {kind}.");

    public Guid Node(string kind, string role, params (string Id, string Type, object Value)[] parameters) =>
        Named(kind, role, null, parameters);

    public Guid Named(string kind, string role, string? name, params (string Id, string Type, object Value)[] parameters)
    {
        var id = Id(role);
        if (nodes.Any(node => node.Id == id)) return id;
        var definition = Definition(kind);
        nodes.Add(new GraphNodeSnapshot(id, definition.Kind, name ?? definition.Name, near.X, near.Y, definition.PortType,
            definition.PortCategory, Parameters: parameters.Length == 0 ? null : parameters.Select(parameter =>
                new NodeParameterSnapshot(parameter.Id, parameter.Type, JsonSerializer.SerializeToElement(parameter.Value))).ToArray()));
        return id;
    }

    public static string? OutputPort(string kind) => Definition(kind).OutputPorts?.FirstOrDefault()?.Id;

    public void Wire(Source source, Guid target, string? port) => edges.Add(new(source.Node, target, port, source.Port));

    public Source Op(string kind, string role, params (string Port, Source Value)[] inputs) => Wired(Node(kind, role), kind, inputs);

    /// <summary>The output of a node of this builder, whose wires are made once.</summary>
    public Source Wired(Guid id, string kind, params (string Port, Source Value)[] inputs)
    {
        if (!edges.Any(edge => edge.TargetNodeId == id))
            foreach (var (port, value) in inputs) Wire(value, id, port);
        return new(id, OutputPort(kind));
    }

    public Source Float(string role, double value) => new(Node("Float", role, ("value", "float", value)), OutputPort("Float"));
    public Source Vector3(string role, double[] value) => new(Node("FloatX3", role, ("value", "vector3", value)), OutputPort("FloatX3"));

    /// <summary>A finite number parameter (or the definition's default).</summary>
    public static double Number(GraphNodeSnapshot node, string id)
    {
        var value = Parameter(node, id);
        var number = value is { ValueKind: JsonValueKind.Number } element ? element.GetDouble() : 0;
        if (!double.IsFinite(number)) throw new InvalidDataException($"'{node.Name}': '{id}' must be finite.");
        return number;
    }

    /// <summary>A finite Vector3 parameter (or the definition's default).</summary>
    public static double[] Vector(GraphNodeSnapshot node, string id, double[] fallback)
    {
        if (Parameter(node, id) is not { ValueKind: JsonValueKind.Array } array) return fallback;
        var numbers = array.EnumerateArray().Select(item => item.ValueKind == JsonValueKind.Number ? item.GetDouble() : double.NaN).ToArray();
        if (numbers.Length != fallback.Length || numbers.Any(number => !double.IsFinite(number)))
            throw new InvalidDataException($"'{node.Name}': '{id}' must be {fallback.Length} finite numbers.");
        return numbers;
    }

    private static JsonElement? Parameter(GraphNodeSnapshot node, string id) =>
        node.Parameters?.FirstOrDefault(parameter => parameter.Id == id)?.Value is { ValueKind: not JsonValueKind.Undefined } value
            ? value : GraphNodeDefinition.Find(node.Kind)?.Parameters.FirstOrDefault(parameter => parameter.Id == id)?.DefaultValue;

    /// <summary>Points every edge that left <paramref name="node"/> at the lowered outputs, and drops the node's inputs.</summary>
    public static void Redirect(GraphNodeSnapshot node, IReadOnlyDictionary<string, Source> outputs, List<GraphConnectionSnapshot> edges)
    {
        edges.RemoveAll(edge => edge.TargetNodeId == node.Id);
        for (var index = 0; index < edges.Count; index++)
        {
            var edge = edges[index];
            if (edge.SourceNodeId != node.Id) continue;
            var output = outputs[edge.SourcePortId ?? outputs.Keys.First()];
            edges[index] = edge with { SourceNodeId = output.Node, SourcePortId = output.Port };
        }
    }
}
