using System.Text.Json;
using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Graph;
using LiberaFx.Converter.Cpu;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.Assets;

// #399 spray (docs/design/fluid-spray.md), for the checks of Core and the engines: "Water" is a Fluid 3D of 32³ cells in a box
// of 2 m whose source pours down into a pool; "Spray" are the points that its surface throws; "Drops" are GPU particles, two for
// each point, that keep the place and the velocity of their birth. With `foam` the points are the foam of the same water. Without `pour` the pool stands still and throws
// nothing. `capacity`: of the drops.
internal static partial class TestGraphs
{
    public const string FluidSprayWater = "Water", FluidSprayPoints = "Spray", FluidSprayDrops = "Drops";
    public const int FluidSprayPerPoint = 2;

    public static GraphSnapshot FluidSpray(bool pour = true, int capacity = 8192, bool foam = false)
    {
        var fields = new GraphBuilder();
        var settings = Fluid3DPresets.Create(Fluid3DModel.Water, 32) with
        {
            DomainWidth = 2, DomainHeight = 2, DomainDepth = 2, PressureIterations = 30, SourceEnabled = pour, SourceY = .8f, SourceRadius = .2f, SourceVelocityY = -3
        };
        fields.Add("Fluid3D", FluidSprayWater, (GpuParticleEditorService.ParameterId, "gpuState",
            JsonSerializer.SerializeToElement(new GpuEditorState { Fluid3D = settings }, GpuParticleEditorService.Json)));
        var root = new GraphBuilder();
        var emission = ParticleEmission.Create(Guid.NewGuid(), 0, 0) with { ChildGraph = Emission(0, FluidSprayPoints, FluidSprayPerPoint) };
        root.AddChild("GpuParticle", FluidSprayDrops, new GraphSnapshot([emission], []),
            (GpuParticleEditorService.ParameterId, "gpuState", JsonSerializer.SerializeToElement(GpuFireworksState("drops", capacity, 0, $$"""
                let at = pointSetSample("{{FluidSprayPoints}}:vertex", floor(spawnIndex / {{FluidSprayPerPoint}}));
                let speed = pointSetRead("UV1", at);
                @Position = pointSetRead("Position", at);
                @Velocity = pointSetRead("Normal", at) * speed.x;
                @Lifetime = 100;
                @Size = float2(0.02, 0.02);
                @Color = pointSetRead("Color", at);
                """, """
                @Color = @Color;
                """), GpuParticleEditorService.Json)));
        var attributes = new GraphBuilder();
        var points = attributes.Add(PointSetTable.EventsKind, FluidSprayPoints, ("system", "string", FluidSprayWater),
            ("events", "string", foam ? PointSetTable.FoamEventsValue : PointSetTable.SprayEventsValue), ("amount", "float", 5000d), ("fromSpeed", "float", foam ? .3 : 1.25));
        var output = attributes.Add(PointSetTable.OutputKind, "Point Set", ("name", "string", FluidSprayPoints));
        attributes.Wire(points, output, "model", "points");
        root.AddChild(GraphLayers.AttributeLayerKind, "Attribute Graph", attributes.Graph);
        var graph = GraphLayers.EnsureLocalField(root.Graph, out var local);
        return graph with
        {
            Nodes = graph.Nodes.Select(node => node.Id == local.Id ? node with { ChildGraph = fields.Graph } : node).ToArray(),
            AutoDestroyWhenIdle = false
        };
    }

