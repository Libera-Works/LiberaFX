using System.Security.Cryptography;
using System.Text;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Gpu;

namespace LiberaFx.Converter.Cpu;

/// <summary>
/// #647 (docs/design/plain-material.md): a Sprite Renderer with nothing on its Material pin gets a plain Procedural Material, so every
/// engine draws it as one with a material. The cards of a graph share it. Ribbons get theirs in <see cref="RibbonRendererSchema.Lift(GraphSnapshot)"/>;
/// a decal without a material is the engine's own. Running it again changes nothing.
/// </summary>
internal static class PlainMaterials
{
    public static GraphSnapshot Lower(GraphSnapshot graph) => Lower(graph, Guid.Empty);

    private static GraphSnapshot Lower(GraphSnapshot scope, Guid owner)
    {
        GraphNodeSnapshot? plain = null;
        var wires = new List<GraphConnectionSnapshot>();
        var gone = new HashSet<string>(); // the pins of cards that are in an old project no more
        var nodes = scope.Nodes.Select(node =>
        {
            var gpu = GpuParticleEditorService.IsGpu(node.Kind);
            if (!gpu && !CpuParticleSchema.IsContainer(node.Kind))
                return node.ChildGraph is { } nested ? node with { ChildGraph = Lower(nested, node.Id) } : node;
            var child = gpu ? GpuRenderGraph.Synchronize(node.ChildGraph, GpuParticleEditorService.ReadState(node), node.Id) : node.ChildGraph;
            if (!ReferenceEquals(child, node.ChildGraph))
                gone.UnionWith((node.ChildGraph?.Nodes ?? []).Where(input => child!.Nodes.All(kept => kept.Id != input.Id)).Select(input => node.Id + CpuParticleSchema.PortId(input.Id)));
            foreach (var card in child?.Nodes ?? [])
            {
                if (GraphNodeDefinition.Find(card.Kind)?.TypeName is not ("CpuParticleSpriteDraw" or "GpuParticleSpriteRenderer")) continue;
                var pin = RendererInputs.OuterPin(child, card.Id, RendererInputs.MaterialPort);
                if (pin is null)
                {
                    var (inputs, edges) = RendererInputs.Create(card, port => Id(card.Id, port));
                    child = child! with { Nodes = [.. child.Nodes, .. inputs], Connections = [.. child.Connections, .. edges] };
                    pin = RendererInputs.OuterPin(child, card.Id, RendererInputs.MaterialPort)!;
                }
                else if (scope.Connections.Any(edge => edge.TargetNodeId == node.Id && edge.TargetPortId == pin)) continue;
                plain ??= White(Id(owner, "sprite"), node);
                wires.Add(new(plain.Id, node.Id, pin, "value"));
            }
            return ReferenceEquals(child, node.ChildGraph) ? node : node with { ChildGraph = child };
        }).ToArray();
        var connections = gone.Count == 0 ? scope.Connections : [.. scope.Connections.Where(edge => !gone.Contains(edge.TargetNodeId + edge.TargetPortId))];
        return scope with { Nodes = plain is null ? nodes : [.. nodes, plain], Connections = plain is null ? connections : [.. connections, .. wires] };
    }

    // White: the engines multiply by the particle's colour.
    private static GraphNodeSnapshot White(Guid id, GraphNodeSnapshot beside)
    {
        var definition = GraphNodeDefinition.All.Single(item => ProceduralResourceSchema.Name(item.Kind) == "ProceduralMaterial");
        return ProceduralGraph.WithRecipe(new(id, definition.Kind, "Plain sprite", beside.X - 240, beside.Y, definition.PortType, definition.PortCategory),
            ProceduralResourceSchema.Default("ProceduralMaterial") with
            {
                Operations = [ProceduralResourceSchema.CreatePixel(1, 0) with { Id = Id(id, "white") }], OutputRegister = 1, OutputChannels = null
            });
    }

    private static Guid Id(Guid owner, string role) =>
        new(SHA256.HashData(Encoding.UTF8.GetBytes($"LiberaFx.plain-material.v1:{owner:D}:{role}")).AsSpan(0, 16), true);
}
