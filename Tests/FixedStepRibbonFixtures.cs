using System.Text.Json;
using LiberaFx.Converter.Cpu;
using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.Assets;

namespace LiberaFx.Tests;

// #277 GPU ribbons between two fixed steps (docs/design/time-determinism.md, "GPU ribbons between two steps").
public static partial class TopologyLayerTests
{
    /// <summary>
    /// A 60 Hz effect. GPU "ribbons" (3 particles at once, then 30 per second, so one is born in every second step; each
    /// at its own height, moving +X at 1 m/s) is drawn by four Ribbon renderers: a Chain, a Trail of 3 points, a Shortest
    /// Path and a Custom Topology. The same Chain is also the Point Set "Ribbon Points", and GPU "reader" moves halfway
    /// to its points every step: the reader's particles show whether the published ribbon changed.
    /// </summary>
    internal static GraphSnapshot FixedStepRibbons()
    {
        const string system = "ribbons", points = "Ribbon Points";
        (string Name, GraphNodeSnapshot Rule)[] rules =
        [
            ("Chain", Node(TopologyLayer.ChainKind)),
            ("Trail", Node(TopologyLayer.TrailKind, Number("points", 3), Number("maxAge", 10))),
            ("Path", Node(TopologyLayer.ShortestPathKind, Number("radius", 1), Number("maxDistance", 100))),
            ("Custom", Custom())
        ];
        var root = new GraphBuilder();
        var cards = rules.Select(rule =>
        {
            var card = Node(RibbonRendererCompiler.GpuTypeId, Text(TopologyLayer.DrawParameter, rule.Name), Number("width", 0.05),
                Text(RendererBounds.ModeParameterId, RendererBounds.Fixed));
            return card with { ChildGraph = RibbonRendererCompiler.DefaultRenderGraph(card) };
        });
        var ribbons = root.AddChild("GpuParticle", system, new GraphSnapshot([ParticleEmission.Create(Guid.NewGuid(), 30, 3), .. cards], []),
            (GpuParticleEditorService.ParameterId, "gpuState", State("ribbons", 64, """
                @Position = float3(0, 1 + particleId * 0.05, 0);
                @Velocity = float3(1, 0, 0);
                @Lifetime = 1000;
                @Size = float2(0.1, 0.1);
                @Color = float4(1, 1, 1, 1);
                """, "@Position += @Velocity * dt;")));
        root.SetParameter(ribbons, TopologyLayer.ProducerParameter, "string", system);
        root.AddChild("GpuParticle", "reader", new GraphSnapshot([ParticleEmission.Create(Guid.NewGuid(), 0, 16)], []),
            (GpuParticleEditorService.ParameterId, "gpuState", State("reader", 16, """
                @Position = float3(0, -5, 0);
                @Velocity = float3(0, 0, 0);
                @Lifetime = 1000;
                @Size = float2(0.05, 0.05);
                @Color = float4(1, 1, 1, 1);
                """, $$"""
                let at = pointSetSample("{{points}}:vertex", particleId);
                @Position = @Position * 0.5 + pointSetRead("Position", at) * 0.5;
                """)));
        var attributes = new GraphBuilder();
        var lines = attributes.Add(PointSetTable.TopologyKind, "Chain as points", ("topology", "string", "Chain"));
        var set = attributes.Add(PointSetTable.OutputKind, "Point Set", ("name", "string", points));
        attributes.Wire(lines, set, "model", "points");
        root.AddChild(GraphLayers.AttributeLayerKind, "Attribute Graph", attributes.Graph);
        var nodes = new List<GraphNodeSnapshot>();
        var edges = new List<GraphConnectionSnapshot>();
        foreach (var (name, rule) in rules)
        {
            var source = Node(TopologyLayer.SourceKind, Text(TopologyLayer.SourceParameter, system));
            var output = Node(TopologyLayer.OutputKind, Text(TopologyLayer.OutputParameter, name));
            nodes.AddRange([source, rule, output]);
            edges.AddRange([new(source.Id, rule.Id, TopologyLayer.DrawPort), new(rule.Id, output.Id, TopologyLayer.DrawPort)]);
        }
        var graph = GraphLayers.Ensure(root.Graph, GraphLayer.Topology, out var layer);
        graph = graph with { Nodes = graph.Nodes.Select(node => node.Id == layer.Id ? node with { ChildGraph = new GraphSnapshot(nodes, edges) } : node).ToArray() };
        return RibbonTestGraphs.Direct(graph with { AutoDestroyWhenIdle = false }) with { FixedStepRate = FixedStepFixtures.Rate };

        static NodeParameterSnapshot Number(string id, double value) => new(id, "float", JsonSerializer.SerializeToElement(value));
        static JsonElement State(string id, uint capacity, string spawn, string update) => JsonSerializer.SerializeToElement(new GpuEditorState
        {
            Program = GpuSamples.CreateEmitter(capacity) with
            {
                Id = id, InitialBurst = 0, SpawnRate = 0,
                Kernels = [GpuDsl.Compile(spawn, "spawn", KernelStage.Spawn), GpuDsl.Compile(update, "update", KernelStage.Update)]
            },
            RendererSettings = new() { ["renderStep"] = new(SizeScale: 1) }
        }, GpuParticleEditorService.Json);
    }

