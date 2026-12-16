using System.Text.Json;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Compilation;

namespace LiberaFx.Tests;

// #262 engine fixture (docs/design/instance-matrix.md), written by --draw-order-fixtures with the quality/LOD ones.
public static partial class DrawOrderTests
{
    /// <summary>
    /// instance-lod.lfxp: two Spawnable Groups started with the effect, each a Direct Draw sprite placed by its Instance
    /// Matrix node and drawn only closer than 20 m (band 0, every tier). "Here" (red, 1 m) leaves its Instance Matrix pin
    /// unconnected: the identity, the effect's world origin. "There" (green, 4 m) is spawned when a "Launch" group (no
    /// draws, 0.02 s) ends, which hands it a Transform at effect (3, 0, 30) through a Group Output (Matrix) into its pin
    /// (#273). Engine tests put the owner at the origin and look from 5 m in front of each instance: the
    /// view near "Here" sees red and no green (There is 35 m away; measured from the owner it would be 5 m), the view
    /// near "There" sees green (measured from the owner it would be 25 m away and hidden).
    /// </summary>
    public const string InstanceLodFixture = "instance-lod.lfxp";

    private static void WriteInstanceLodFixture(string directory)
    {
        GraphNodeSnapshot Make(string typeName, params NodeParameterSnapshot[] parameters)
        {
            var definition = GraphNodeDefinition.All.Single(item => item.Namespace == "LiberaFx" && item.TypeName == typeName);
            return new(Guid.NewGuid(), definition.Kind, definition.Name, 0, 0, definition.PortType, definition.PortCategory,
                Parameters: parameters.Length == 0 ? null : parameters);
        }
        NodeParameterSnapshot Value<T>(string id, string type, T value) => new(id, type, JsonSerializer.SerializeToElement(value));
        var start = Make("OnStart");
        var sequence = Make("Sequence"); // a Signal output has one destination
        var nodes = new List<GraphNodeSnapshot> { start, sequence };
        var edges = new List<GraphConnectionSnapshot> { new(start.Id, sequence.Id, "signal", "then") };
        var branch = 0;
        void Instance(string name, double size, double[] color, double[]? position, double scale, bool launched = false)
        {
            var draw = Node(DirectDrawSchema.Kind, CpuParticleSchema.CreateChild(DirectDrawSchema.Kind)) with { Name = name };
            var tint = Make("Color", Value("value", "color", color));
            var extent = Make("FloatX2", Value("value", "vector2", new[] { size, size }));
            GraphNodeSnapshot Renderer(GraphNodeSnapshot renderer)
            {
                var graph = renderer.ChildGraph!;
                var output = graph.Nodes.Single(node => node.Kind.Value == RenderGraphSchema.OutputKind);
                return renderer with
                {
                    ChildGraph = graph with
                    {
                        Nodes = [.. graph.Nodes, tint, extent],
                        Connections = [.. graph.Connections.Where(edge => edge.TargetNodeId != output.Id ||
                            (edge.TargetPortId != "color" && edge.TargetPortId != "size")),
                            new(tint.Id, output.Id, "color"), new(extent.Id, output.Id, "size")]
                    },
                    Parameters = Set(renderer.Parameters, DrawLevels.RendererParameterId, "string", "[[0],[0],[0],[0],[0]]")
                };
            }
            draw = draw with
            {
                ChildGraph = draw.ChildGraph! with
                {
                    Nodes = draw.ChildGraph.Nodes.Select(node => DrawOrder.IsRenderer(node.Kind) ? Renderer(node) : node).ToArray()
                }
            };
            var read = Make(InstanceMatrixLowering.KindName);
            var group = Node(GraphNodeKind.SpawnableGroup,
                new GraphSnapshot([read, draw], [new(read.Id, draw.Id, "drawMatrix", "value")])) with { Name = name };
            nodes.Add(group);
            if (position is null)
            {
                edges.Add(new(sequence.Id, group.Id, "spawn", $"then_{branch++}"));
                return;
            }
            var place = Make("Transform", Value("position", "vector3", position), Value("scale", "vector3", new[] { scale, scale, scale }));
            if (!launched)
            {
                nodes.Add(place);
                edges.Add(new(sequence.Id, group.Id, "spawn", $"then_{branch++}"));
                edges.Add(new(place.Id, group.Id, InstanceMatrixLowering.PortId, "value"));
                return;
            }
            var output = Make(SpawnInputMatrixLowering.OutputKindName);
            var launch = Node(GraphNodeKind.SpawnableGroup, new GraphSnapshot(
                [Make("LifeTime", Value("seconds", "float", 0.02)), place, output], [new(place.Id, output.Id, "a", "value")])) with { Name = "Launch" };
            nodes.Add(launch);
            edges.Add(new(sequence.Id, launch.Id, "spawn", $"then_{branch++}"));
            edges.Add(new(launch.Id, group.Id, "spawn", "destroy"));
            edges.Add(new(launch.Id, group.Id, InstanceMatrixLowering.PortId, SpawnableGroupSchema.OutputPortId(output.Id)));
        }
        Instance("Here", 1, [1, 0, 0, 1], null, 1);
        Instance("There", 4, [0, 1, 0, 1], [3.0, 0.0, 30.0], 1, launched: true);
        var near = new LodTierBands(null, [20]);
        var document = new GraphSnapshot(nodes, edges)
        {
            AutoDestroyWhenIdle = false,
            LodLevels = new ScopeLodLevels(DrawLevels.DefaultHysteresis, [near, near, near, near, near])
        };
        var package = SpawnableGroupPackage.Compile(RibbonTestGraphs.Direct(document));
        Require(package.Templates.Count(template => template.InstanceMatrixInput is not null) == 2,
            $"{InstanceLodFixture}: both instances carry their Instance Matrix rows.");
        File.WriteAllBytes(Path.Combine(directory, InstanceLodFixture), SpawnableGroupPackageBinary.Serialize(package));
    }
}
