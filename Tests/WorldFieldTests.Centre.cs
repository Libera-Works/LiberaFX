using LiberaFx.Models.Graph;

namespace LiberaFx.Tests;

internal static partial class WorldFieldTests
{
    /// <summary>#562: a CPU and a GPU particle at the centre of a field, 0.1 m from the emitter, a place that float and double keep
    /// differently. Color is the push x, y, z and the influence: no push, and influence 1.</summary>
    private static GraphSnapshot Centre()
    {
        var system = System("Cpu", (_, output, nodes, edges) =>
        {
            var place = Node("FloatX3", Parameter("value", "vector3", new[] { 0.1, 0, 0 }));
            nodes.Add(place);
            edges.Add(new(place.Id, output.Id, "position"));
        }, (_, output, nodes, edges) =>
        {
            var field = Node("CpuParticleWorldField", Parameter("field", "string", "Air"));
            var force = Node("BreakVector3");
            var rgba = Node("ComposeVector4");
            var color = Node("Vector4ToColor");
            nodes.AddRange([field, force, rgba, color]);
            edges.AddRange([new(field.Id, force.Id, "a", "force"), new(force.Id, rgba.Id, "r", "x"), new(force.Id, rgba.Id, "g", "y"),
                new(force.Id, rgba.Id, "b", "z"), new(field.Id, rgba.Id, "a", "influence"),
                new(rgba.Id, color.Id, "a", "value"), new(color.Id, output.Id, "color")]);
        });
        GraphNodeSnapshot With(GraphNodeSnapshot node, NodeParameterSnapshot parameter) => node with { Parameters = [.. node.Parameters ?? [], parameter] };
        var graph = WithField(new GraphSnapshot([system], []), With(Field("WorldFieldPublishAttractor", "Pull", ["Libera.Centre"], ("radius", 2d), ("strength", 140d)),
            Parameter("offset", "vector3", new[] { 0.1, 0, 0 })));
        graph = WithField(graph, With(Field("WorldFieldCollectFields", "Air", ["Libera.Centre"]), Parameter("excludeSelf", "bool", false)));
        return WithGpuReader(graph, "0.1", """
            @Color = float4(worldField("Air:force", @Position).x, worldField("Air:force", @Position).y, worldField("Air:force", @Position).z, worldField("Air", @Position));
            """);
    }
}
