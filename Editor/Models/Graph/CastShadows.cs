using System.Text.Json;

namespace LiberaFx.Models.Graph;

/// <summary>#647: Cast Shadows on the card of a Model Renderer or a Metaball Renderer, off unless the card says so.</summary>
public static class CastShadows
{
    public const string Parameter = "castShadows", BlendedKey = "RenderGraph.CastShadows.Blended";

    public static bool IsOn(GraphNodeSnapshot renderer) =>
        renderer.Parameters?.FirstOrDefault(item => item.Id == Parameter)?.Value.ValueKind == JsonValueKind.True;

    /// <summary>What a package says: with a Procedural Material that blends nothing casts a shadow.</summary>
    public static bool IsOn(GraphNodeSnapshot renderer, ProceduralRecipe? material) => IsOn(renderer) && !Blends(material);
    private static bool Blends(ProceduralRecipe? material) => material?.Blend is "alpha" or "additive";

    /// <summary>The nodes of this level with a renderer that should cast shadows with a material that cannot: Alpha and Additive throw none.</summary>
    public static IEnumerable<(Guid Node, string Renderer, string Material)> WithBlendedMaterial(GraphSnapshot level)
    {
        foreach (var holder in level.Nodes.Where(node => RendererInputs.IsHolder(node.Kind) && node.ChildGraph is not null))
            foreach (var card in holder.ChildGraph!.Nodes.Where(IsOn))
                if (RendererInputs.OuterPin(holder.ChildGraph, card.Id, RendererInputs.MaterialPort) is { } pin &&
                    level.Connections.FirstOrDefault(edge => edge.TargetNodeId == holder.Id && edge.TargetPortId == pin) is { } wire &&
                    level.Nodes.FirstOrDefault(node => node.Id == wire.SourceNodeId) is { } material && ProceduralResourceSchema.Name(material.Kind) == "ProceduralMaterial" &&
                    Blends(ProceduralResourceSchema.ReadEffective(material)))
                    yield return (holder.Id, card.Name, material.Name);
    }
}
