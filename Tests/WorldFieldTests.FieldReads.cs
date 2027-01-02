using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;

namespace LiberaFx.Tests;

internal static partial class WorldFieldTests
{
    /// <summary>#520, #521, #523, field-reads.lfxp: the card "Cpu" and the same one on the GPU, a particle that rests at (0.3, 1.5, 0). Spawn keeps in Color what one World Field card
    /// says of a Local Field 0.4 m beside it: the direction and the distance to a ball of 1 m. Update keeps in Size the distance and the influence of the same ball as a World Field
    /// at the particle, with Enabled on for a quarter of a second.</summary>
    private static GraphSnapshot FieldReads(out Guid cpu)
    {
        GraphNodeSnapshot Card(string name) => System(name, (_, output, nodes, edges) =>
        {
            edges.RemoveAll(edge => edge.TargetNodeId == output.Id && edge.TargetPortId == "color");
            var (place, beside) = (Node("FloatX3", Parameter("value", "vector3", new[] { .3, 1.5, 0 })), Node("FloatX3", Parameter("value", "vector3", new[] { .7, 1.5, 0 })));
            var (field, way, rgba, color) = (Node("CpuParticleWorldField", Parameter("field", "string", "Near")), Node("BreakVector3"), Node("ComposeVector4"), Node("Vector4ToColor"));
            nodes.AddRange([place, beside, field, way, rgba, color]);
            edges.AddRange([new(place.Id, output.Id, "position"), new(beside.Id, field.Id, "position"), new(field.Id, way.Id, "a", "direction"),
                new(way.Id, rgba.Id, "r", "x"), new(way.Id, rgba.Id, "g", "y"), new(way.Id, rgba.Id, "b", "z"), new(field.Id, rgba.Id, "a", "distance"),
                new(rgba.Id, color.Id, "a", "value"), new(color.Id, output.Id, "color")]);
        }, (_, output, nodes, edges) =>
        {
            edges.RemoveAll(edge => edge.TargetNodeId == output.Id && edge.TargetPortId == "size");
            var (self, young) = (Node("CpuParticleAttributesInput"), Node("Compare", Parameter("operation", "enum:e9778c40-209b-4ce8-918d-35c000000010", 0), Parameter("b", "float", .25)));
            var (field, size) = (Node("CpuParticleWorldField", Parameter("field", "string", "Ball")), Node("ComposeVector2"));
            nodes.AddRange([self, young, field, size]);
            edges.AddRange([new(self.Id, young.Id, "a", "age"), new(young.Id, field.Id, "enabled", "condition"), new(field.Id, size.Id, "x", "distance"), new(field.Id, size.Id, "y", "influence"),
                new(size.Id, output.Id, "size", "value")]);
        });
        static (GraphNodeSnapshot Shape, GraphNodeSnapshot Field) Ball(string name) =>
            (SdfShape(("primitive", 0d), ("size", new[] { 1d, 0, 0 })), Kind(WorldFieldTable.SdfKind, name, ("radius", 5d), ("strength", 1d)));
        var (world, local) = (Ball("Ball"), Ball("Near"));
        var fields = WithLocal(Fields([world.Shape, world.Field], new GraphConnectionSnapshot(world.Shape.Id, world.Field.Id, "shapes", "shape")), [], [local.Shape, local.Field],
            new GraphConnectionSnapshot(local.Shape.Id, local.Field.Id, "shapes", "shape"));
        var (one, other) = (Card("Cpu"), Card("Gpu"));
        cpu = one.Id;
        _ = RunsOnTests.Switch((fields with { Nodes = [.. fields.Nodes, one, other], AutoDestroyWhenIdle = false }).Alike(), other.Id, out var graph);
        return graph;
    }
}
