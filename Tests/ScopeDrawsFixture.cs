using System.Globalization;
using System.Text.Json;
using LiberaFx.Converter.Cpu;
using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Gpu;

namespace LiberaFx.Tests;

/// <summary>
/// scope-draws.lfxp (#369), written by --effect-node-fixtures: everything a Spawnable Group can draw, in one instance.
/// The game's Signal "place" (a position) spawns an instance of the group "Cells" there. An instance is a grid of cells of
/// <see cref="CellSize"/> metres on the ground (y = 0), seen from above; the CPU column is at x = -1, the GPU column at x = +1:
///   z = 5 sprite, 3 model, 1 ribbon, -1 decal, -3 metaball, -5 an Effect node (its CPU sprite in a group of the effect, and
///   its GPU sprite).
/// The GPU column stands in a group of its own inside "Cells". Everything keeps still and lives longer than any test. Every
/// renderer uses built-in materials and a procedural box, so no engine asset is needed; the decals need a ground.
/// </summary>
internal static class ScopeDrawsFixture
{
    public const string File = "scope-draws.lfxp", Nodes = "scope-draws.nodes.txt", Signal = "place";
    public const double CellSize = 2;
    public static readonly string[] Rows = ["sprite", "model", "ribbon", "decal", "metaball", "effect"];

    private const double Forever = 1000;
    private static readonly double[] CpuColor = [1, 0.3, 0.1, 1], GpuColor = [0.1, 0.5, 1, 1];

    public static double RowZ(int row) => (Rows.Length - 1) - row * CellSize;

    /// <param name="asset">Makes the file of the played effect; without it the effect is only in memory.</param>
    public static GraphSnapshot Graph(Func<string, GraphSnapshot, EffectNodeAssets.LoadedEffect>? asset = null)
    {
        var place = FinishFixtures.Node("InputSignal", FinishFixtures.Parameter("name", "string", Signal),
            FinishFixtures.Parameter("valueType", "enum:1e309707-1fa0-4d38-aed9-42d000000002", 7));
        var at = FinishFixtures.Node("Transform");
        var cells = Cells(asset ?? ((file, graph) => new EffectNodeAssets.LoadedEffect(file, graph, "1", [])));
        return new GraphSnapshot([place, at, cells],
        [
            new(place.Id, cells.Id, "spawn", "then"), new(place.Id, at.Id, "position", "value"),
            new(at.Id, cells.Id, InstanceMatrixLowering.PortId, "value")
        ]) { AutoDestroyWhenIdle = false }.Alike();
    }

    /// <summary>The GPU Particles in every scope (scope-draws.nodes.txt, "Gpu ID": Unity binds each by its node id).</summary>
    public static IEnumerable<Guid> GpuIds(GraphSnapshot graph) => graph.Nodes.SelectMany(node =>
        node.Kind.Value == "GpuParticle" ? [node.Id] : node.Kind == GraphNodeKind.SpawnableGroup ? GpuIds(node.ChildGraph!) : Enumerable.Empty<Guid>());

    private static GraphNodeSnapshot Cells(Func<string, GraphSnapshot, EffectNodeAssets.LoadedEffect> asset)
    {
        var scope = new Scope("Cells", gpu: false);
        var (start, both) = (FinishFixtures.Node("OnStart"), FinishFixtures.Node("Sequence"));
        var gpu = new Scope("GPU cells", gpu: true).Group();
        var effect = EffectNode(asset);
        // The Effect node's cell: its place in this instance.
        var row = FinishFixtures.Node("Transform", FinishFixtures.Parameter("position", "vector3", new[] { 0, 0, RowZ(5) }));
        scope.Nodes.AddRange([start, both, gpu, effect, row]);
        scope.Edges.AddRange(
        [
            new(start.Id, both.Id, "signal", "then"), new(both.Id, gpu.Id, "spawn", "then_0"), new(both.Id, effect.Id, "spawn", "then_1"),
            new(scope.Instance.Id, gpu.Id, InstanceMatrixLowering.PortId, "value"),
            new(scope.Instance.Id, row.Id, "parent", "value"),
            new(row.Id, effect.Id, SpawnableGroupSchema.PortId(EffectNodeSchema.MatrixInput(effect.ChildGraph)!.Id), "value")
        ]);
        return scope.Group();
    }

