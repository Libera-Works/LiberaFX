using System.Text.Json;

namespace LiberaFx.Models.Graph;

/// <summary>Where a Flow Map lies: its two axes (0 X, 1 Y, 2 Z), its rectangle on them in metres, and the cells of a side of its grid.</summary>
public sealed record FlowMapPlace(int AxisU, int AxisV, double MinimumU, double MinimumV, double MaximumU, double MaximumV, int Cells)
{
    public double Width => MaximumU - MinimumU;
    public double Height => MaximumV - MinimumV;
    public double CentreU => (MinimumU + MaximumU) / 2;
    public double CentreV => (MinimumV + MaximumV) / 2;
}

/// <summary>Flow Map Field: a Local Field from a texture (LiberaFx.Converter.Cpu.FlowMapFluid).</summary>
public static class FlowMapFieldSchema
{
    public static readonly GraphNodeKind Kind = new("FlowMapField");

    public static bool Is(GraphNodeKind kind) => kind == Kind;

    public static string AssetPath(GraphNodeSnapshot node) =>
        Parameter(node, "assetPath") is { ValueKind: JsonValueKind.String } value ? value.GetString() ?? "" : "";

    public static FlowMapPlace Settings(GraphNodeSnapshot node)
    {
        var minimum = Vector(node, "worldMinimum", -1);
        var maximum = Vector(node, "worldMaximum", 1);
        var place = new FlowMapPlace(Whole(node, "axisU", 0), Whole(node, "axisV", 2), minimum[0], minimum[1], maximum[0], maximum[1],
            Whole(node, "cells", LiberaFx.Converter.Cpu.FlowMapFluid.DefaultCells));
        if (place.AxisU is < 0 or > 2 || place.AxisV is < 0 or > 2 || place.AxisU == place.AxisV)
            throw new InvalidDataException($"Flow Map Field '{node.Name}': the axes are 0 (X), 1 (Y) or 2 (Z), and U and V must differ.");
        if (!(place.Width is >= .001 and <= 10000) || !(place.Height is >= .001 and <= 10000) || !double.IsFinite(place.CentreU) || !double.IsFinite(place.CentreV))
            throw new InvalidDataException($"Flow Map Field '{node.Name}': World maximum must be 0.001 to 10000 m above World minimum on both axes.");
        if (place.Cells is < 8 or > 256) throw new InvalidDataException($"Flow Map Field '{node.Name}': Cells must be 8 to 256.");
        return place;
    }

    /// <summary>The largest Scale of the card, in m/s.</summary>
    public const double MaximumScale = 1000;

    /// <summary>Velocity (m/s) a full RG value means: the texture's signed-normalized RG times this.</summary>
    public static double Scale(GraphNodeSnapshot node) =>
        Parameter(node, "scale") is { ValueKind: JsonValueKind.Number } value
            ? value.GetDouble() is var scale && double.IsFinite(scale) && scale is >= 0 and <= MaximumScale ? scale
                : throw new InvalidDataException($"Flow Map Field '{node.Name}': Scale must be 0 to 1000 m/s.")
            : 1;

    private static JsonElement? Parameter(GraphNodeSnapshot node, string id) =>
        node.Parameters?.FirstOrDefault(parameter => parameter.Id == id)?.Value;

    private static int Whole(GraphNodeSnapshot node, string id, int fallback) =>
        Parameter(node, id) is { ValueKind: JsonValueKind.Number } value && value.TryGetInt32(out var whole) ? whole : fallback;

    private static double[] Vector(GraphNodeSnapshot node, string id, double fallback) =>
        Parameter(node, id) is { ValueKind: JsonValueKind.Array } value && value.GetArrayLength() == 2
            ? [value[0].GetDouble(), value[1].GetDouble()] : [fallback, fallback];
}
