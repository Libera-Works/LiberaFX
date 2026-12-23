using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;

namespace LiberaFx.Services.Assets;

/// <summary>#359: what reads a custom attribute of a particle outside its stages: Render Graphs, materials and Particle Fields.</summary>
public static class ParticleAttributeReaders
{
    /// <summary>The name of one card that reads the attribute, or null. <paramref name="link"/> is how a material link names it.</summary>
    public static string? First(GraphSnapshot root, GraphNodeSnapshot particle, string attribute, string link)
    {
        bool InRenderGraph(GraphSnapshot graph) => graph.Nodes.Any(node => RenderParticleCustomSchema.Is(node.Kind) && RenderParticleCustomSchema.Name(node.Parameters) == attribute ||
            node.ChildGraph is { } child && InRenderGraph(child));
        foreach (var card in particle.ChildGraph?.Nodes ?? [])
        {
            if (CpuParticleSchema.IsStage(card.Kind)) continue;
            if (card.ChildGraph is { } graph && InRenderGraph(graph)) return card.Name;
            var links = ParticleMaterialBindings.ReadAll(card.Parameters);
            if (links.Any(item => item.Attribute == link)) return card.Name;
            // A parameter without a link takes the attribute of its own name.
            if (ParticleMaterialBindingAuthoring.Resolve(root, card.Id) is { } context &&
                context.Parameters.Any(parameter => parameter.Name == attribute && links.All(item => item.ParameterId != parameter.Id))) return card.Name;
        }
        string? Field(GraphSnapshot graph) => graph.Nodes.Select(node => node.Kind.Value == WorldFieldTable.GatherKind && Text(node, "attribute") == attribute &&
            Text(node, "system") == particle.Name ? node.Name : node.ChildGraph is { } child ? Field(child) : null).FirstOrDefault(name => name is not null);
        return Field(root);
    }

    private static string? Text(GraphNodeSnapshot node, string id) =>
        node.Parameters?.FirstOrDefault(parameter => parameter.Id == id)?.Value is { ValueKind: System.Text.Json.JsonValueKind.String } value ? value.GetString() : null;
}