    /// <summary>#648, owner-follow-ribbon.lfxp: the same effect at 30 steps a second with two Direct Draws that hang on the owner. "both" draws a
    /// sprite and a ribbon 2 m above it (the joints and the lines of an effect), "gpu ribbon" the Chain of the GPU particles at it.</summary>
    internal static GraphSnapshot RibbonsAtTheOwner()
    {
        var graph = FixedStepRibbons();
        GraphNodeSnapshot Named(string kind, params NodeParameterSnapshot[] parameters) => Node(new GraphNodeKind(kind), parameters);
        var (owner, offset, points) = (Named("OwnerMatrix"), Named("Transform", new NodeParameterSnapshot("position", "vector3", JsonSerializer.SerializeToElement(new[] { 0d, 2d, 0d }))), Named("RibbonPointList"));
        var (line, chain) = (Node(RibbonRendererCompiler.CpuTypeId), Node(RibbonRendererCompiler.CpuTypeId, Text(TopologyLayer.DrawParameter, "Chain"), Text(RendererBounds.ModeParameterId, RendererBounds.Fixed)));
        var sprite = CpuParticleSchema.CreateChild(DirectDrawSchema.Kind);
        var both = Named(DirectDrawSchema.KindName) with { Name = "both", ChildGraph = sprite with { Nodes = [.. sprite.Nodes, line] } };
        return RibbonTestGraphs.Direct(graph with
        {
            Nodes = [.. graph.Nodes, owner, offset, points, both, chain],
            Connections = [.. graph.Connections, new(owner.Id, offset.Id, "parent", "value"), new(offset.Id, both.Id, "drawMatrix", "value"),
                new(points.Id, both.Id, RibbonRendererSchema.PointsPin(line.Id)), new(owner.Id, chain.Id, "drawMatrix", "value")]
        }) with { FixedStepRate = FixedStepFixtures.OwnerFollowRate };
    }

    /// <summary>ribbon-order.lfxp (#634, #650): 100 GPU particles in a row, 0.05 m apart, each half transparent in a colour of its own, drawn by a
    /// Shortest Path that reaches only the next one, and by a Spatial whose wide strips lie over each other.</summary>
    internal static GraphSnapshot RibbonOrder()
    {
        NodeParameterSnapshot Number(string id, double value) => new(id, "float", JsonSerializer.SerializeToElement(value));
        const string system = "ribbons";
        (string Name, GraphNodeSnapshot Rule, double Width)[] rules =
        [
            ("Path", Node(TopologyLayer.ShortestPathKind, Number("radius", .07)), 1),
            ("Near", Node(TopologyLayer.SpatialKind, Number("radius", .4), Number("maxNeighbors", 6)), 6)
        ];
        var cards = rules.Select(rule =>
        {
            var card = Node(RibbonRendererCompiler.GpuTypeId, Text(TopologyLayer.DrawParameter, rule.Name), Number("width", rule.Width),
                Text(RendererBounds.ModeParameterId, RendererBounds.Fixed));
            return card with { ChildGraph = RibbonRendererCompiler.DefaultRenderGraph(card) };
        });
        var emitter = GpuSamples.CreateEmitter(128);
        var state = new GpuEditorState
        {
            Program = emitter with
            {
                Id = system, InitialBurst = 0, SpawnRate = 0,
                Kernels = [GpuDsl.Compile("""
                    @Position = float3(particleId * 0.05 - 2.5, 1, 0);
                    @Velocity = float3(0, 0, 0);
                    @Lifetime = 1000;
                    @Size = float2(0.1, 0.1);
                    @Color = float4(random(@Seed, 1u), random(@Seed, 2u), random(@Seed, 3u), 0.5);
                    """, "spawn", KernelStage.Spawn), GpuDsl.Compile("@Position += @Velocity * dt;", "update", KernelStage.Update)],
                // No sprites: they have no card here, so no place in the draw order, and the engine would choose between them and the first ribbon.
                Flow = [.. emitter.Flow.Where(step => step.Kind != FlowKind.RenderSprite)]
            }
        };
        var root = new GraphBuilder();
        var ribbons = root.AddChild("GpuParticle", system, new GraphSnapshot([ParticleEmission.Create(Guid.NewGuid(), 0, 100), .. cards], []),
            (GpuParticleEditorService.ParameterId, "gpuState", JsonSerializer.SerializeToElement(state, GpuParticleEditorService.Json)));
        root.SetParameter(ribbons, TopologyLayer.ProducerParameter, "string", system);
        var nodes = new List<GraphNodeSnapshot>();
        var edges = new List<GraphConnectionSnapshot>();
        foreach (var (name, rule, _) in rules)
        {
            var source = Node(TopologyLayer.SourceKind, Text(TopologyLayer.SourceParameter, system));
            var output = Node(TopologyLayer.OutputKind, Text(TopologyLayer.OutputParameter, name));
            nodes.AddRange([source, rule, output]);
            edges.AddRange([new(source.Id, rule.Id, TopologyLayer.DrawPort), new(rule.Id, output.Id, TopologyLayer.DrawPort)]);
        }
        var graph = GraphLayers.Ensure(root.Graph, GraphLayer.Topology, out var layer);
        graph = graph with { Nodes = graph.Nodes.Select(node => node.Id == layer.Id ? node with { ChildGraph = new GraphSnapshot(nodes, edges) } : node).ToArray() };
        return RibbonTestGraphs.Direct(graph with { AutoDestroyWhenIdle = false });
    }

