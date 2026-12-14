using System.Text.Json;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Compilation;

namespace LiberaFx.Tests;

// #168 Sort Mode (docs/design/particle-sort.md): the sortMode parameter on the CPU and GPU Sprite and Model renderers, the
// package's "sortMode" (CPU draws and GPU renderer bindings; absent for None) and the compile error for an unknown mode.
// WriteFixture: the shared GPU sort cases every engine's sort dispatch must order exactly as the CPU twin does (#175).
public static class ParticleSortTests
{
    public static void Run()
    {
        RenderTargets.ResetCurrent();
        foreach (var kind in new[] { "CpuParticleSpriteDraw", "CpuParticleModelDraw", "GpuParticleSpriteRenderer", "GpuParticleModelRenderer" })
        {
            var parameter = GraphNodeDefinition.All.Single(definition => definition.TypeName == kind).Parameters.SingleOrDefault(item => item.Id == ParticleSort.ParameterId);
            Require(parameter is { Type: "string" } && parameter.DefaultValue.GetString() == ParticleSort.None &&
                parameter.Editor?.Choices?.Select(choice => choice.Value).SequenceEqual(ParticleSort.Modes) == true &&
                parameter.Editor.Choices.All(choice => !string.IsNullOrEmpty(choice.DisplayNameKey)),
                $"{kind} offers Sort Mode with every mode.");
        }
        foreach (var kind in new[] { "GpuParticleMetaballRenderer", "GpuParticleRibbonRenderer", "CpuParticleMetaballRenderer", "CpuParticleRibbonRenderer" })
            Require(GraphNodeDefinition.All.Single(definition => definition.TypeName == kind).Parameters.All(item => item.Id != ParticleSort.ParameterId),
                $"{kind} has no Sort Mode (metaballs and ribbons are not per-particle quads).");

        // GPU: the renderer binding carries the mode the engines dispatch the gpu-particle-sort kernels for.
        var gpuModel = GpuModelRendererTests.Sample(out _);
        JsonElement Binding(GraphSnapshot graph)
        {
            using var payload = JsonDocument.Parse(SpawnableGroupPackage.Compile(graph).RootGpuPrograms);
            return payload.RootElement.GetProperty("programs")[0].GetProperty("delivery").GetProperty("rendererBindings")[0].Clone();
        }
        Require(!Binding(gpuModel).TryGetProperty("sortMode", out _), "A GPU renderer without a Sort Mode writes none.");
        Require(Binding(WithSort(gpuModel, "ViewDepth")).GetProperty("sortMode").GetString() == "viewDepth",
            "A GPU Model Renderer's Sort Mode reaches its renderer binding.");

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
        Require(FixtureCases().All(item => item.Expected.Length == item.Capacity), "Every fixture case orders every slot.");
        Console.WriteLine("Particle sort: Sort Mode on the CPU and GPU Sprite / Model renderers, the package's sortMode and its validation passed.");
    }

    private sealed record SortCase(string Name, uint Mode, uint Capacity, uint Stride, uint PositionSlot, float[] Camera,
        float[] Particles, uint[] Alive, float[] Outputs, uint[] Expected);

    // Particles: positionAge, velocityLifetime, color, sizeRotation (floats) per slot; Alive the seedAlive.y word. Outputs
    // Stride floats per slot with the position at PositionSlot. Camera: position xyz, 0, forward xyz, 0 (effect space).
    private static IReadOnlyList<SortCase> FixtureCases()
    {
        var cases = new List<SortCase>();
        foreach (var (name, mode, capacity) in new[] { ("viewDepth", 1u, 37u), ("distance", 2u, 64u), ("oldestFirst", 3u, 5u),
                     ("youngestFirst", 4u, 300u) })
        {
            const uint stride = 7, positionSlot = 2;
            var random = new Random((int)(capacity * 31 + mode));
            var camera = new[] { 0.5f, -1.25f, 2f, 0f, 0f, 0.6f, 0.8f, 0f };
            var particles = new float[capacity * 16];
            var alive = new uint[capacity];
            var outputs = new float[capacity * stride];
            var keys = new uint[capacity];
            var live = new bool[capacity];
            for (var slot = 0u; slot < capacity; ++slot)
            {
                // Ages and positions on a coarse grid, so equal keys (the slot tie rule) occur.
                var age = random.Next(0, 6) * 0.25f;
                var position = new System.Numerics.Vector3(random.Next(-4, 5) * 0.5f, random.Next(-4, 5) * 0.5f, random.Next(-4, 5) * 0.5f);
                live[slot] = random.Next(0, 5) != 0;
                alive[slot] = live[slot] ? 1u : 0u;
                particles[slot * 16 + 3] = age;
                particles[slot * 16 + 7] = 4f;
                for (var lane = 0; lane < 3; ++lane) outputs[slot * stride + positionSlot + lane] = position[lane];
                outputs[slot * stride] = slot; // unrelated outputs around the position
                keys[slot] = LiberaGpu.Core.GpuParticleSort.Key(mode, position, age, new(camera[0], camera[1], camera[2]),
                    new(camera[4], camera[5], camera[6]));
            }
            cases.Add(new SortCase(name, mode, capacity, stride, positionSlot, camera, particles, alive, outputs,
                LiberaGpu.Core.GpuParticleSort.Order(keys, live)));
        }
        return cases;
    }

    /// <summary>gpu-particle-sort.json: the cases the engine checks feed their GPU sort dispatch (#175).</summary>
    public static void WriteFixture(string path)
    {
        var json = JsonSerializer.Serialize(new { cases = FixtureCases() }, new JsonSerializerOptions { PropertyNamingPolicy = JsonNamingPolicy.CamelCase });
        File.WriteAllText(path, json);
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
