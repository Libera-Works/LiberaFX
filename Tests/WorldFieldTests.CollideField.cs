using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;

namespace LiberaFx.Tests;

internal static partial class WorldFieldTests
{
    /// <summary>#562, collide-field.lfxp: the card "Cpu" and the same one on the GPU. A particle falls from 1.5 m on a ball of 1 m, 0.3 m beside its
    /// top, and bounces off it with Collide Field (radius 0.1). Color is what a World Field node reads at a place, 0.4 m beside the particle: the direction x, y, z and the distance.</summary>
    private static GraphSnapshot CollideField(out Guid cpu)
    {
        var ball = SdfShape(("primitive", 0d), ("size", new[] { 1d, 0, 0 }));
        var surface = Kind(WorldFieldTable.SdfKind, "Ball", ("radius", 5d), ("strength", 1d));
        return CollideOn("Ball", Fields([ball, surface], new GraphConnectionSnapshot(ball.Id, surface.Id, "shapes", "shape")), out cpu);
    }

    /// <summary>#513, collide-model.lfxp: the same on a Procedural Model, a box of 2 x 2 x 2 m.</summary>
    private static GraphSnapshot CollideModel(out Guid cpu) =>
        CollideOn("Body", WithPointSets(ShapeField([PointSetShape("Crate")]), [("Crate", Model(BoxModel, [2, 2, 2]))]), out cpu);

    private static GraphSnapshot CollideOn(string name, GraphSnapshot fields, out Guid cpu)
    {
        GraphNodeSnapshot Card(string system) => System(system, (_, output, nodes, edges) =>
        {
            var place = Node("FloatX3", Parameter("value", "vector3", new[] { .3, 1.5, 0 }));
            nodes.Add(place);
            edges.Add(new(place.Id, output.Id, "position"));
        }, (_, output, nodes, edges) =>
        {
            var self = Node("CpuParticleAttributesInput");
            var move = Node("CpuParticleIntegrateMotion", Parameter("acceleration", "vector3", new[] { 0, -9.8, 0 }));
            var collide = Node("CollideField", Parameter("field", "string", name), Parameter("radius", "float", .1), Parameter("bounce", "float", .6), Parameter("friction", "float", .2));
            var beside = Node("AddVector3", Parameter("b", "vector3", new[] { .4, 0, 0 }));
            var field = Node("CpuParticleWorldField", Parameter("field", "string", name));
            var (way, rgba, color) = (Node("BreakVector3"), Node("ComposeVector4"), Node("Vector4ToColor"));
            nodes.AddRange([self, move, collide, beside, field, way, rgba, color]);
            edges.AddRange([new(self.Id, move.Id, "position", "position"), new(self.Id, move.Id, "velocity", "velocity"), new(self.Id, move.Id, "delta", "stepDelta"),
                new(move.Id, collide.Id, "position", "position"), new(move.Id, collide.Id, "velocity", "velocity"),
                new(collide.Id, output.Id, "position", "value"), new(collide.Id, output.Id, "velocity", "velocity"),
                new(collide.Id, beside.Id, "a", "value"), new(beside.Id, field.Id, "position"), new(field.Id, way.Id, "a", "direction"),
                new(way.Id, rgba.Id, "r", "x"), new(way.Id, rgba.Id, "g", "y"), new(way.Id, rgba.Id, "b", "z"), new(field.Id, rgba.Id, "a", "distance"),
                new(rgba.Id, color.Id, "a", "value"), new(color.Id, output.Id, "color")]);
        });
        var (one, other) = (Card("Cpu"), Card("Gpu"));
        cpu = one.Id;
        _ = RunsOnTests.Switch((fields with { Nodes = [.. fields.Nodes, one, other], AutoDestroyWhenIdle = false }).Alike(), other.Id, out var graph);
        return graph;
    }
}