    /// <summary>
    /// fixed-step-ribbon.lfxp and fixed-step-ribbon.txt: "ribbons ID", "reader ID" and one "draw RULE" per topology draw of
    /// the ribbons' program, in its order ("draw published" for the one that is only the Point Set).
    /// </summary>
    internal static void WriteFixedStepRibbons(string directory)
    {
        var graph = FixedStepRibbons();
        var package = SpawnableGroupPackage.Compile(graph);
        var draws = FixedStepRibbonDraws(package);
        File.WriteAllBytes(Path.Combine(directory, "fixed-step-ribbon.lfxp"), SpawnableGroupPackageBinary.Serialize(package));
        File.WriteAllLines(Path.Combine(directory, "fixed-step-ribbon.txt"),
            new[] { "ribbons", "reader" }.Select(name => $"{name} {graph.Nodes.Single(node => node.Name == name).Id:D}")
                .Concat(draws.Select(draw => "draw " + draw)));
        var order = RibbonOrder();
        File.WriteAllBytes(Path.Combine(directory, "ribbon-order.lfxp"), SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(order)));
        File.WriteAllLines(Path.Combine(directory, "ribbon-order.txt"), [$"ribbons {order.Nodes.Single(node => node.Name == "ribbons").Id:D}"]);
    }

    /// <summary>
    /// #277 what the ribbons of a fixed-step effect cost: a Trail, a Chain and a Shortest Path of GPU curl particles, each
    /// without a fixed step ("-free") and with one of 30 Hz ("-30": the timing plays 1/60 s frames, so every second frame
    /// has no step). For Tools/Benchmarks/measure-gpu-live.py --packages (time-determinism.md, "GPU ribbons between two steps").
    /// </summary>
    internal static void WriteFixedStepRibbonTimings(string directory)
    {
        static NodeParameterSnapshot Number(string id, double value) => new(id, "float", JsonSerializer.SerializeToElement(value));
        foreach (var (name, graph) in new[]
                 {
                     ("trail", GpuParticles(Node(TopologyLayer.TrailKind, Number("points", 16), Number("maxAge", 2)), 4096)),
                     ("chain", GpuParticles(Node(TopologyLayer.ChainKind), 4096)),
                     ("path", GpuParticles(Node(TopologyLayer.ShortestPathKind, Number("radius", 1), Number("maxDistance", 100)), 2048))
                 })
            foreach (var (step, rate) in new[] { ("free", 0), ("30", 30) })
                File.WriteAllBytes(Path.Combine(directory, $"gpu-live-ribbon-{name}-{step}.lfxp"), SpawnableGroupPackageBinary.Serialize(
                    SpawnableGroupPackage.Compile(RibbonTestGraphs.Direct(graph) with { FixedStepRate = rate })));
    }

    internal static string[] FixedStepRibbonDraws(SpawnableGroupPackage package)
    {
        using var programs = JsonDocument.Parse(package.RootGpuPrograms);
        var draws = programs.RootElement.GetProperty("programs").EnumerateArray().Select(program => program.GetProperty("delivery"))
            .Single(delivery => delivery.TryGetProperty("topologyDraws", out var list) && list.GetArrayLength() > 0).GetProperty("topologyDraws")
            .EnumerateArray().Select(draw => draw.TryGetProperty("publishOnly", out var only) && only.GetBoolean()
                ? "published" : draw.GetProperty("rule").GetString()!).ToArray();
        Require(draws.Order().SequenceEqual(new[] { "chain", "custom", "published", "shortestPath", "trail" }),
            "Four ribbons are drawn and the chain is built once more for its Point Set: " + string.Join(", ", draws));
        return draws;
    }
}
