using LiberaFx.Models.Graph;

namespace LiberaFx.Tests;

internal static partial class MaterialParameterFixtures
{
    /// <summary>#527: one effect per kind of renderer whose material reads its only parameter, "Custom0", from the particle. The last GPU ones
    /// have no saved link: they find the attribute by its name.</summary>
    internal static IEnumerable<(string Name, GraphSnapshot Graph)> WithParticleValue(ProceduralRecipe recipe)
    {
        var custom = GpuAttribute(new("Custom0", LiberaFx.Converter.Gpu.GpuType.Float));
        foreach (var renderer in new[] { "cpu-sprite", "cpu-model", "gpu-sprite", "gpu-model" })
            yield return (renderer, RendererGraph(renderer, recipe, Link(recipe, renderer.StartsWith("gpu", StringComparison.Ordinal) ? custom : ParticleAttributeFixtures.Pin(Custom), 0)));
        foreach (var engine in new[] { "cpu", "gpu" })
            yield return (engine + "-ribbon", Linked(RibbonGraph(engine, "TopologyChain", recipe), recipe));
        foreach (var renderer in new[] { "gpu-sprite", "gpu-model" })
            yield return (renderer + " by name", RendererGraph(renderer, recipe));
    }
}