    // An effect with GPU particles and a group of CPU particles.
    private static GraphNodeSnapshot EffectNode(Func<string, GraphSnapshot, EffectNodeAssets.LoadedEffect> asset)
    {
        var owner = FinishFixtures.Node("OwnerMatrix");
        var gpu = Gpu("effect gpu", GpuSpriteRenderer.Sprite, 0, 1);
        var read = FinishFixtures.Node(InstanceMatrixLowering.KindName);
        var cpu = Cpu("effect cpu", "CpuParticleSpriteDraw", 0, 1);
        var group = FinishFixtures.Node("SpawnableGroup") with
        {
            Name = "effect group", ChildGraph = new([read, cpu], [new(read.Id, cpu.Id, "emitterMatrix", "value")])
        };
        var start = FinishFixtures.Node("OnStart");
        var graph = new GraphSnapshot([owner, gpu, start, group],
        [
            new(owner.Id, gpu.Id, "emitterMatrix", "value"), new(start.Id, group.Id, "spawn", "then"),
            new(owner.Id, group.Id, InstanceMatrixLowering.PortId, "value")
        ]) { AutoDestroyWhenIdle = false }.Alike();
        return EffectNodeAssets.CreateNode(asset("cells.lfxproj", graph), null, null, 0, 0);
    }

    // One group of the five renderers, all placed by its Instance Matrix.
    private sealed class Scope
    {
        public readonly GraphNodeSnapshot Instance = FinishFixtures.Node(InstanceMatrixLowering.KindName);
        public readonly List<GraphNodeSnapshot> Nodes = [];
        public readonly List<GraphConnectionSnapshot> Edges = [];
        private readonly string _name;

        public Scope(string name, bool gpu)
        {
            _name = name;
            // A box: a Plane stands upright, a line of no width from above.
            var box = ProceduralGraph.WithRecipe(FinishFixtures.Node("ProceduralModel"), new() { Shape = 15 });
            Nodes.AddRange([Instance, box]);
            var side = gpu ? "gpu " : "cpu ";
            Place(gpu ? Gpu(side + "sprite", GpuSpriteRenderer.Sprite, RowZ(0), 1) : Cpu(side + "sprite", "CpuParticleSpriteDraw", RowZ(0), 1));
            GraphNodeSnapshot model;
            string modelPin;
            if (gpu) (model, modelPin) = GpuRenderGraph.RendererPin(Gpu(side + "model", GpuSpriteRenderer.Model, RowZ(1), 1), RendererInputs.ModelPort);
            else
            {
                model = Cpu(side + "model", "CpuParticleModelDraw", RowZ(1), 1);
                modelPin = RendererInputs.OuterPin(model.ChildGraph, Renderer(model).Id, RendererInputs.ModelPort)!;
            }
            Place(model);
            Edges.Add(new(box.Id, model.Id, modelPin, "value"));
            Place(Ribbon(gpu, side));
            Place(gpu ? Gpu(side + "decal", GpuSpriteRenderer.Decal, RowZ(3), 1) : Cpu(side + "decal", "CpuParticleDecalRenderer", RowZ(3), 1));
            Place(gpu ? Gpu(side + "metaball", GpuSpriteRenderer.Metaball, RowZ(4), 2, 0.3)
                : Cpu(side + "metaball", "CpuParticleMetaballRenderer", RowZ(4), 2, 0.3));
        }

        public GraphNodeSnapshot Group() => FinishFixtures.Node("SpawnableGroup") with { Name = _name, ChildGraph = new(Nodes.ToArray(), Edges.ToArray()) };

        private void Place(GraphNodeSnapshot system)
        {
            Nodes.Add(system);
            Edges.Add(new(Instance.Id, system.Id, "emitterMatrix", "value"));
        }

