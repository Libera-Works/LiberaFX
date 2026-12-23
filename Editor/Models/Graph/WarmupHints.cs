using LiberaFx.Services.Gpu;

namespace LiberaFx.Models.Graph;

/// <summary>#419: what the Problems list says about a warm-up: what it does not reach, and where one is typed that nothing runs.</summary>
internal static class WarmupHints
{
    public const string GpuText = "Warmup.OnGpu", GroupText = "Warmup.Group", EffectNodeText = "Warmup.EffectNode";

    /// <param name="level">The graph that is shown.</param>
    /// <param name="effectWarmup">The Effect Warmup of the document in seconds.</param>
    public static IEnumerable<(Guid NodeId, string TextKey)> Of(GraphSnapshot level, double effectWarmup)
    {
        foreach (var node in level.Nodes)
        {
            if (effectWarmup > 0 && HoldsGpu(node)) yield return (node.Id, GpuText);
            if (node.Kind == GraphNodeKind.SpawnableGroup && node.ChildGraph?.WarmupTime > 0)
                yield return (node.Id, EffectNodeSchema.Read(node) is null ? GroupText : EffectNodeText);
        }
    }

    private static bool HoldsGpu(GraphNodeSnapshot node) =>
        GpuParticleEditorService.IsGpu(node.Kind) || GpuParticleEditorService.IsFluid(node.Kind) || node.ChildGraph?.Nodes.Any(HoldsGpu) == true;
}
