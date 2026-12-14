using System.Security.Cryptography;
using System.Text;
using LiberaFx.Models.Graph;

namespace LiberaFx.Tests;

/// <summary>
/// #155: test graphs write a ribbon as its card next to the producers; an Effect Graph holds it as a Direct Draw with a
/// Direct Ribbon Renderer card. <see cref="Direct"/> authors each Ribbon renderer standing in a scope that way: the
/// card (same id, parameters and Render Graph) moves into its own Direct Draw, its Points wire goes to the Direct
/// Draw's Points pin for the card, its Draw Matrix to the Direct Draw's, its Procedural Material through a Particle
/// Input Material and its other inputs to the Direct Draw's pins for the card. Compilation draws the card from the Direct Draw's scope again (RibbonRendererSchema.Lift), so the
/// package keeps the card's id.
/// </summary>
internal static class RibbonTestGraphs
{
    public static GraphSnapshot Direct(GraphSnapshot scope)
    {
        var nodes = new List<GraphNodeSnapshot>();
        var edges = scope.Connections.ToList();
        foreach (var node in scope.Nodes)
        {
            if (!RibbonRendererSchema.Is(node.Kind))
            {
                nodes.Add(node.ChildGraph is { } child && !RibbonRendererSchema.IsContainer(node.Kind) && !GraphLayers.IsLayer(node.Kind)
                    ? node with { ChildGraph = Direct(child) } : node);
                continue;
            }
            var definition = GraphNodeDefinition.Find(DirectDrawSchema.Kind)!;
            var direct = new GraphNodeSnapshot(Derived(node.Id, "direct"), definition.Kind, node.Name, node.X, node.Y,
                definition.PortType, definition.PortCategory, ChildGraph: new GraphSnapshot([], []));
            var card = node with { X = 720, Y = 80, ChildGraph = node.ChildGraph ?? LiberaFx.Services.Compilation.RibbonRendererCompiler.DefaultRenderGraph(node) };
            var childNodes = new List<GraphNodeSnapshot> { card };
            var childEdges = new List<GraphConnectionSnapshot>();
            foreach (var edge in edges.Where(edge => edge.TargetNodeId == node.Id).ToArray())
            {
                edges.Remove(edge);
                switch (edge.TargetPortId)
                {
                    case TopologyLayer.DrawPort:
                        edges.Add(edge with { TargetNodeId = direct.Id, TargetPortId = RibbonRendererSchema.PointsPin(card.Id) });
                        break;
                    case "drawMatrix":
                        edges.Add(edge with { TargetNodeId = direct.Id });
                        break;
                    case RendererInputs.MaterialPort:
                        var input = GraphNodeDefinition.Find(new GraphNodeKind("CpuParticleInputMaterial"))!;
                        var material = new GraphNodeSnapshot(Derived(node.Id, "material"), input.Kind, "Material", 360, 80,
                            input.PortType, input.PortCategory);
                        childNodes.Add(material);
                        childEdges.Add(new(material.Id, card.Id, RendererInputs.MaterialPort, "value"));
                        edges.Add(edge with { TargetNodeId = direct.Id, TargetPortId = CpuParticleSchema.PortId(material.Id) });
                        break;
                    default:
                        edges.Add(edge with { TargetNodeId = direct.Id, TargetPortId = RibbonRendererSchema.InputPin(card.Id, edge.TargetPortId!) });
                        break;
                }
            }
            nodes.Add(direct with { ChildGraph = new GraphSnapshot(childNodes, childEdges) });
        }
        return scope with { Nodes = nodes, Connections = edges };
    }

    private static Guid Derived(Guid id, string role) =>
        new(SHA256.HashData(Encoding.UTF8.GetBytes($"LiberaFx.Tests.ribbon:{id:D}:{role}")).AsSpan(0, 16));
}