        // Four particles in a row, joined in the order of their birth by this group's own Local Topology.
        private GraphNodeSnapshot Ribbon(bool gpu, string side)
        {
            var (points, line) = (side + "points", side + "line");
            var system = gpu ? Gpu(side + "ribbon", GpuSpriteRenderer.Sprite, RowZ(2), 4, 0.4, 0) : Cpu(side + "ribbon", "CpuParticleSpriteDraw", RowZ(2), 4, 0.4, 0);
            var card = RenderGraphSchema.WithDefault(FinishFixtures.Node(gpu ? RibbonRendererSchema.GpuKindName : RibbonRendererSchema.CpuKindName,
                FinishFixtures.Parameter(TopologyLayer.DrawParameter, "string", line), FinishFixtures.Parameter("cameraFacing", "bool", false)));
            card = Output(card, "size", FinishFixtures.Node("FloatX2", FinishFixtures.Parameter("value", "vector2", new[] { 0.6, 0.6 })));
            var (inputs, wires) = RendererInputs.Create(card);
            var source = FinishFixtures.Node("TopologySource", FinishFixtures.Parameter(TopologyLayer.SourceParameter, "string", points));
            var chain = FinishFixtures.Node("TopologyChain");
            var output = FinishFixtures.Node("TopologyOutput", FinishFixtures.Parameter(TopologyLayer.OutputParameter, "string", line));
            var graph = GraphLayers.EnsureLocalTopology(new GraphSnapshot([], []), out var layer);
            Nodes.AddRange(graph.Nodes.Select(node => node.Id != layer.Id ? node : node with
            {
                ChildGraph = new([source, chain, output], [new(source.Id, chain.Id, TopologyLayer.DrawPort), new(chain.Id, output.Id, TopologyLayer.DrawPort)])
            }));
            return system with
            {
                Parameters = [.. system.Parameters!, FinishFixtures.Parameter(TopologyLayer.ProducerParameter, "string", points)],
                ChildGraph = system.ChildGraph! with
                {
                    Nodes = [.. system.ChildGraph.Nodes, card, .. inputs], Connections = [.. system.ChildGraph.Connections, .. wires]
                }
            };
        }
    }

    /// <summary>A CPU system of <paramref name="count"/> still particles, <paramref name="gap"/> metres apart along x, in its column.</summary>
    internal static GraphNodeSnapshot Cpu(string name, string renderer, double z, int count, double gap = 0, double size = 1)
    {
        var entry = FinishFixtures.Node("CpuParticleStageEvent");
        var born = FinishFixtures.Node("CpuParticleAttributesOutput");
        var id = FinishFixtures.Node("CpuParticleId");
        var along = FinishFixtures.Node("Multiply", FinishFixtures.Parameter("b", "float", gap));
        // The first id is 1.
        var x = FinishFixtures.Node("Add", FinishFixtures.Parameter("b", "float", -1 - (count + 1) * gap / 2));
        var local = FinishFixtures.Node("ComposeVector3", FinishFixtures.Parameter("z", "float", z));
        var emitter = FinishFixtures.Node("CpuParticleEmitterInput");
        var placed = FinishFixtures.Node("TransformPoint");
        var life = FinishFixtures.Node("Float", FinishFixtures.Parameter("value", "float", Forever));
        var extent = FinishFixtures.Node("FloatX2", FinishFixtures.Parameter("value", "vector2", new[] { size, size }));
        var color = FinishFixtures.Node("Color", FinishFixtures.Parameter("value", "color", CpuColor));
        var spawn = new GraphSnapshot([entry, born, id, along, x, local, emitter, placed, life, extent, color],
        [
            new(entry.Id, born.Id, "signal", "then"), new(id.Id, along.Id, "a", "value"), new(along.Id, x.Id, "a"), new(x.Id, local.Id, "x"),
            new(local.Id, placed.Id, "point", "value"), new(emitter.Id, placed.Id, "matrix", "matrix"), new(placed.Id, born.Id, "position", "value"),
            new(life.Id, born.Id, "life"), new(extent.Id, born.Id, "size"), new(color.Id, born.Id, "color")
        ]);
        var (tick, kept) = (FinishFixtures.Node("CpuParticleStageEvent"), FinishFixtures.Node("CpuParticleAttributesOutput"));
        var card = RenderGraphSchema.WithDefault(FinishFixtures.Node(renderer));
        if (renderer == "CpuParticleSpriteDraw") card = card with { Parameters = [FinishFixtures.Parameter("assetPath", "string", "builtin:white")] };
        if (renderer == "CpuParticleMetaballRenderer") card = Output(card, "radius", FinishFixtures.Node("Float", FinishFixtures.Parameter("value", "float", 0.7)));
        var (inputs, wires) = RendererInputs.Create(card);
        return FinishFixtures.Node("CpuParticle", FinishFixtures.Parameter("rate", "float", 0d), FinishFixtures.Parameter("burst", "int", count),
            FinishFixtures.Parameter("capacity", "int", 8)) with
        {
            Name = name, ChildGraph = new(
            [
                FinishFixtures.Node("CpuParticleSpawn") with { ChildGraph = spawn },
                FinishFixtures.Node("CpuParticleUpdate") with { ChildGraph = new([tick, kept], [new(tick.Id, kept.Id, "signal", "then")]) }, card, .. inputs
            ], wires)
        };
    }

