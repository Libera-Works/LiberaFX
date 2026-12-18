using System.Text.Json;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Compilation;
using LiberaFx.Services.Gpu;
using LiberaFx.Converter.Gpu;

namespace LiberaFx.Services.Samples;

public static partial class ParticleSamples
{
    /// <summary>#226 the sort row's height and the effect z of its near (+) and far (−) particle.</summary>
    public const double VisualCheckSortHeight = 20, VisualCheckSortDepth = 1;

    /// <summary>
    /// #226 the sort row of <see cref="DecalSoftVisualCheck"/>: eight particle systems along effect x at
    /// y = <see cref="VisualCheckSortHeight"/>, each two alpha-blended sprites (alpha 0.5, 1.5 m) on one line of sight
    /// from +z: a blue one at z = +1 born first and a red one at z = −1 born second. Seen from +z (orthographic, looking
    /// along −z) with View depth sorting the red one is drawn first and the blue one over it, so the pixel is more blue
    /// than red; in simulation order (no sort) the blue one is drawn first and the red one covers it. The settings are
    /// <see cref="VisualCheckSortRow"/>: CPU and GPU, each with no sort, Exact, Cells (4 per axis) and Buckets (16).
    /// </summary>
    public static IReadOnlyList<(double X, bool Gpu, string Mode, string Method)> VisualCheckSortRow { get; } =
    [
        (-7, false, ParticleSort.None, ParticleSort.Exact), (-5, false, "ViewDepth", ParticleSort.Exact),
        (-3, false, "ViewDepth", ParticleSort.Cells), (-1, false, "ViewDepth", ParticleSort.Buckets),
        (1, true, ParticleSort.None, ParticleSort.Exact), (3, true, "ViewDepth", ParticleSort.Exact),
        (5, true, "ViewDepth", ParticleSort.Cells), (7, true, "ViewDepth", ParticleSort.Buckets)
    ];

    private static void AddSortRow(Builder root)
    {
        foreach (var (x, gpu, mode, method) in VisualCheckSortRow)
        {
            var name = $"Sort {(gpu ? "GPU" : "CPU")} {mode} {method}";
            var settings = new List<(string Id, string Type, object Value)>
            {
                (ParticleSort.ParameterId, "string", mode), (ParticleSort.MethodParameterId, "string", method),
                (ParticleSort.CellsParameterId, "int", 4), (ParticleSort.BucketsParameterId, "int", 16)
            };
            if (gpu) AddGpuSortPair(root, name, x, settings);
            else AddCpuSortPair(root, name, x, settings);
        }
    }

    // Two CPU particles from one burst: Spawn Index 0 at (x, h, +1) blue, 1 at (x, h, −1) red; both still, alpha 0.5.
    private static void AddCpuSortPair(Builder root, string name, double x, List<(string Id, string Type, object Value)> settings)
    {
        var spawn = new Builder();
        var entry = spawn.Add("CpuParticleStageEvent", "Spawn");
        var output = spawn.Add("CpuParticleAttributesOutput", "Spawn output");
        spawn.Wire(entry, output, "signal", "then");
        var index = spawn.Add("CpuParticleSpawnIndex", "Spawn index");
        var position = spawn.Add("LerpVector3", "Near, then far",
            ("a", "vector3", new[] { x, VisualCheckSortHeight, VisualCheckSortDepth }),
            ("b", "vector3", new[] { x, VisualCheckSortHeight, -VisualCheckSortDepth }));
        spawn.Wire(index, position, "c", "value");
        spawn.Wire(position, output, "position", "value");
        var colour = spawn.Add("LerpVector4", "Blue, then red", ("a", "vector4", new[] { 0, 0, 1, .5 }), ("b", "vector4", new[] { 1, 0, 0, .5 }));
        spawn.Wire(index, colour, "c", "value");
        var asColour = spawn.Add("Vector4ToColor", "As colour");
        spawn.Wire(colour, asColour, "a", "value");
        spawn.Wire(asColour, output, "color");
        spawn.Wire(spawn.Add("Float", "Life", ("value", "float", 1000d)), output, "life");
        spawn.Wire(spawn.Add("FloatX2", "Size", ("value", "vector2", new[] { 1.5, 1.5 })), output, "size");
        var update = new Builder();
        var tick = update.Add("CpuParticleStageEvent", "Update");
        var updated = update.Add("CpuParticleAttributesOutput", "Update output");
        update.Wire(tick, updated, "signal", "then");
        var input = update.Add("CpuParticleAttributesInput", "Particle attributes");
        foreach (var port in new[] { "position", "size", "color" }) update.Wire(input, updated, port, port);
        var particle = new Builder();
        particle.AddChild("ParticleEmission", "Emission", ParticleEmission.Create(Guid.NewGuid(), 0, 2).ChildGraph!);
        particle.AddChild("CpuParticleSpawn", "Spawn", spawn.Graph);
        particle.AddChild("CpuParticleUpdate", "Update", update.Graph);
        var sprite = GraphNodeDefinition.All.Single(item => item.TypeName == "CpuParticleSpriteDraw");
        particle.AddChild("CpuParticleSpriteDraw", "CPU Sprite Renderer", RenderGraphSchema.CreateDefault(sprite.Kind), [.. settings]);
        root.AddChild("CpuParticle", name, particle.Graph, ("capacity", "int", 2));
    }

