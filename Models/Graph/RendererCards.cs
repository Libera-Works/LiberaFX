namespace LiberaFx.Models.Graph;

/// <summary>
/// A renderer's card in one place it can be added: the stored node name, its translation key and the Target kinds
/// it may sit under (rendererCards.*.targets: framebuffer, renderTexture; post-process.md §1.2). Without a list a
/// card sits under the Framebuffer only.
/// </summary>
public sealed record RendererCard(string Name, string? DisplayNameKey)
{
    public IReadOnlyList<string> Targets { get; init; } = [RenderTargets.Framebuffer];
    public bool Accepts(string targetKind) => Targets.Contains(targetKind, StringComparer.Ordinal);
}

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
    /// Ribbon last, the rest by their card label. With <paramref name="targetKind"/>, only the cards that Target
    /// can take (#121: a menu offers only what is usable there).
    /// </summary>
    public static IReadOnlyList<GraphNodeDefinition> Offered(IEnumerable<GraphNodeDefinition> available, string context,
        Func<RendererCard, string> label, string targetKind = RenderTargets.Framebuffer) =>
        available
            .Concat(GraphNodeDefinition.Find(TopologyLayer.DrawKind) is { } ribbon ? [ribbon] : [])
            .DistinctBy(definition => definition.Kind)
            .Where(definition => definition.Card(context)?.Accepts(targetKind) == true)
            .OrderBy(definition => definition.TypeName is "CpuParticleSpriteDraw" or "GpuParticleSpriteRenderer" ? 0 :
                CpuParticleSchema.IsRibbonRenderer(definition.Kind) ? 3 : 2)
            .ThenBy(definition => label(definition.Card(context)!), StringComparer.CurrentCultureIgnoreCase)
            .ToArray();
}
