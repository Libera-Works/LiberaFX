using System.Text.Json;

namespace LiberaFx.Models.Graph;

/// <summary>
/// #531: between which numbers a value in the graph of a picture lies, when its nodes say so: a wave goes from -1 to 1, a pattern from 0 to 1.
/// Null when that is not known: a UV can go on over the edge, and what a wire from outside brings is known only while the effect plays.
/// </summary>
public static class PictureValueRange
{
    // The outputs that are never below 0 or above 1.
    private static readonly HashSet<(string Kind, string Port)> UnitOutputs =
    [
        ("ImageRing", "value"), ("ImageStripes", "value"), ("ImageChecker", "value"), ("ImageNoise", "value"), ("ImageNoise", "cellValue"),
        ("ImageTiles", "value"), ("ImageTiles", "distance"), ("ImageTiles", "cellValue"), ("ImageShape", "value"), ("ImageShape", "outline"),
        ("ImagePolarUV", "angle"), ("ImageDepthFade", "value"), ("ImageCameraFade", "value"), ("ImageFresnel", "value"), ("ImageParticleNormalizedAge", "value"),
        ("ImageSaturate", "value"), ("ImageSmoothstep", "value"), ("ImageStep", "value"), ("ImageFraction", "value")
    ];

    public static (double Low, double High)? Of(GraphSnapshot level, Guid node, string? port) =>
        new Look(level.Nodes.ToDictionary(item => item.Id), level.Connections).Of(node, port, 64);

    private sealed class Look(Dictionary<Guid, GraphNodeSnapshot> nodes, IReadOnlyList<GraphConnectionSnapshot> wires)
    {
        public (double Low, double High)? Of(Guid id, string? port, int depth)
        {
            if (depth == 0 || !nodes.TryGetValue(id, out var node)) return null;
            if (UnitOutputs.Contains((node.Kind.Value, port ?? "value"))) return (0, 1);
            (double Low, double High)? In(string name) => wires.FirstOrDefault(wire => wire.TargetNodeId == id && wire.TargetPortId == name) is { } wire
                ? Of(wire.SourceNodeId, wire.SourcePortId, depth - 1) : Number(node, name) is { } number ? (number, number) : null;
            return node.Kind.Value switch
            {
                "ImageSin" or "ImageCos" => (-1, 1),
                "ImageConstant" => Constant(node),
                "Reroute" => In("in"),
                "ImageInvert" => In("a") is { } a ? (1 - a.High, 1 - a.Low) : null,
                "ImageAbs" => In("a") is { } a ? (a.Low <= 0 && a.High >= 0 ? 0 : Math.Min(Math.Abs(a.Low), Math.Abs(a.High)), Math.Max(Math.Abs(a.Low), Math.Abs(a.High))) : null,
                "ImageAdd" => Both((a, b) => (a.Low + b.Low, a.High + b.High)),
                "ImageSubtract" => Both((a, b) => (a.Low - b.High, a.High - b.Low)),
                "ImageMultiply" => Both((a, b) => Ends(a.Low * b.Low, a.Low * b.High, a.High * b.Low, a.High * b.High)),
                "ImageMin" => Both((a, b) => (Math.Min(a.Low, b.Low), Math.Min(a.High, b.High))),
                "ImageMax" => Both((a, b) => (Math.Max(a.Low, b.Low), Math.Max(a.High, b.High))),
                // min(max(a, b), c): with a value that nobody knows, its two limits.
                "ImageClamp" => In("b") is { } low && In("c") is { } high
                    ? (Math.Min(Math.Max(In("a")?.Low ?? double.NegativeInfinity, low.Low), high.Low), Math.Min(Math.Max(In("a")?.High ?? double.PositiveInfinity, low.High), high.High)) : null,
                "ImageRemap" => Remap(node, In("a")),
                _ => null
            };

            (double, double)? Both(Func<(double Low, double High), (double Low, double High), (double, double)> of) => In("a") is { } a && In("b") is { } b ? of(a, b) : null;
        }
    }

    private static (double, double)? Constant(GraphNodeSnapshot node)
    {
        var channels = ((string[])["red", "green", "blue", "alpha"]).Select(id => Number(node, id)).OfType<double>().ToArray();
        return channels.Length == 4 ? (channels.Min(), channels.Max()) : null;
    }

    private static (double, double)? Remap(GraphNodeSnapshot node, (double Low, double High)? value)
    {
        if (Number(node, "inLower") is not { } inLower || Number(node, "inUpper") is not { } inUpper || Number(node, "outLower") is not { } outLower || Number(node, "outUpper") is not { } outUpper) return null;
        if (inLower == inUpper) return (outLower, outLower);
        double At(double number) => outLower + (number - inLower) / (inUpper - inLower) * (outUpper - outLower);
        return value is { } known ? Ends(At(known.Low), At(known.High)) : null;
    }

    private static (double, double) Ends(params double[] values) => (values.Min(), values.Max());

    // The number on the card. One that is a pin of the picture's own card gets another one while the effect plays.
    private static double? Number(GraphNodeSnapshot node, string id) => !ProceduralGraph.HasExposed(node.Parameters) &&
        (node.Parameters?.FirstOrDefault(item => item.Id == id)?.Value ?? GraphNodeDefinition.Find(node.Kind)?.Parameters.FirstOrDefault(item => item.Id == id)?.DefaultValue) is
            { ValueKind: JsonValueKind.Number } value ? value.GetDouble() : null;
}
