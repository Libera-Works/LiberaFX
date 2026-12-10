namespace LiberaFx.Models.Graph;

/// <summary>A renderer's card in one place it can be added: the stored node name and its translation key.</summary>
public sealed record RendererCard(string Name, string? DisplayNameKey);

/// <summary>Places a renderer card can be added: a CPU particle, a GPU particle or a Direct Draw.</summary>
public static class RendererCardContext
{
    public const string CpuParticle = "cpuParticle";
    public const string GpuParticle = "gpuParticle";
    public const string DirectDraw = "directDraw";
    public static readonly IReadOnlySet<string> All = new HashSet<string>(StringComparer.Ordinal) { CpuParticle, GpuParticle, DirectDraw };

    /// <summary>
    /// The renderers + Add Renderer offers in a CPU particle or a Direct Draw: every definition that declares a
    /// card for <paramref name="context"/> (project-defined renderers included), and nothing else. Sprite first,
    /// Ribbon last, the rest by their card label.
    /// </summary>
    public static IReadOnlyList<GraphNodeDefinition> Offered(IEnumerable<GraphNodeDefinition> available, string context,
        Func<RendererCard, string> label) =>
        available
            .Concat(GraphNodeDefinition.Find(TopologyLayer.DrawKind) is { } ribbon ? [ribbon] : [])
            .DistinctBy(definition => definition.Kind)
            .Where(definition => definition.Card(context) is not null)
            .OrderBy(definition => definition.TypeName == "CpuParticleSpriteDraw" ? 0 :
                CpuParticleSchema.IsRibbonRenderer(definition.Kind) ? 3 : 2)
            .ThenBy(definition => label(definition.Card(context)!), StringComparer.CurrentCultureIgnoreCase)
            .ToArray();
}
