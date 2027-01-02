using System.Security.Cryptography;
using System.Text;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Gpu;

namespace LiberaFx.Converter.Cpu;

/// <summary>
/// #647 (docs/design/plain-material.md): a Sprite or Metaball Renderer with nothing on its Material pin gets a plain Procedural Material, so every
/// engine draws it as one with a material. The cards of a graph share it. Ribbons get theirs in <see cref="RibbonRendererSchema.Lift(GraphSnapshot)"/>;
/// a decal without a material is the engine's own. Running it again changes nothing.
/// </summary>
internal static class PlainMaterials
{
    public static GraphSnapshot Lower(GraphSnapshot graph) => Lower(graph, Guid.Empty);

    private static GraphSnapshot Lower(GraphSnapshot scope, Guid owner)
    {
        var plain = new Dictionary<string, GraphNodeSnapshot>(); // by what draws with them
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
                var name = GraphNodeDefinition.Find(card.Kind)?.TypeName;
                var metaball = name is "CpuParticleMetaballRenderer" or GpuRenderGraph.MetaballRendererName;
                if (!metaball && name is not ("CpuParticleSpriteDraw" or "GpuParticleSpriteRenderer")) continue;
                var pin = RendererInputs.OuterPin(child, card.Id, RendererInputs.MaterialPort);
                if (pin is null)
                {
                    var (inputs, edges) = RendererInputs.Create(card, port => Id(card.Id, port));
                    child = child! with { Nodes = [.. child.Nodes, .. inputs], Connections = [.. child.Connections, .. edges] };
                    pin = RendererInputs.OuterPin(child, card.Id, RendererInputs.MaterialPort)!;
                }
                else if (scope.Connections.Any(edge => edge.TargetNodeId == node.Id && edge.TargetPortId == pin)) continue;
                var look = metaball ? "metaball" : RenderTargets.Slot(card) is null ? "sprite" : "slot sprite";
                if (!plain.TryGetValue(look, out var material))
                    plain.Add(look, material = Material(Id(owner, look), look, node));
                wires.Add(new(material.Id, node.Id, pin, "value"));
            }
            return ReferenceEquals(child, node.ChildGraph) ? node : node with { ChildGraph = child };
        }).ToArray();
        var connections = gone.Count == 0 ? scope.Connections : [.. scope.Connections.Where(edge => !gone.Contains(edge.TargetNodeId + edge.TargetPortId))];
        return scope with { Nodes = plain.Count == 0 ? nodes : [.. nodes, .. plain.Values], Connections = plain.Count == 0 ? connections : [.. connections, .. wires] };
    }

    // The engines multiply by the particle's colour, except a sprite that draws into a render target slot, where the material alone says what is
    // written. So a sprite is white, and in a slot it is the particle's colour. A metaball has a light from the camera that no lamp of the scene
    // changes, the same in every engine: 0.3 + 0.7 x how much the surface faces the camera.
    private static GraphNodeSnapshot Material(Guid id, string look, GraphNodeSnapshot beside)
    {
        var definition = GraphNodeDefinition.All.Single(item => ProceduralResourceSchema.Name(item.Kind) == "ProceduralMaterial");
        var recipe = ProceduralResourceSchema.Default("ProceduralMaterial") with { OutputChannels = null };
        if (look == "metaball")
        {
            var facing = ProceduralResourceSchema.CreatePixel(ProceduralResourceSchema.FresnelKind, 0) with { Id = Id(id, "facing"), Mode = 1 };
            facing.Values[0] = 1;
            var light = ProceduralResourceSchema.CreatePixel(ProceduralResourceSchema.RemapKind, 1) with { Id = Id(id, "light") };
            light.Values[2] = .3f;
            recipe = recipe with { Operations = [facing, light], OutputRegister = 2, Blend = "opaque", DoubleSided = false };
        }
        else recipe = recipe with { Operations = [ProceduralResourceSchema.CreatePixel(look == "sprite" ? 1u : (uint)PictureKind.ParticleColor, 0) with { Id = Id(id, "white") }], OutputRegister = 1 };
        return ProceduralGraph.WithRecipe(new(id, definition.Kind, "Plain " + look, beside.X - 240, beside.Y,
            definition.PortType, definition.PortCategory), recipe);
    }

    private static Guid Id(Guid owner, string role) =>
        new(SHA256.HashData(Encoding.UTF8.GetBytes($"LiberaFx.plain-material.v1:{owner:D}:{role}")).AsSpan(0, 16), true);
}
