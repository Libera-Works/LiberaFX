using LiberaFx.Models.Graph;

namespace LiberaFx.Services.Samples;

public static partial class ParticleSamples
{
    /// <summary>#150 (docs/site/light-renderer.md): the glowing trails of CpuGlowTrails whose heads light the floor and what stands near.</summary>
    public const string CpuTrailLights = "CpuTrailLights";

    private static GraphSnapshot TrailLights()
    {
        var graph = GlowTrails("CpuGlowTrails");
        var heads = graph.Nodes.Single(node => node.ChildGraph?.Nodes.Any(child => child.Kind.Value == RibbonRendererSchema.CpuKindName) == true);
        var definition = GraphNodeDefinition.All.Single(item => item.TypeName == LightRenderer.TypeName);
        var card = RenderGraphSchema.WithDefault(new GraphNodeSnapshot(Guid.NewGuid(), definition.Kind, "Light of the heads", 0, 0,
            definition.PortType, definition.PortCategory));
        // The heads' colour is bright already (3, 2.4, 1.2); a small radius keeps each light near its head.
        card = RenderOutput(RenderOutput(card, "brightness", .35), "radius", 2);
        // No sprite on the heads until #420: Core refuses a second card of the same system in "cpuParticles", and the light is one.
        var sprite = heads.ChildGraph!.Nodes.Single(node => node.Kind.Value == "CpuParticleSpriteDraw").Id;
        var lit = heads with
        {
            ChildGraph = heads.ChildGraph with
            {
                Nodes = [.. heads.ChildGraph.Nodes.Where(node => node.Id != sprite), card],
                Connections = [.. heads.ChildGraph.Connections.Where(edge => edge.SourceNodeId != sprite && edge.TargetNodeId != sprite)]
            }
        };
        return graph with
        {
            Nodes = [.. graph.Nodes.Select(node => node.Id == heads.Id ? lit : node.Kind.Value == "Comment"
                ? node with { Parameters = [.. node.Parameters!.Select(item => item.Id == "text"
                    ? item with { Value = System.Text.Json.JsonSerializer.SerializeToElement(TrailLightsNote) } : item)] } : node)]
        };

        static GraphNodeSnapshot RenderOutput(GraphNodeSnapshot renderer, string port, double value)
        {
            var child = renderer.ChildGraph!;
            var output = child.Nodes.Single(node => node.Kind.Value == RenderGraphSchema.OutputKind);
            var number = GraphNodeDefinition.All.Single(item => item.TypeName == "Float");
            var node = new GraphNodeSnapshot(Guid.NewGuid(), number.Kind, port, 0, 0, number.PortType, number.PortCategory,
                Parameters: [new("value", "float", System.Text.Json.JsonSerializer.SerializeToElement(value))]);
            return renderer with
            {
                ChildGraph = child with
                {
                    Nodes = [.. child.Nodes, node],
                    Connections = [.. child.Connections.Where(edge => edge.TargetNodeId != output.Id || edge.TargetPortId != port), new(node.Id, output.Id, port)]
                }
            };
        }
    }

    private const string TrailLightsNote = "CpuTrailLights · CPU Light Renderer\n" +
        "The six heads of the glowing trails light the scene around them. The Light Renderer stands beside the heads' other renderers; its " +
        "Render Graph takes their position and colour, with Brightness 0.35 and Radius 2 m. Put the effect near a floor or a wall to see it. " +
        "There are no shadows, and the light goes through walls.\n" +
        "光る軌跡の 6 つの頭が、まわりのシーンを照らします。Light Renderer は、頭のほかのレンダラーと並べて置いてあります。Render Graph は頭の位置と色を使い、" +
        "明るさは 0.35、半径は 2 m です。床や壁の近くに置くと、照らされるのが見えます。影は出ません。光は壁を通り抜けます。";
}
