using System.Text.Json;

namespace LiberaFx.Models.Graph;

/// <summary>
/// #156: a Quaternion node is an authored XYZW constant. Before compiling it becomes a Vector4 (FloatX4) constant
/// with the same id and the normalized value, so every place that evaluates Vector4 constants (VM, CPU and GPU
/// Render Graphs) evaluates it without anything new. A zero or non-finite value is an error, as Quaternion
/// Normalize treats a zero quaternion.
/// </summary>
public static class QuaternionConstantLowering
{
    public const string Kind = "QuaternionConstant";

    public static GraphSnapshot Lower(GraphSnapshot graph)
    {
        if (!Contains(graph)) return graph;
        return graph with
        {
            Nodes = graph.Nodes.Select(node => node.Kind.Value == Kind
                ? node with
                {
                    Kind = GraphNodeKind.FloatX4,
                    Parameters = [new NodeParameterSnapshot("value", "vector4", JsonSerializer.SerializeToElement(Normalized(node)))]
                }
                : node.ChildGraph is { } child ? node with { ChildGraph = Lower(child) } : node).ToArray()
        };
    }

    /// <summary>The node's XYZW scaled to unit length.</summary>
    public static double[] Normalized(GraphNodeSnapshot node)
    {
        var value = node.Parameters?.FirstOrDefault(item => item.Id == "value")?.Value
            ?? GraphNodeDefinition.Find(node.Kind)?.Parameters.FirstOrDefault(item => item.Id == "value")?.DefaultValue;
        var lanes = value is { ValueKind: JsonValueKind.Array } array
            ? array.EnumerateArray().Select(item => item.ValueKind == JsonValueKind.Number ? item.GetDouble() : double.NaN).ToArray()
            : [0d, 0d, 0d, 1d];
        if (lanes.Length != 4 || lanes.Any(lane => !double.IsFinite(lane)))
            throw new InvalidDataException($"Quaternion '{node.Name}' needs four finite numbers (X, Y, Z, W).");
        var scale = lanes.Max(Math.Abs);
        if (scale == 0)
            throw new InvalidDataException($"Quaternion '{node.Name}' is zero; (0, 0, 0, 1) is no rotation.");
        var scaled = lanes.Select(lane => lane / scale).ToArray();
        var length = Math.Sqrt(scaled.Sum(lane => lane * lane));
        return scaled.Select(lane => lane / length).ToArray();
    }

    private static bool Contains(GraphSnapshot graph) =>
        graph.Nodes.Any(node => node.Kind.Value == Kind || node.ChildGraph is { } child && Contains(child));
}
