using System.Text.Json;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Compilation;

namespace LiberaFx.Tests;

// #168 Sort Mode (docs/design/particle-sort.md): the sortMode parameter on the CPU Sprite and Model renderers (not yet on
// the GPU cards), the package's "sortMode" next to "target" (absent for None) and the compile error for an unknown mode.
public static class ParticleSortTests
{
    public static void Run()
    {
        RenderTargets.ResetCurrent();
        foreach (var kind in new[] { "CpuParticleSpriteDraw", "CpuParticleModelDraw" })
        {
            var parameter = GraphNodeDefinition.All.Single(definition => definition.TypeName == kind).Parameters.SingleOrDefault(item => item.Id == ParticleSort.ParameterId);
            Require(parameter is { Type: "string" } && parameter.DefaultValue.GetString() == ParticleSort.None &&
                parameter.Editor?.Choices?.Select(choice => choice.Value).SequenceEqual(ParticleSort.Modes) == true &&
                parameter.Editor.Choices.All(choice => !string.IsNullOrEmpty(choice.DisplayNameKey)),
                $"{kind} offers Sort Mode with every mode.");
        }
        foreach (var kind in new[] { "GpuParticleSpriteRenderer", "GpuParticleModelRenderer", "CpuParticleMetaballRenderer", "CpuParticleRibbonRenderer" })
            Require(GraphNodeDefinition.All.Single(definition => definition.TypeName == kind).Parameters.All(item => item.Id != ParticleSort.ParameterId),
                $"{kind} has no Sort Mode (GPU sort not dispatched yet; metaballs and ribbons are not per-particle quads).");

        var cpu = RenderTargetTests.CpuSample(out _, null, material: false);
        string Config(GraphSnapshot graph) => System.Text.Encoding.UTF8.GetString(
            SpawnableGroupPackage.Compile(RibbonTestGraphs.Direct(graph)).RootRenderConfiguration);
        Require(!Config(cpu).Contains("\"sortMode\"", StringComparison.Ordinal), "None writes no sortMode.");
        foreach (var (mode, name) in new[] { ("ViewDepth", "viewDepth"), ("Distance", "distance"), ("OldestFirst", "oldestFirst"),
                     ("YoungestFirst", "youngestFirst") })
            Require(Config(WithSort(cpu, mode)).Contains($"\"sortMode\":\"{name}\"", StringComparison.Ordinal), $"{mode} reaches the package.");
        try
        {
            Config(WithSort(cpu, "Random"));
            throw new InvalidOperationException("An unknown sort mode compiled.");
        }
        catch (InvalidDataException error) when (error.Message.Contains("sort mode", StringComparison.Ordinal)) { }
        Require(ParticleSort.Number(null) == 0 && ParticleSort.Number("viewDepth") == 1 && ParticleSort.Number("youngestFirst") == 4,
            "Mode numbers follow Core (liberafx/LbParticleSort.h).");
        Console.WriteLine("Particle sort: Sort Mode on the CPU Sprite / Model renderers, the package's sortMode and its validation passed.");
    }

    private static GraphSnapshot WithSort(GraphSnapshot graph, string mode)
    {
        GraphSnapshot Visit(GraphSnapshot g) => g with
        {
            Nodes = g.Nodes.Select(node => GraphNodeDefinition.Find(node.Kind)?.Parameters.Any(p => p.Id == ParticleSort.ParameterId) == true
                ? node with
                {
                    Parameters = [.. (node.Parameters ?? []).Where(p => p.Id != ParticleSort.ParameterId),
                        new NodeParameterSnapshot(ParticleSort.ParameterId, "string", JsonSerializer.SerializeToElement(mode))]
                }
                : node.ChildGraph is { } child ? node with { ChildGraph = Visit(child) } : node).ToArray()
        };
        return Visit(graph);
    }

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }
}
