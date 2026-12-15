using System.Text.Json;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Compilation;

namespace LiberaFx.Tests;

// #146/#185 engine fixture for quality and LOD per view (docs/design/quality-lod.md §7), written by
// --draw-order-fixtures next to the draw order fixtures.
public static partial class DrawOrderTests
{
    /// <summary>
    /// quality-lod.lfxp: three 1 m Direct Draw sprites side by side along effect X at the owner (x −1.2, 0, +1.2):
    /// red "All" draws at every tier and distance; green "High" draws from Medium up (never on Low); blue "Near" draws
    /// on High and above only in band 0 (closer than 20 m). Engine tests look from 5 m and 30 m: on High the near view
    /// sees red, green and blue, the far view red and green; on Low both see red only.
    /// </summary>
    public const string QualityLodFixture = "quality-lod.lfxp";

    private static void WriteQualityLodFixture(string directory)
    {
        GraphNodeSnapshot Make(string typeName, params NodeParameterSnapshot[] parameters)
        {
            var definition = GraphNodeDefinition.All.Single(item => item.Namespace == "LiberaFx" && item.TypeName == typeName);
            return new(Guid.NewGuid(), definition.Kind, definition.Name, 0, 0, definition.PortType, definition.PortCategory,
                Parameters: parameters.Length == 0 ? null : parameters);
        }
        NodeParameterSnapshot Value<T>(string id, string type, T value) => new(id, type, JsonSerializer.SerializeToElement(value));
        var owner = Make("OwnerMatrix");
        var nodes = new List<GraphNodeSnapshot> { owner };
        var edges = new List<GraphConnectionSnapshot>();
        void Sprite(string name, double x, double[] color, string levels)
        {
            var draw = Node(DirectDrawSchema.Kind, CpuParticleSchema.CreateChild(DirectDrawSchema.Kind)) with { Name = name };
            var tint = Make("Color", Value("value", "color", color));
            var size = Make("FloatX2", Value("value", "vector2", new[] { 1.0, 1.0 }));
            GraphNodeSnapshot Renderer(GraphNodeSnapshot renderer)
            {
                var graph = renderer.ChildGraph!;
                var output = graph.Nodes.Single(node => node.Kind.Value == RenderGraphSchema.OutputKind);
                return renderer with
                {
                    ChildGraph = graph with
                    {
                        Nodes = [.. graph.Nodes, tint, size],
                        Connections = [.. graph.Connections.Where(edge => edge.TargetNodeId != output.Id ||
                            (edge.TargetPortId != "color" && edge.TargetPortId != "size")),
                            new(tint.Id, output.Id, "color"), new(size.Id, output.Id, "size")]
                    },
                    Parameters = Set(renderer.Parameters, DrawLevels.RendererParameterId, "string", levels)
                };
            }
            draw = draw with
            {
                ChildGraph = draw.ChildGraph! with
                {
                    Nodes = draw.ChildGraph.Nodes.Select(node => DrawOrder.IsRenderer(node.Kind) ? Renderer(node) : node).ToArray()
                }
            };
            var local = Make("MatrixCompose", Value("row0", "vector4", new[] { 1.0, 0.0, 0.0, x }));
            var placed = Make("MatrixMultiply");
            nodes.AddRange([local, placed, draw]);
            edges.AddRange([new(owner.Id, placed.Id, "parent", "value"), new(local.Id, placed.Id, "local", "value"),
                new(placed.Id, draw.Id, "drawMatrix", "value")]);
        }
        Sprite("All", -1.2, [1, 0, 0, 1], "");
        Sprite("High", 0, [0, 1, 0, 1], "[false,true,true,true,true]");
        Sprite("Near", 1.2, [0, 0, 1, 1], "[false,false,[0],[0],[0]]");
        var near = new LodTierBands(null, [20]);
        var graph = new GraphSnapshot(nodes, edges)
        {
            AutoDestroyWhenIdle = false,
            LodLevels = new ScopeLodLevels(DrawLevels.DefaultHysteresis, [LodTierBands.None, LodTierBands.None, near, near, near])
        };
        var package = SpawnableGroupPackage.Compile(RibbonTestGraphs.Direct(graph));
        using var render = JsonDocument.Parse(package.RootRenderConfiguration);
        Require(render.RootElement.GetProperty(DrawLevelsLowering.Property).GetProperty("entries").GetArrayLength() == 2,
            $"{QualityLodFixture} has two LOD entries.");
        File.WriteAllBytes(Path.Combine(directory, QualityLodFixture), SpawnableGroupPackageBinary.Serialize(package));
    }
}
