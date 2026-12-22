using System.Text.Json;
using LiberaFx.Converter.Cpu;
using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Gpu;

namespace LiberaFx.Services.Samples;

/// <summary>
/// The shapes that samples emit from (#192). A sample writes its Emit from Shape where it builds the Spawn graph, with the
/// shape in a parameter that no document keeps; <see cref="Place"/> then makes a shape of that name in the Attribute Graph.
/// </summary>
internal static class SampleShapes
{
    private const string ShapeParameter = "sampleShape";

    private sealed record Wanted(string Shape, float[] Size, bool Standing);

    /// <summary>The parameters of an Emit from Shape on a shape of its own: a Box or Sphere filled, or a Circle at its edge.</summary>
    /// <param name="half">Half the size: the radius on each axis, or half the sides of a box.</param>
    /// <param name="standing">A Circle that faces forward (Z) instead of lying on the ground.</param>
    public static (string Id, string Type, object Value)[] Emit(string name, string shape, double[] half, double[]? offset = null, bool follow = false, bool standing = false) =>
    [
        ("pointSet", "string", name), ("pick", "string", shape == "Disk" ? "edge" : "inside"), ("offset", "vector3", offset ?? [0, 0, 0]), ("followEmitter", "bool", follow),
        (ShapeParameter, "string", JsonSerializer.Serialize(new Wanted(shape, [.. half.Select(value => (float)(value * 2))], standing)))
    ];

    public static GraphSnapshot Place(GraphSnapshot root)
    {
        var names = PointSetTable.Names(root).ToList();
        var cards = new List<GraphNodeSnapshot>();
        string Card(string name, string shape, float[] size, bool standing)
        {
            name = ShapeCards.FreeName(name, names);
            names.Add(name);
            var card = ShapeCards.Create(shape, name, cards.Count * 260);
            var recipe = ShapeCards.WithStanding(ShapeCards.Recipe(shape) with { Size = shape == "Disk" ? [size[0], 1, size[2]] : size }, standing);
            cards.Add(card with { ChildGraph = ProceduralGeometryGraph.FromRecipe(recipe, card.Id) });
            return name;
        }
        GraphSnapshot Visit(GraphSnapshot graph) => graph with
        {
            Nodes = [.. graph.Nodes.Select(node =>
            {
                if (node.ChildGraph is { } child) node = node with { ChildGraph = Visit(child) };
                if (node.KindDomain == "GpuParticle") return Gpu(node, Card);
                if (node.Kind.Value != EmitShapes.NodeKind || node.Parameters?.FirstOrDefault(value => value.Id == ShapeParameter) is not { } saved) return node;
                var wanted = JsonSerializer.Deserialize<Wanted>(saved.Value.GetString()!)!;
                var name = Card(node.Parameters.Single(value => value.Id == "pointSet").Value.GetString()!, wanted.Shape, wanted.Size, wanted.Standing);
                return node with { Parameters = [.. node.Parameters.Where(value => value.Id != ShapeParameter)
                    .Select(value => value.Id == "pointSet" ? value with { Value = JsonSerializer.SerializeToElement(name) } : value)] };
            })]
        };
        root = Visit(root);
        if (cards.Count == 0) return root;
        root = GraphLayers.Ensure(root, GraphLayer.Attribute, out var layer);
        var below = layer.ChildGraph!.Nodes.Select(node => node.Y + 480).DefaultIfEmpty(0).Max();
        return root with
        {
            Nodes = [.. root.Nodes.Select(node => node.Id != layer.Id ? node : node with
            {
                ChildGraph = layer.ChildGraph with { Nodes = [.. layer.ChildGraph.Nodes, .. cards.Select(card => card with { Y = below })] }
            })]
        };
    }

    // A GPU program starts with a shape setting of its Spawn step; in a document that is a shape too.
    private static GraphNodeSnapshot Gpu(GraphNodeSnapshot node, Func<string, string, float[], bool, string> card)
    {
        var state = GpuParticleEditorService.ReadState(node);
        if (!state.Program.Flow.Any(Own)) return node;
        static bool Own(FlowStep step) => step.SpawnShape is { PointSet: null or "", Kind: not GpuSpawnShapeKind.Point };
        return GpuParticleEditorService.WithState(node, state with
        {
            Program = state.Program with
            {
                Flow = [.. state.Program.Flow.Select(step =>
                {
                    if (!Own(step)) return step;
                    var (shape, half) = step.SpawnShape!.Kind switch
                    {
                        GpuSpawnShapeKind.Box => ("Box", step.SpawnShape.HalfExtents.ToArray()),
                        var kind => (kind == GpuSpawnShapeKind.Sphere ? "Sphere" : "Disk", Enumerable.Repeat(step.SpawnShape.Radius, 3).ToArray())
                    };
                    var name = card(node.Name + (shape == "Disk" ? " circle" : " " + shape.ToLowerInvariant()), shape, [.. half.Select(value => (float)(value * 2))], shape == "Disk");
                    return step with { SpawnShape = new() { PointSet = name, Picked = shape == "Disk" ? "edge" : "inside" } };
                })]
            }
        });
    }
}
