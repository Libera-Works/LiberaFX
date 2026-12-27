using System.Text.Json;
using LiberaFx.Models.Graph;
using LiberaFx.Converter.Cpu;
using LiberaFx.Converter.Gpu;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.Samples;
using LiberaFx.Views.Gpu;

namespace LiberaFx.Tests;

// #274 engine fixture (docs/design/gpu-children.md), written by --draw-order-fixtures with the quality/LOD ones.
public static partial class DrawOrderTests
{
    /// <summary>
    /// gpu-children.lfxp: one Spawnable Group "Child" holding the default GPU Particle (4,096 particles, 2 s life),
    /// born at its Instance Matrix (Instance Matrix node into the Emitter Matrix). The game fires the valued signal
    /// "Child" with a world position; every firing starts one more instance of the same template there, and the
    /// instances never end (no Life Time). End automatically when idle is off. Engine tests fire it 1 / 4 / 16 / 64
    /// times for the GPU children timings and for the batched-against-separate comparison.
    /// </summary>
    public const string GpuChildrenFixture = "gpu-children.lfxp";
    /// <summary>gpu-children-sparse.lfxp: the same with 16,384 particles a child and 50 born a second (about 100 alive; 64 children stay within the 256 MiB a template the tests allow).</summary>
    public const string GpuChildrenSparseFixture = "gpu-children-sparse.lfxp";
    /// <summary>gpu-children-small.lfxp (#278): 256 particles a child, 128 born a second (full at the 2 s life), so many
    /// effects of one package (500 x 16 children) fit the GPU memory for the within-effect / across-effects comparison.</summary>
    public const string GpuChildrenSmallFixture = "gpu-children-small.lfxp";
    /// <summary>gpu-children-dense.lfxp (#295): 4,096 particles a child and 2,000 born a second, so about 4,000 are alive.</summary>
    public const string GpuChildrenDenseFixture = "gpu-children-dense.lfxp";
    /// <summary>gpu-children-sorted.lfxp (#295): 4,096 particles a child, 300 born a second (about 600 alive), sorted by View Depth,
    /// so each camera draws the live instances in an order of its own (#285).</summary>
    public const string GpuChildrenSortedFixture = "gpu-children-sorted.lfxp";
    public const string GpuChildrenSignal = "Child";

    private static void WriteGpuChildrenFixture(string directory)
    {
        WriteGpuChildrenFixture(directory, GpuChildrenFixture, null, null);
        WriteGpuChildrenFixture(directory, GpuChildrenSparseFixture, 16384u, 50.0);
        WriteGpuChildrenFixture(directory, GpuChildrenSmallFixture, 256u, 128.0);
        WriteGpuChildrenFixture(directory, GpuChildrenDenseFixture, 4096u, 2000.0);
        WriteGpuChildrenFixture(directory, GpuChildrenSortedFixture, 4096u, 300.0, "ViewDepth");
    }

