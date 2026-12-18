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
        uint GpuBits(GraphSnapshot graph) => Binding(graph).TryGetProperty("viewDependent", out var bits) ? bits.GetUInt32() : 0u;
        Require(GpuBits(WithSort(gpuModel, "ViewDepth")) == (GpuBits(gpuModel) | (uint)ViewDependence.Sort) &&
            (GpuBits(gpuModel) & (uint)ViewDependence.Sort) == 0,
            "A GPU renderer's View Depth sort makes its binding view-dependent (#285).");

        var cpu = RenderTargetTests.CpuSample(out _, null, material: false);
        string Config(GraphSnapshot graph) => System.Text.Encoding.UTF8.GetString(
            SpawnableGroupPackage.Compile(RibbonTestGraphs.Direct(graph)).RootRenderConfiguration);
        Require(!Config(cpu).Contains("\"sortMode\"", StringComparison.Ordinal), "None writes no sortMode.");
        foreach (var (mode, name) in new[] { ("ViewDepth", "viewDepth"), ("Distance", "distance"), ("OldestFirst", "oldestFirst"),
                     ("YoungestFirst", "youngestFirst") })
            Require(Config(WithSort(cpu, mode)).Contains($"\"sortMode\":\"{name}\"", StringComparison.Ordinal), $"{mode} reaches the package.");
        // #285: a View Depth / Distance sort makes the draw view-dependent (bit Sort); the age orders do not.
        uint ViewBits(GraphSnapshot graph)
        {
            using var config = JsonDocument.Parse(Config(graph));
            var draw = config.RootElement.GetProperty("cpuParticles").EnumerateArray()
                .First(item => item.TryGetProperty("sortMode", out _) || !item.TryGetProperty("kind", out var kind) ||
                    kind.GetString() != "ribbon");
            return draw.TryGetProperty("viewDependent", out var bits) ? bits.GetUInt32() : 0u;
        }
        var unsorted = ViewBits(cpu);
        Require((unsorted & (uint)ViewDependence.Sort) == 0, "An unsorted draw has no Sort view dependence.");
        Require(ViewBits(WithSort(cpu, "ViewDepth")) == (unsorted | (uint)ViewDependence.Sort) &&
            ViewBits(WithSort(cpu, "Distance")) == (unsorted | (uint)ViewDependence.Sort),
            "View Depth and Distance sorts add the Sort view dependence (#285).");
        Require(ViewBits(WithSort(cpu, "OldestFirst")) == unsorted && ViewBits(WithSort(cpu, "YoungestFirst")) == unsorted,
            "Age orders do not depend on the camera.");
        Require(ViewDependenceRules.Of([new(Guid.Empty, RenderGraphInputSource.ViewRow, 4, 0),
                new(Guid.Empty, RenderGraphInputSource.DrawRow, 4, 0), new(Guid.Empty, RenderGraphInputSource.ViewProjection, 4, 0),
                new(Guid.Empty, RenderGraphInputSource.LodFade, 4, 0)], "viewDepth", ribbonCameraFacing: true) ==
            (ViewDependence.ViewRows | ViewDependence.Projection | ViewDependence.LodFade | ViewDependence.Sort |
             ViewDependence.RibbonFacing) &&
            ViewDependenceRules.Of([new(Guid.Empty, RenderGraphInputSource.Particle, 3, 0)]) == ViewDependence.None,
            "Each view input maps to its view dependence bit; particle and draw inputs to none.");
        Require(ViewDependenceRules.Of([new(Guid.Empty, RenderGraphInputSource.ViewRow, 4, 0, Live: false)]) == ViewDependence.None,
            "A view input that reaches no Render Output slot adds no view dependence (#285).");
        // #285: a CPU renderer that reads the camera is evaluated per camera on the GPU; without a GPU form it is an error.
        GraphNodeSnapshot Renderer(string typeName)
        {
            var definition = GraphNodeDefinition.All.Single(item => item.TypeName == typeName);
            return RenderGraphSchema.WithDefault(new GraphNodeSnapshot(Guid.NewGuid(), definition.Kind, "Card", 0, 0,
                definition.PortType, definition.PortCategory));
        }
        GraphNodeSnapshot Sorted(GraphNodeSnapshot node, string mode) => node with
        {
            Parameters = [.. (node.Parameters ?? []).Where(p => p.Id != ParticleSort.ParameterId),
                new NodeParameterSnapshot(ParticleSort.ParameterId, "string", JsonSerializer.SerializeToElement(mode))]
        };
        var model = Renderer("CpuParticleModelDraw");
        Require(CpuParticleCompilation.CameraProblem(model) is null, "A CPU model that does not read the camera has no camera problem.");
        Require(CpuParticleCompilation.CameraProblem(Sorted(model, "ViewDepth")) is { } sortedModel &&
            sortedModel.Bits.HasFlag(ViewDependence.Sort) && sortedModel.Reason.Contains("CPU models", StringComparison.Ordinal),
            "A CPU model sorted by View Depth cannot be evaluated per camera: a camera problem naming why (#285).");
        Require(CpuParticleCompilation.CameraProblem(Renderer("CpuParticleMetaballRenderer")) is null,
            "The default metaball graph's unconnected Render View does not make it depend on the camera.");
        Require(CpuParticleCompilation.CameraProblem(Renderer("CpuParticleSpriteDraw")) is null,
            "A default CPU sprite faces the camera and runs per camera on its GPU chain: no camera problem.");
        try
        {
            ViewDependenceRules.RequireGpu("Model Renderer", "Card", ViewDependence.Sort, "CPU models are placed on the CPU");
            throw new InvalidOperationException("A camera-dependent draw without a GPU form compiled.");
        }
        catch (InvalidDataException exception)
        {
            Require(exception.Message.Contains("'Card'", StringComparison.Ordinal), "The camera error names the renderer.");
        }
        try
        {
            Config(WithSort(cpu, "Random"));
            throw new InvalidOperationException("An unknown sort mode compiled.");
        }
        catch (InvalidDataException error) when (error.Message.Contains("sort mode", StringComparison.Ordinal)) { }
        Require(ParticleSort.Number(null) == 0 && ParticleSort.Number("viewDepth") == 1 && ParticleSort.Number("youngestFirst") == 4,
            "Mode numbers follow Core (liberafx/LbParticleSort.h).");
        Require(FixtureCases().All(item => item.Expected.Length == item.Capacity), "Every fixture case orders every slot.");
        RunMethods(cpu, gpuModel, Config, Binding);
        Console.WriteLine("Particle sort: Sort Mode on the CPU and GPU Sprite / Model renderers, the package's sortMode and its validation passed.");
    }

    // Method 0 exact (the bitonic kernels); #226 1 cells / 2 buckets with the Core plan (libera_gpu_particle_sort_plan,
    // 528 words) the Cells / Buckets kernels read.
    private sealed record SortCase(string Name, uint Mode, uint Capacity, uint Stride, uint PositionSlot, float[] Camera,
        float[] Particles, uint[] Alive, float[] Outputs, uint[] Expected, uint Method = 0, uint[]? Plan = null);

    [System.Runtime.InteropServices.DllImport("liberafx_native", CallingConvention = System.Runtime.InteropServices.CallingConvention.Cdecl)]
    private static extern int libera_gpu_particle_sort_plan(uint mode, uint method, uint resolution, double[] cameraToWorld,
        double[] boxCentre, double[] boxExtent, uint[] plan);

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
                keys[slot] = LiberaFx.Converter.Gpu.GpuParticleSort.Key(mode, position, age, new(camera[0], camera[1], camera[2]),
                    new(camera[4], camera[5], camera[6]));
            }
            cases.Add(new SortCase(name, mode, capacity, stride, positionSlot, camera, particles, alive, outputs,
                LiberaFx.Converter.Gpu.GpuParticleSort.Order(keys, live)));
        }
        // #226: Cells 4 (capacity 300, two blocks) and Buckets 64 (capacity 700, three blocks) over the Fixed box ±2.5 m.
        // Forward is +Z and positions are on a 0.25 m grid, so every key and digit is exact in binary32 on any GPU.
        foreach (var (name, mode, method, resolution, capacity) in new[] { ("viewDepthCells", 1u, 1u, 4u, 300u),
                     ("distanceBuckets", 2u, 2u, 64u, 700u) })
        {
            const uint stride = 5, positionSlot = 1;
            var random = new Random((int)(capacity * 7 + method));
            var camera = new[] { 0.5f, -1.25f, -6f, 0f, 0f, 0f, 1f, 0f };
            var view = new double[] { 1, 0, 0, camera[0], 0, 1, 0, camera[1], 0, 0, 1, camera[2], 0, 0, 0, 1 };
            var plan = new uint[LiberaFx.Converter.Gpu.GpuParticleBucketSort.PlanWords];
            if (libera_gpu_particle_sort_plan(mode, method, resolution, view, [0, 0, 0], [2.5, 2.5, 2.5], plan) != 0)
                throw new InvalidOperationException($"Core refused the {name} sort plan.");
            var particles = new float[capacity * 16];
            var alive = new uint[capacity];
            var outputs = new float[capacity * stride];
            var digits = new uint[capacity];
            for (var slot = 0u; slot < capacity; ++slot)
            {
                var position = new System.Numerics.Vector3(random.Next(-12, 13) * 0.25f, random.Next(-12, 13) * 0.25f,
                    random.Next(-12, 13) * 0.25f);
                var live = random.Next(0, 6) != 0;
                alive[slot] = live ? 1u : 0u;
                particles[slot * 16 + 7] = 4f;
                for (var lane = 0; lane < 3; ++lane) outputs[slot * stride + positionSlot + lane] = position[lane];
                digits[slot] = LiberaFx.Converter.Gpu.GpuParticleBucketSort.Digit(plan, mode, live, position,
                    new(camera[0], camera[1], camera[2]), new(camera[4], camera[5], camera[6]));
            }
            cases.Add(new SortCase(name, mode, capacity, stride, positionSlot, camera, particles, alive, outputs,
                LiberaFx.Converter.Gpu.GpuParticleBucketSort.Order(digits, plan[1]), method, plan));
        }
        return cases;
    }

    /// <summary>gpu-particle-sort.json: the cases the engine checks feed their GPU sort dispatch (#175).</summary>
    public static void WriteFixture(string path)
    {
        var json = JsonSerializer.Serialize(new { cases = FixtureCases() }, new JsonSerializerOptions { PropertyNamingPolicy = JsonNamingPolicy.CamelCase });
        File.WriteAllText(path, json);
    }

    // #226 Sort method: the parameters on the four renderers, the package's sortMethod / sortResolution (only for View
    // depth and Distance, absent for Exact), the compile errors, and Core's validation of the package.
    private static void RunMethods(GraphSnapshot cpu, GraphSnapshot gpuModel, Func<GraphSnapshot, string> config,
        Func<GraphSnapshot, JsonElement> binding)
    {
        foreach (var kind in new[] { "CpuParticleSpriteDraw", "CpuParticleModelDraw", "GpuParticleSpriteRenderer", "GpuParticleModelRenderer" })
        {
            var parameters = GraphNodeDefinition.All.Single(definition => definition.TypeName == kind).Parameters;
            var method = parameters.Single(item => item.Id == ParticleSort.MethodParameterId);
            Require(method.DefaultValue.GetString() == ParticleSort.Exact &&
                method.Editor?.Choices?.Select(choice => choice.Value).SequenceEqual(ParticleSort.Methods) == true &&
                parameters.Single(item => item.Id == ParticleSort.CellsParameterId).DefaultValue.GetInt32() == ParticleSort.DefaultCells &&
                parameters.Single(item => item.Id == ParticleSort.BucketsParameterId).DefaultValue.GetInt32() == ParticleSort.DefaultBuckets,
                $"{kind} offers Sort method with Cells and Buckets.");
        }
        GraphSnapshot With(GraphSnapshot graph, string mode, string method, int? cells = null, int? buckets = null)
        {
            var extra = new List<NodeParameterSnapshot> { new(ParticleSort.MethodParameterId, "string", JsonSerializer.SerializeToElement(method)) };
            if (cells is { } c) extra.Add(new(ParticleSort.CellsParameterId, "int", JsonSerializer.SerializeToElement(c)));
            if (buckets is { } b) extra.Add(new(ParticleSort.BucketsParameterId, "int", JsonSerializer.SerializeToElement(b)));
            GraphSnapshot Visit(GraphSnapshot g) => g with
            {
                Nodes = g.Nodes.Select(node => GraphNodeDefinition.Find(node.Kind)?.Parameters.Any(p => p.Id == ParticleSort.MethodParameterId) == true
                    ? node with { Parameters = [.. (node.Parameters ?? []).Where(p => !extra.Any(e => e.Id == p.Id)), .. extra] }
                    : node.ChildGraph is { } child ? node with { ChildGraph = Visit(child) } : node).ToArray()
            };
            return Visit(WithSort(graph, mode));
        }
        Require(config(With(cpu, "Distance", "Cells", cells: 6)).Contains("\"sortMethod\":\"cells\",\"sortResolution\":6", StringComparison.Ordinal),
            "Cells reaches the CPU package with its cells per axis.");
        Require(config(With(cpu, "ViewDepth", "Buckets")).Contains("\"sortMethod\":\"buckets\",\"sortResolution\":128", StringComparison.Ordinal),
            "Buckets reaches the CPU package with the default 128.");
        Require(!config(With(cpu, "ViewDepth", "Exact")).Contains("sortMethod", StringComparison.Ordinal) &&
            !config(With(cpu, "OldestFirst", "Cells")).Contains("sortMethod", StringComparison.Ordinal),
            "Exact and the age modes write no sortMethod.");
        var gpu = binding(With(gpuModel, "ViewDepth", "Buckets", buckets: 256));
        Require(gpu.GetProperty("sortMethod").GetString() == "buckets" && gpu.GetProperty("sortResolution").GetUInt32() == 256,
            "Buckets reaches the GPU renderer binding.");
        foreach (var bad in new[] { With(cpu, "ViewDepth", "Cells", cells: 9), With(cpu, "ViewDepth", "Buckets", buckets: 8),
                     With(cpu, "ViewDepth", "Octree") })
            try
            {
                config(bad);
                throw new InvalidOperationException("A bad sort method compiled.");
            }
            catch (InvalidDataException error) when (error.Message.Contains("sort method", StringComparison.Ordinal) ||
                error.Message.Contains("must be a whole number", StringComparison.Ordinal)) { }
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