    /// <summary>
    /// The same water with drops as a user would make them, for looking at: small, round, drawn long along their way; they fall, and
    /// end where they meet the water again. The water hides nothing behind it (it writes no depth), so a drop inside the hollow of the
    /// jet, below the pool's surface, is not drawn, and ends as soon as it falls.
    /// </summary>
    public static GraphSnapshot FluidSprayLook(int cells = 64, int perPoint = 30, string? spawn = null, string? update = null)
    {
        const string surface = "0.56"; // m; the pool is 0.6 m deep
        var plain = FluidSpray();
        var local = GraphLayers.LocalField(plain)!;
        var water = local.ChildGraph!.Nodes.Single(node => node.Name == FluidSprayWater);
        var fluid = GpuParticleEditorService.ReadState(water);
        plain = plain with { Nodes = plain.Nodes.Select(node => node.Id != local.Id ? node : node with { ChildGraph = local.ChildGraph with { Nodes =
            local.ChildGraph.Nodes.Select(item => item.Id != water.Id ? item : GpuParticleEditorService.WithState(water,
                fluid with { Fluid3D = fluid.Fluid3D! with { Width = (uint)cells, Height = (uint)cells, Depth = (uint)cells } })).ToArray() } }).ToArray() };

        // The density of the water: how much of a cell is water. Outside the box there is none.
        var program = GpuSamples.CreateEmitter(32768);
        program = program with
        {
            Id = "sprayLook", InitialBurst = 0, SpawnRate = 0,
            Kernels =
            [
                // Most drops are small and slow, a few are large or fast. They leave as a cone around the point's direction.
                GpuDsl.Compile(spawn ?? $$"""
                    let at = pointSetSample("{{FluidSprayPoints}}:vertex", floor(spawnIndex / {{perPoint}}));
                    let speed = pointSetRead("UV1", at).x;
                    let away = float3(random(@Seed, 1u), random(@Seed, 2u), random(@Seed, 3u)) - float3(0.5, 0.5, 0.5);
                    let small = random(@Seed, 4u);
                    let slow = random(@Seed, 5u);
                    @Position = pointSetRead("Position", at) + away * 0.03;
                    @Velocity = (pointSetRead("Normal", at) + away * 1.1) * speed * lerp(0.45, 0.85, slow * slow);
                    @Lifetime = 2.5;
                    @Size = float2(1, 1) * lerp(0.005, 0.02, small * small * small);
                    @Color = float4(0.86, 0.94, 1, select(lessthan(@Position.y, {{surface}}), 0, lerp(0.55, 0.9, small)));
                    """, "spawn", KernelStage.Spawn),
                GpuDsl.Compile(update ?? $$"""
                    @Velocity = (@Velocity + float3(0, -9.81, 0) * dt) * exp(dt * -0.4);
                    @Position += @Velocity * dt;
                    let sunk = select(lessthan(@Position.y, {{surface}}), select(lessthan(@Velocity.y, 0), 0, @Lifetime), @Lifetime);
                    let back = select(greaterthan(worldField("{{FluidSprayWater}}:density", @Position), 0.5), 0, sunk);
                    @Lifetime = select(greaterthan(@Age, 0.05), back, sunk);
                    @Color = float4(0.86, 0.94, 1, select(lessthan(@Position.y, {{surface}}), 0, lerp(0.55, 0.9, random(@Seed, 4u))));
                    """, "update", KernelStage.Update)
            ]
        };
        var state = new GpuEditorState { Program = program, RendererSettings = new() { ["renderStep"] = new(SizeScale: 1) } };
        var drops = plain.Nodes.Single(node => node.Name == FluidSprayDrops);
        var emission = ParticleEmission.Create(Guid.NewGuid(), 0, 0) with { ChildGraph = Emission(0, FluidSprayPoints, perPoint) };
        var root = new GraphBuilder();
        var made = root.AddChild("GpuParticle", FluidSprayDrops, GpuRenderGraph.Synchronize(new GraphSnapshot([emission], []), state, drops.Id),
            (GpuParticleEditorService.ParameterId, "gpuState", JsonSerializer.SerializeToElement(state, GpuParticleEditorService.Json)));
        root.WireGpu(root.AddProcedural("ProceduralMaterial", "Drop material", ProceduralResourceSchema.Default("ProceduralMaterial") with
        {
            // A round dot with a soft rim.
            Operations = [Pixel(5, 0, 0, [.5f, .5f, 2]), Pixel(25, 1, 0, []), Pixel(27, 2, 0, [0, 0, 0, 0, 1, 1, 1, 1, .02f, .4f]), Pixel(24, 3, 0, []),
                Pixel(1, 0, 0, [1, 1, 1, 1]), Pixel(29, 5, 4, [])],
            OutputRegister = 6, Blend = "alpha", DoubleSided = true
        }), made);
        var added = root.Graph;
        return plain with
        {
            Nodes = [.. plain.Nodes.Where(node => node.Id != drops.Id), .. added.Nodes.Select(node => node.Id != made ? node : node with { ChildGraph = node.ChildGraph! with { Nodes =
                node.ChildGraph.Nodes.Select(item => GpuRenderGraph.IsRenderer(item.Kind)
                    ? item with { ChildGraph = AlongVelocity(item.Kind, .6) } : item).ToArray() } })],
            Connections = [.. plain.Connections, .. added.Connections]
        };
    }
}