    // The same pair as two GPU particles (particleId 0 and 1 of one burst), its renderer's Fixed box around them. GPU
    // and CPU Size both mean the full width in metres (#240), so both pairs use 1.5.
    private static void AddGpuSortPair(Builder root, string name, double x, List<(string Id, string Type, object Value)> settings)
    {
        string Number(double value) => value.ToString("R", System.Globalization.CultureInfo.InvariantCulture);
        var spawn = GpuDsl.Compile($$"""
            @Position = float3({{Number(x)}}, {{Number(VisualCheckSortHeight)}}, {{Number(VisualCheckSortDepth)}} - particleId * {{Number(2 * VisualCheckSortDepth)}});
            @Velocity = float3(0, 0, 0);
            @Lifetime = 1000;
            @Size = float2(1.5, 1.5);
            @Color = float4(particleId, 0, 1 - particleId, 0.5);
            """, "spawn", KernelStage.Spawn);
        var update = GpuDsl.Compile("""
            @Position += @Velocity * dt;
            """, "update", KernelStage.Update);
        var id = root.Add(GpuParticleEditorService.Kind.Value, name);
        var node = root.Node(id);
        var state = GpuParticleEditorService.ReadState(node);
        state = state with
        {
            Program = state.Program with { Id = "sortPair", Capacity = 2, InitialBurst = 2, SpawnRate = 0, Kernels = [spawn, update] },
            Drafts = []
        };
        var box = new List<(string Id, string Type, object Value)>(settings)
        {
            (RendererBounds.CenterParameterId, "vector3", new[] { x, VisualCheckSortHeight, 0 }),
            (RendererBounds.ExtentParameterId, "vector3", new[] { 1.0, 1.0, 1.5 })
        };
        var child = GpuRenderGraph.Synchronize(node.ChildGraph, state, id);
        child = child with
        {
            Nodes = child.Nodes.Select(item => GpuRenderGraph.IsRenderer(item.Kind)
                ? item with
                {
                    Parameters = [.. (item.Parameters ?? []).Where(p => box.All(b => b.Id != p.Id)),
                        .. box.Select(b => new NodeParameterSnapshot(b.Id, b.Type, JsonSerializer.SerializeToElement(b.Value)))]
                }
                : item).ToArray()
        };
        root.Replace(id, node with
        {
            ChildGraph = child,
            Parameters = [.. (node.Parameters ?? []).Where(p => p.Id != GpuParticleEditorService.ParameterId),
                new(GpuParticleEditorService.ParameterId, "gpuState", JsonSerializer.SerializeToElement(state, GpuParticleEditorService.Json))]
        });
    }
}
