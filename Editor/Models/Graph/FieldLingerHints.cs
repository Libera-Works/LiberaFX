using System.Text.Json;

namespace LiberaFx.Models.Graph;

/// <summary>
/// What the Problems list says about a Primitive Field with Linger that is too large for the wind grid of the world: it blows,
/// but leaves no wind behind. Only what is so at every place, from the numbers on the card; a Field that Growth or the scale of its owner makes
/// too large is told of by Core while it plays (CpuParticleWorld::Impl::tellTooLargeToLinger).
/// </summary>
internal static class FieldLingerHints
{
    public const string TextKey = "Field.TooLargeToLinger";
    // LingerGrid::kMaxDeposit cells of 1 m (Core/Source/Fields/LbWorldField.h); WorldFieldTests.Linger holds the two together.
    internal const double MostCells = 32768;

    /// <summary>The Fields of this graph, and of the groups in it, with the node of this graph that holds each. An Effect node's own file is
    /// where its hint belongs.</summary>
    public static IEnumerable<(Guid NodeId, GraphNodeSnapshot Field, double[] Size)> Of(GraphSnapshot graph)
    {
        foreach (var node in graph.Nodes)
        {
            if (node.Kind.Value == "WorldFieldPublishAttractor")
            {
                // What a wire gives is known in play only.
                if (graph.Connections.Any(wire => wire.TargetNodeId == node.Id && wire.TargetPortId is "linger" or "radius" or "extent")) continue;
                if (Number(node, "linger", 0) > 0 && Size(node) is var size && size.Aggregate(1d, (cells, width) => cells * (Math.Floor(width) + 1)) > MostCells)
                    yield return (node.Id, node, size);
            }
            else if ((node.Kind == GraphNodeKind.GraphGroup || node.Kind == GraphNodeKind.SpawnableGroup) &&
                     EffectNodeSchema.TryRead(node) is null && node.ChildGraph is { } child)
                foreach (var (_, field, size) in Of(child)) yield return (node.Id, field, size);
        }
    }

    // Metres from side to side, as LingerGrid::deposit takes them: a width of w covers at least floor(w) + 1 cells.
    private static double[] Size(GraphNodeSnapshot node)
    {
        var radius = Number(node, "radius", 10);
        var half = Value(node, "extent") is { ValueKind: JsonValueKind.Array } value && value.GetArrayLength() == 3
            ? value.EnumerateArray().Select(item => item.GetDouble()).ToArray() : [.5, .5, .5];
        return Number(node, "coreShape", 0) switch
        {
            1 => [.. half.Select(side => 2 * (radius + side))],
            2 => [2 * radius, 2 * (radius + half[1]), 2 * radius],
            _ => [2 * radius, 2 * radius, 2 * radius]
        };
    }

    private static JsonElement? Value(GraphNodeSnapshot node, string id) => node.Parameters?.FirstOrDefault(parameter => parameter.Id == id)?.Value;

    private static double Number(GraphNodeSnapshot node, string id, double fallback) =>
        Value(node, id) is { ValueKind: JsonValueKind.Number } value ? value.GetDouble() : fallback;
}