    /// <summary>The timing cases of Tools/Benchmarks/measure-gpu-live.py: gpu-live-&lt;slots&gt;-&lt;alive percent&gt;.lfxp; the same with
    /// "-curl": the Curl Turbulence sample's Update, the live ones spread over the whole ring (GpuLiveCurl), or with "-curlarc" side by
    /// side; "-math": an Update of operations that run lane by lane (GpuLiveMath); gpu-program-&lt;small|middle|large&gt;-&lt;slots&gt; (#395); and gpu-live-named.lfxp: the GPU logo morph
    /// (many named attributes) with every slot alive for the whole run; "gpu-live-ribbon-...": FixedStepRibbonTimings (#277); "gpu-constraint-ropes-...": GpuConstraintTests (#469);
    /// gpu-live-model-&lt;still|moving&gt;.lfxp: 16 balls of 1,089 vertices, a Procedural Model or a Vertex Animation (#351);
    /// gpu-live-256-100-parameters.lfxp: sprites with material parameters (#574).</summary>
    public static void WriteGpuLiveTimingFixtures(string directory)
    {
        Directory.CreateDirectory(directory);
        foreach (var slots in (uint[])[256, 1024, 4096, 16384, 65536])
            foreach (var alive in (int[])[1, 25, 75, 100])
                WriteGpuChildrenFixture(directory, $"gpu-live-{slots}-{alive}.lfxp", slots, slots * alive / 100.0 / 2); // 2 s life
        WriteGpuChildrenFixture(directory, "gpu-live-256-100-sorted.lfxp", 256, 128, "ViewDepth");
        foreach (var alive in (int[])[2, 10])
            WriteGpuChildrenFixture(directory, $"gpu-live-16384-{alive}-curl.lfxp", 16384, 8192, program: program => GpuLiveCurl(program, alive));
        WriteGpuChildrenFixture(directory, "gpu-live-100000-100-curl.lfxp", 100_000, 50_000, program: program => GpuLiveCurl(program, 100));
        foreach (var slots in (uint[])[16384, 100_000])
            WriteGpuChildrenFixture(directory, $"gpu-live-{slots}-100-math.lfxp", slots, slots / 2.0, program: GpuLiveMath);
        WriteGpuChildrenFixture(directory, "gpu-live-16384-2-curlarc.lfxp", 16384, 16384 * 0.02 / 2, program: program => GpuLiveCurl(program, 100));
        // #395: the same particles with a small, a middle and a large program; the large one draws with the Render Graph of a sample's layer.
        static IEnumerable<GraphNodeSnapshot> Everything(GraphSnapshot graph) =>
            graph.Nodes.SelectMany(node => node.ChildGraph is { } child ? Everything(child).Prepend(node) : [node]);
        var layer = Everything(ParticleSamples.Create("ReferenceSplash")).First(node => MaterialParameterPins.IsSprite(node.Kind) && node.ChildGraph is not null).ChildGraph!;
        foreach (var slots in (uint[])[256, 1000, 100_000])
        {
            WriteGpuChildrenFixture(directory, $"gpu-program-small-{slots}.lfxp", slots, slots / 2.0);
            WriteGpuChildrenFixture(directory, $"gpu-program-middle-{slots}.lfxp", slots, slots / 2.0, program: GpuLiveMath);
            WriteGpuChildrenFixture(directory, $"gpu-program-large-{slots}.lfxp", slots, slots / 2.0, program: program => GpuLiveCurl(program, 100), look: layer);
        }
        File.WriteAllBytes(Path.Combine(directory, "gpu-live-named.lfxp"), SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(
            MorphFixtures.GpuLogoMorph(burst: 16384, capacity: 16384, lifetime: 1000))));
        foreach (var moving in (bool[])[false, true])
            WriteGpuChildrenFixture(directory, $"gpu-live-model-{(moving ? "moving" : "still")}.lfxp", 16, 8, model: gpu => VertexAnimationTests.Ball(gpu, moving));
        MaterialParameterFixtures.With(MaterialParameterFixtures.Project, () =>
        {
            WriteGpuChildrenFixture(directory, "gpu-live-256-100-parameters.lfxp", 256, 128, model: MaterialParameterFixtures.GpuSprites);
            return true;
        });
        TopologyLayerTests.WriteFixedStepRibbonTimings(directory);
        GpuConstraintTests.WriteTimingFixtures(directory);
    }

    /// <summary>A heavy Update for few particles in every thread group: the ring goes round in 2 s, and only this share of the
    /// births lives that long; the others die at once.</summary>
    private static GpuProgram GpuLiveCurl(GpuProgram program, int alivePercent)
    {
        var curl = GpuSamples.CreateCurlTurbulence();
        var spawn = GpuDsl.Compile($$"""
            @Position = emitterPosition;
            @Velocity = float3(0, 0, 0);
            @Lifetime = select(lessthan(random(@Seed, 1000u), {{(alivePercent / 100.0).ToString(System.Globalization.CultureInfo.InvariantCulture)}}), 1.9, 0.0001);
            @Size = float2(0.05, 0.05);
            @Color = float4(0.12, 0.65, 1, 0.4);
            """, "spawn", KernelStage.Spawn);
        // The sample's sphere is worked into the Spawn program, as a Spawn step has no shape of its own (#192).
        var shaped = GpuEmitterShapeLowering.LowerSpawnShape(program with
            { Kernels = [spawn, curl.Kernels.Single(kernel => kernel.Stage == KernelStage.Update)], Flow = curl.Flow, TransformEmitterShape = false });
        return shaped with { TransformEmitterShape = program.TransformEmitterShape, Flow = [.. shaped.Flow.Select(step => step with { SpawnShape = null })] };
    }

    /// <summary>An Update of operations that LiberaGpuExtendedScalar runs a lane at a time, on three lanes each.</summary>
    private static GpuProgram GpuLiveMath(GpuProgram program)
    {
        var live = GpuLiveCurl(program, 100);
        var update = GpuDsl.Compile("""
            let a = frac(@Position * 0.37 + @Age);
            let b = pow(a, 2.2);
            let c = exp(b * -1.5);
            let d = smoothstep(0.1, 0.9, c);
            let e = lerp(b, d, 0.3);
            let f = log(e + 1.0);
            let g = fpow(saturate(f), 1.3);
            let h = fexp(g * -0.7);
            let i = fsin(h * 6.2831853);
            let j = sqrt(abs(i));
            let k = pow(saturate(j), 0.4545);
            @Position += (k - 0.5) * deltaTime;
            @Color = float4(k.x, k.y, k.z, 0.4);
            """, "update", KernelStage.Update);
        return live with { Kernels = [live.Kernels[0], update] };
    }

    private static void WriteGpuChildrenFixture(string directory, string file, uint? capacity, double? rate, string? sortMode = null,
        Func<GpuProgram, GpuProgram>? program = null, GraphSnapshot? look = null, Func<GraphNodeSnapshot, GraphSnapshot>? model = null)
    {
        var package = SpawnableGroupPackage.Compile(GpuChildrenDocument(capacity, rate, sortMode, program, look, model));
        Require(package.Templates.Count == 1 && package.Templates[0].InstanceMatrixInput is not null,
            $"{file}: one template that carries its Instance Matrix rows.");
        File.WriteAllBytes(Path.Combine(directory, file), SpawnableGroupPackageBinary.Serialize(package));
    }

    /// <summary>The effect of gpu-children.lfxp (null capacity and rate: the GPU Particle's defaults).</summary>
    internal static GraphSnapshot GpuChildrenDocument(uint? capacity = null, double? rate = null, string? sortMode = null,
        Func<GpuProgram, GpuProgram>? change = null, GraphSnapshot? look = null, Func<GraphNodeSnapshot, GraphSnapshot>? model = null)
    {
        GraphNodeSnapshot Make(string typeName, params NodeParameterSnapshot[] parameters)
        {
            var definition = GraphNodeDefinition.All.Single(item => item.TypeName == typeName);
            return new(Guid.NewGuid(), definition.Kind, definition.Name, 0, 0, definition.PortType, definition.PortCategory,
                Parameters: parameters.Length == 0 ? null : parameters);
        }
        NodeParameterSnapshot Value<T>(string id, string type, T value) => new(id, type, JsonSerializer.SerializeToElement(value));
        var definition = GraphNodeDefinition.Find(GpuParticleEditorService.Kind)!;
        var gpu = RenderGraphSchema.WithDefault(new GraphNodeSnapshot(Guid.NewGuid(), definition.Kind, "Child sparks", 80, 80,
            definition.PortType, definition.PortCategory));
        var state = GpuParticleEditorService.ReadState(gpu);
        if (capacity is { } slots) state = state with { Program = state.Program with { Capacity = slots, SpawnRate = rate } };
        if (change is not null) state = state with { Program = change(state.Program) };
        gpu = gpu with
        {
            Parameters = [.. gpu.Parameters?.Where(p => p.Id != GpuParticleEditorService.ParameterId) ?? [],
                new(GpuParticleEditorService.ParameterId, "gpuState", JsonSerializer.SerializeToElement(state, GpuParticleEditorService.Json))],
            ChildGraph = GpuRenderGraph.Synchronize(gpu.ChildGraph, state, gpu.Id)
        };
        if (look is not null)
            gpu = gpu with
            {
                ChildGraph = gpu.ChildGraph! with
                {
                    Nodes = [.. gpu.ChildGraph.Nodes.Select(node => GpuRenderGraph.IsRenderer(node.Kind) ? node with { ChildGraph = RenderGraphSchema.Retarget(look, node.Kind) } : node)]
                }
            };
        if (sortMode is not null)
            gpu = gpu with
            {
                ChildGraph = gpu.ChildGraph! with
                {
                    Nodes = gpu.ChildGraph.Nodes.Select(node => !GpuRenderGraph.IsRenderer(node.Kind) ? node : node with
                    {
                        Parameters = [.. (node.Parameters ?? []).Where(p => p.Id != ParticleSort.ParameterId),
                            Value(ParticleSort.ParameterId, "string", sortMode)]
                    }).ToArray()
                }
            };
        var read = Make(InstanceMatrixLowering.KindName);
        var drawn = model?.Invoke(gpu) ?? new GraphSnapshot([gpu], []);
        var group = Node(GraphNodeKind.SpawnableGroup,
            new GraphSnapshot([read, .. drawn.Nodes], [new(read.Id, gpu.Id, "emitterMatrix", "value"), .. drawn.Connections])) with { Name = "Child" };
        var signal = Make("InputSignal", Value("name", "string", GpuChildrenSignal),
            Value("valueType", "enum:1e309707-1fa0-4d38-aed9-42d000000002", 7));
        var place = Make("Transform");
        return new GraphSnapshot([signal, place, group],
        [
            new(signal.Id, group.Id, "spawn", "then"),
            new(signal.Id, place.Id, "position", "value"),
            new(place.Id, group.Id, InstanceMatrixLowering.PortId, "value"),
        ]) { AutoDestroyWhenIdle = false };
    }
}
