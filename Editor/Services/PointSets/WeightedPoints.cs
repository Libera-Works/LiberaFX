using System.Text.Json;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Bake;
using LiberaFx.Services.Preview;
using LiberaFx.Services.Procedural;

namespace LiberaFx.Services.PointSets;

/// <summary>
/// #363: the points of a Procedural Model that a Point Set Weight leaves, for the small pictures. A logo, for example, is a plane whose
/// Point Attributes read a texture and whose weight keeps the points inside: the plane alone would show a square.
/// </summary>
public static class WeightedPoints
{
    // Where the weight's attribute is in a point of a freeze (BakeFile.PointChannels): Position, Normal, UV0, Color.
    private static readonly Dictionary<int, int> Channels = new() { [0] = 0, [1] = 3, [3] = 10, [5] = 6 };

    /// <summary>The source, its Point Attributes, the weight and the output as a graph of their own, or null when no weight changes the picture.</summary>
    public static GraphSnapshot? ChainOf(GraphSnapshot graph, GraphNodeSnapshot output)
    {
        try
        {
            if (PointSetTable.Source(graph, output.Id) is not ({ } source, { } weighting) || !Channels.ContainsKey(weighting.Attribute) ||
                ProceduralResourceSchema.Name(source.Kind) != "ProceduralModel" || GeometryPointSetBinding.ReadsPointSets(source)) return null;
            // Sort and Constrain do not change which points there are.
            var kept = new List<GraphNodeSnapshot> { output };
            var edge = graph.Connections.First(item => item.TargetNodeId == output.Id && item.TargetPortId == "model");
            var wires = new List<GraphConnectionSnapshot>();
            while (true)
            {
                var node = graph.Nodes.First(item => item.Id == edge.SourceNodeId);
                if (node.Id == source.Id || node.Kind.Value is PointSetTable.WeightKind or PointSetTable.AttributesKind)
                {
                    wires.Add(new(node.Id, kept[^1].Id, kept.Count == 1 ? "model" : "value", edge.SourcePortId));
                    kept.Add(node);
                }
                if (node.Id == source.Id) return new([.. kept], [.. wires]);
                edge = graph.Connections.First(item => item.TargetNodeId == node.Id && item.TargetPortId == "value");
            }
        }
        catch (InvalidDataException) { return null; } // the export says what is wrong
    }

    // Moving or renaming a card changes nothing.
    internal static string Key(GraphSnapshot chain) =>
        "weighted" + string.Concat(chain.Nodes.Select(node => node.Id.ToString("N") + JsonSerializer.Serialize(node.Parameters) + JsonSerializer.Serialize(node.ChildGraph)));

    /// <summary>Builds the Point Set as the effect does at time 0; null when no point is left.</summary>
    internal static PointSetStats? Make(GraphSnapshot chain)
    {
        if (!PreviewNativeLibrary.TryResolveLibraryPath(out var library, out var missing)) throw new DllNotFoundException(missing);
        // Nothing reads the set in this small effect; a tag keeps it in the package.
        var (output, source) = (chain.Nodes[0] with { Parameters = GraphLayers.WithTags(chain.Nodes[0].Parameters, ["Picture"]) }, chain.Nodes[^1]);
        chain = chain with { Nodes = [output, .. chain.Nodes.Skip(1)] };
        var weighting = PointSetTable.Source(chain, output.Id)!.Value.Weighting!;
        var root = GraphLayers.Ensure(new([], []), GraphLayer.Attribute, out var layer);
        root = root with { Nodes = [.. root.Nodes.Select(node => node.Id == layer.Id ? node with { ChildGraph = chain } : node)] };
        var points = BakeFile.Read(PointSetBaker.Freeze(root, output, library!)).Values;
        var at = Channels[weighting.Attribute] + weighting.Lane;
        float Weight(int point)
        {
            var value = points[point * BakeFile.PointChannels + at];
            return weighting.High > weighting.Low ? Math.Clamp((value - weighting.Low) / (weighting.High - weighting.Low), 0, 1) : value >= weighting.Low ? 1 : 0;
        }
        var chosen = PointSetCardStats.Choose(points.Length / BakeFile.PointChannels, PointSetCardStats.Limit(points, BakeFile.PointChannels), Weight);
        if (chosen.Length == 0) return null;
        var whole = ProceduralMeshPreview.Render(source, 0, CancellationToken.None);
        return new(whole.Vertices.Length / 18, whole.Indices.Length / 3, false, PointSetCardStats.Take(points, BakeFile.PointChannels, chosen),
            Ability: ShapeAbilities.Of(whole.Positions, whole.Indices));
    }
}
