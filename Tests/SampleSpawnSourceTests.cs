using System.Text.Json;
using LiberaFx.Models.Graph;
using LiberaFx.Converter.Cpu;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.Project;
using LiberaFx.Services.Samples;

namespace LiberaFx.Tests;

/// <summary>
/// Every particle system in the built-in samples has a spawn source: its Emission stage (static rate or burst above 0,
/// or a graph that decides at run time), and every compiled GPU program has a spawn rate or a burst binding, since a
/// GPU program has no initial burst of its own (cpu-particles.md#emission-host-graph). Also: the package compiler gives
/// a particle without its Emission stage the one the editor builds on load, so its burst is not lost.
/// </summary>
internal static class SampleSpawnSourceTests
{
    public static void Run()
    {
        var checkedSystems = 0;
        foreach (var name in ParticleSamples.Names) checkedSystems += Verify(name, ParticleSamples.Create(name));
        foreach (var name in GameEffectTemplates.Names)
            checkedSystems += Verify("GameEffect" + name, GameEffectTemplates.Create(name, GameEffectTemplates.DefaultDuration(name)));
        checkedSystems += Verify("Fireworks (writer)", FireworksSample.Create());
        foreach (var file in Directory.EnumerateFiles(Path.Combine("Editor", "Assets", "Samples"), "*.lfxproj"))
        {
            using var stream = File.OpenRead(file);
            var loaded = Task.Run(() => ProjectDocumentReader.LoadAsync(stream)).GetAwaiter().GetResult();
            checkedSystems += Verify(Path.GetFileName(file), loaded.Graph);
        }
        Require(checkedSystems > 50, "The samples were not found (run from the repository root).");
        Console.WriteLine($"Spawn sources: {checkedSystems} particle systems checked.");
        MissingEmissionKeepsBurst();
        Console.WriteLine("Sample spawn source tests passed.");
    }

    // MorphFixtures.GpuPointSetMorph as older programmatic graphs built it: no Emission stage, the burst only in the GPU state.
    private static void MissingEmissionKeepsBurst()
    {
        var graph = ParticleSamples.Place(MorphFixtures.GpuPointSetMorph(), "GpuPointSetMorph");
        var gpu = graph.Nodes.Single(n => GpuParticleEditorService.IsGpu(n.Kind));
        Require(ParticleEmission.Stage(gpu.ChildGraph) is not null, "GpuPointSetMorph must carry its Emission stage.");
        var bare = gpu with { ChildGraph = gpu.ChildGraph! with { Nodes = gpu.ChildGraph.Nodes.Where(n => !ParticleEmission.IsStage(n.Kind)).ToArray() } };
        Require(GpuParticleEditorService.ReadState(bare).Program.InitialBurst == 4096, "The GPU state must still carry the 4,096 burst.");
        graph = graph with { Nodes = graph.Nodes.Select(n => n.Id == gpu.Id ? bare : n).ToArray() };
        Require(SpawnableGroupPackage.MissingEmission(graph), "The stripped graph must lack its Emission stage.");
        var package = SpawnableGroupPackage.Compile(graph);
        Require(Unspawned(package.RootGpuPrograms, package.RootRenderConfiguration).Count == 0,
            "A GPU particle without an Emission stage must keep its initial burst as an Emission burst.");
    }

    private static int Verify(string name, GraphSnapshot graph)
    {
        var count = 0;
        void Visit(GraphSnapshot scope)
        {
            foreach (var node in scope.Nodes)
            {
                if (ParticleEmission.IsContainer(node.Kind) &&
                    !(GpuParticleEditorService.IsGpu(node.Kind) && GpuParticleEditorService.ReadState(node).IsFluid))
                {
                    count++;
                    Require(ParticleEmission.Stage(node.ChildGraph) is not null, $"{name}: '{node.Name}' has no Emission stage.");
                    if (ParticleEmission.TryStaticDefaults(node.ChildGraph, out var rate, out var burst))
                        Require(rate > 0 || burst > 0, $"{name}: '{node.Name}' emits nothing (rate 0, burst 0).");
                }
                if (node.ChildGraph is { } child) Visit(child);
            }
        }
        // What the editor and the package compiler see (the document reader adds a missing Emission stage).
        Visit(ParticleEmission.Complete(graph));
        var package = SpawnableGroupPackage.Compile(graph);
        var missing = Unspawned(package.RootGpuPrograms, package.RootRenderConfiguration)
            .Concat(package.Templates.SelectMany(t => Unspawned(t.GpuPrograms, t.RenderConfiguration))).ToArray();
        Require(missing.Length == 0, $"{name}: GPU program(s) {string.Join(", ", missing)} have no spawn rate and no burst binding.");
        return count;
    }

    // GPU particle programs that can never spawn: no static or dynamic rate and no Emission burst binding.
    private static List<Guid> Unspawned(byte[] gpuPrograms, byte[] renderConfiguration)
    {
        var result = new List<Guid>();
        if (gpuPrograms.Length == 0) return result;
        using var gpu = JsonDocument.Parse(gpuPrograms);
        if (!gpu.RootElement.TryGetProperty("programs", out var programs)) return result;
        var bursts = new HashSet<Guid>();
        if (renderConfiguration.Length != 0)
        {
            using var render = JsonDocument.Parse(renderConfiguration);
            if (render.RootElement.TryGetProperty("gpuBurstTriggers", out var triggers))
                foreach (var trigger in triggers.EnumerateArray()) bursts.Add(trigger.GetProperty("nodeId").GetGuid());
        }
        foreach (var program in programs.EnumerateArray())
        {
            var id = program.GetProperty("nodeId").GetGuid();
            var metadata = program.GetProperty("delivery").GetProperty("metadata");
            var rate = metadata.TryGetProperty("spawnRate", out var value) && value.ValueKind == JsonValueKind.Number ? value.GetDouble() : 0;
            var dynamic = metadata.TryGetProperty("dynamicSpawnRate", out var flag) && flag.ValueKind == JsonValueKind.True;
            if (rate <= 0 && !dynamic && !bursts.Contains(id)) result.Add(id);
        }
        return result;
    }

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }
}
