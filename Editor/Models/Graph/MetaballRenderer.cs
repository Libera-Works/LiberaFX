using System.Text.Json;

namespace LiberaFx.Models.Graph;

/// <summary>
/// The settings of the Metaball Renderer, on the CPU and on the GPU: the surface that fuses the particles. And what its particles are (#489,
/// docs/design/metaball-shapes.md): balls, or shapes when the card says another one than Sphere or the Render Graph has something on Shape. Balls
/// have no output of a shape at all, so they cost what they did.
/// </summary>
public static class MetaballRenderer
{
    public const string ShapeParameter = "shape";
    /// <summary>The choices of the card, in the order of their numbers (LiberaShapeDistance in Shapes.lsl).</summary>
    public static readonly IReadOnlyList<string> Shapes = ["sphere", "box", "capsule", "ring"];
    /// <summary>The outputs of a shape. Core needs all of them, in this order, after the others.</summary>
    public static readonly IReadOnlyList<string> ShapeOutputs = [ShapeParameter, "size", "melt", "xAxis", "yAxis", "zAxis"];

    public static bool Is(GraphNodeKind kind) => GraphNodeDefinition.Find(kind)?.TypeName is "CpuParticleMetaballRenderer" or "GpuParticleMetaballRenderer";

    private static int Shape(GraphNodeSnapshot card)
    {
        if (card.Parameters?.FirstOrDefault(item => item.Id == ShapeParameter)?.Value is not { } value) return 0;
        for (var index = 0; index < Shapes.Count; index++)
            if (value.ValueKind == JsonValueKind.String && value.GetString() == Shapes[index]) return index;
        throw new InvalidDataException($"'{card.Name}': Shape must be one of {string.Join(", ", Shapes)}.");
    }

    private static bool IsShapeEdge(GraphSnapshot graph, GraphConnectionSnapshot edge) => edge.TargetPortId is { } port && ShapeOutputs.Contains(port) &&
        graph.Nodes.Any(node => node.Id == edge.TargetNodeId && node.Kind.Value == RenderGraphSchema.OutputKind);

    /// <summary>Whether the particles of a Metaball Renderer are more than balls.</summary>
    public static bool HasShape(GraphNodeSnapshot card) => Shape(card) != 0 ||
        card.ChildGraph is { } graph && graph.Connections.Any(edge => edge.TargetPortId == ShapeParameter && IsShapeEdge(graph, edge));

    /// <summary>The outputs that this card writes: the shape of the card is the value of an unconnected Shape.</summary>
    public static RenderGraphContract Contract(GraphNodeSnapshot card, RenderGraphContract contract) => !HasShape(card)
        ? contract with { Outputs = [.. contract.Outputs.Where(output => !ShapeOutputs.Contains(output.Id))] }
        : contract with { Outputs = [.. contract.Outputs.Select(output => !ShapeOutputs.Contains(output.Id) ? output : output with
            { Optional = false, Default = output.Id == ShapeParameter ? new(null, [Shape(card)]) : output.Default })] };

    /// <summary>A card of balls without what is connected to the outputs of a shape, and without the nodes that only those read.</summary>
    public static GraphNodeSnapshot WithoutUnusedShape(GraphNodeSnapshot card)
    {
        if (!Is(card.Kind) || card.ChildGraph is not { } graph || HasShape(card)) return card;
        var edges = graph.Connections.Where(edge => !IsShapeEdge(graph, edge)).ToArray();
        if (edges.Length == graph.Connections.Count) return card;
        var output = graph.Nodes.Single(node => node.Kind.Value == RenderGraphSchema.OutputKind).Id;
        HashSet<Guid> Read(IReadOnlyList<GraphConnectionSnapshot> connections)
        {
            var read = new HashSet<Guid> { output };
            var open = new Stack<Guid>([output]);
            while (open.TryPop(out var node))
                foreach (var edge in connections)
                    if (edge.TargetNodeId == node && read.Add(edge.SourceNodeId)) open.Push(edge.SourceNodeId);
            return read;
        }
        var unused = Read(graph.Connections);
        unused.ExceptWith(Read(edges));
        return card with
        {
            ChildGraph = graph with
            {
                Nodes = [.. graph.Nodes.Where(node => !unused.Contains(node.Id))],
                Connections = [.. edges.Where(edge => !unused.Contains(edge.SourceNodeId) && !unused.Contains(edge.TargetNodeId))]
            }
        };
    }

    /// <summary>The card's settings; throws when a value is not allowed. The message begins with <paramref name="title"/>.</summary>
    public static (double IsoLevel, double VoxelSize, int MaxGridResolution) Read(GraphNodeSnapshot card, string title)
    {
        JsonElement? Number(string id) => card.Parameters?.FirstOrDefault(item => item.Id == id)?.Value is { ValueKind: JsonValueKind.Number } value ? value : null;
        var isoLevel = Number("isoLevel")?.GetDouble() ?? 0.5;
        var voxelSize = Number("voxelSize")?.GetDouble() ?? 0.1;
        var maxGridResolution = Number("maxGridResolution")?.GetInt32() ?? 48;
        if (!double.IsFinite(isoLevel) || isoLevel <= 0 || isoLevel > 100 ||
            !double.IsFinite(voxelSize) || voxelSize <= 0 || voxelSize > 100 ||
            maxGridResolution < 8 || maxGridResolution > 96)
            throw new InvalidDataException($"{title} requires positive isoLevel/voxelSize and maxGridResolution in 8..96.");
        return (isoLevel, voxelSize, maxGridResolution);
    }
}