    private static GraphNodeSnapshot Gpu(string name, GpuSpriteRenderer renderer, double z, int count, double gap = 0, double size = 1)
    {
        var state = new GpuEditorState();
        var flow = state.Program.Flow.Single(step => step.Kind == FlowKind.RenderSprite);
        var sprite = renderer == GpuSpriteRenderer.Sprite;
        var program = state.Program with
        {
            Capacity = 8, InitialBurst = (uint)count, SpawnRate = 0,
            Flow = [.. state.Program.Flow.Select(step => step.Id == flow.Id && !sprite ? step with { Resource = null } : step)],
            Kernels =
            [
                GpuDsl.Compile(string.Create(CultureInfo.InvariantCulture, $"""
                    @Position = emitterPosition + float3(1 + (spawnIndex - {(count - 1) / 2.0}) * {gap}, 0, {z});
                    @Velocity = float3(0, 0, 0);
                    @Lifetime = {Forever};
                    @Size = float2({size}, {size});
                    @Color = float4({GpuColor[0]}, {GpuColor[1]}, {GpuColor[2]}, 1);
                    """), "spawn", KernelStage.Spawn),
                GpuDsl.Compile("@Velocity = float3(0, 0, 0);", "update", KernelStage.Update)
            ]
        };
        state = state with { Program = program, ResourceAssetPaths = program.Resources.ToDictionary(item => item.Id, _ => "builtin:white") };
        if (!sprite) state.RendererSettings[flow.Id] = new GpuRendererSettings(Renderer: renderer);
        var node = FinishFixtures.Node("GpuParticle",
            new NodeParameterSnapshot(GpuParticleEditorService.ParameterId, "gpuState", JsonSerializer.SerializeToElement(state, GpuParticleEditorService.Json)));
        var child = GpuRenderGraph.Synchronize(new GraphSnapshot([ParticleEmission.Create(node.Id, 0, count)], []), state, node.Id);
        if (renderer == GpuSpriteRenderer.Metaball)
            child = child with
            {
                Nodes = child.Nodes.Select(item => GpuRenderGraph.IsRenderer(item.Kind)
                    ? Output(item, "radius", FinishFixtures.Node("Float", FinishFixtures.Parameter("value", "float", 0.7))) : item).ToArray()
            };
        return node with { Name = name, ChildGraph = child };
    }

    private static GraphNodeSnapshot Renderer(GraphNodeSnapshot system) => system.ChildGraph!.Nodes.Single(node => CpuParticleSchema.IsRenderer(node.Kind));

    // The renderer with one output of its Render Graph wired to a constant.
    internal static GraphNodeSnapshot Output(GraphNodeSnapshot renderer, string port, GraphNodeSnapshot value)
    {
        var graph = renderer.ChildGraph!;
        var output = graph.Nodes.Single(node => node.Kind.Value == RenderGraphSchema.OutputKind);
        return renderer with
        {
            ChildGraph = graph with
            {
                Nodes = [.. graph.Nodes, value],
                Connections = [.. graph.Connections.Where(edge => edge.TargetNodeId != output.Id || edge.TargetPortId != port), new(value.Id, output.Id, port)]
            }
        };
    }
}
