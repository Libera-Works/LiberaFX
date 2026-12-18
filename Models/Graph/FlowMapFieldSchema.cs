using System.Text.Json;
using LiberaFx.Converter.Gpu;

namespace LiberaFx.Models.Graph;

/// <summary>
/// Flow Map Field: a Local Field from a texture. It has no runtime of its own: compilation lowers
/// each GPU particle field that reads it into that particle's FlowMap2D resource
/// (Services/Compilation/FlowMapFieldLowering.cs).
/// </summary>
public static class FlowMapFieldSchema
{
    public static readonly GraphNodeKind Kind = new("FlowMapField");

    public static bool Is(GraphNodeKind kind) => kind == Kind;

    public static string AssetPath(GraphNodeSnapshot node) =>
        Parameter(node, "assetPath") is { ValueKind: JsonValueKind.String } value ? value.GetString() ?? "" : "";

    public static FlowMapSettings Settings(GraphNodeSnapshot node)
    {
        var minimum = Vector(node, "worldMinimum", -1);
        var maximum = Vector(node, "worldMaximum", 1);
        return new FlowMapSettings
        {
            AxisU = Axis(node, "axisU", GpuAxis.X),
            AxisV = Axis(node, "axisV", GpuAxis.Z),
            WorldMinimumU = minimum[0], WorldMinimumV = minimum[1],
            WorldMaximumU = maximum[0], WorldMaximumV = maximum[1]
        };
    }

    /// <summary>Velocity (m/s) a full RG value means: the texture's signed-normalized RG times this.</summary>
    public static double Scale(GraphNodeSnapshot node) =>
        Parameter(node, "scale") is { ValueKind: JsonValueKind.Number } value
            ? value.GetDouble() is var scale && double.IsFinite(scale) && scale >= 0 && scale <= 1e6 ? scale
                : throw new InvalidDataException($"Flow Map Field '{node.Name}': Scale must be 0 to 1000000 m/s.")
            : 1;

    private static JsonElement? Parameter(GraphNodeSnapshot node, string id) =>
        node.Parameters?.FirstOrDefault(parameter => parameter.Id == id)?.Value;

    private static GpuAxis Axis(GraphNodeSnapshot node, string id, GpuAxis fallback) =>
        Parameter(node, id) is { ValueKind: JsonValueKind.Number } value && value.TryGetInt32(out var axis)
            ? axis is >= 0 and <= 2 ? (GpuAxis)axis : throw new InvalidDataException($"Flow Map Field '{node.Name}': axes are 0 (X), 1 (Y) or 2 (Z).")
            : fallback;

    private static double[] Vector(GraphNodeSnapshot node, string id, double fallback) =>
        Parameter(node, id) is { ValueKind: JsonValueKind.Array } value && value.GetArrayLength() == 2
            ? [value[0].GetDouble(), value[1].GetDouble()] : [fallback, fallback];
}
