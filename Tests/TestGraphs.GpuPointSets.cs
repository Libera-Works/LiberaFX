using System.Text.Json;
using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Graph;
using LiberaFx.Converter.Cpu;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.Assets;

// #140 GPU Point Set sources (docs/design/gpu-point-set-sources.md): the test effect behind gpu-point-set-source.lfxp.
// GPU "Swarm" keeps 16 still particles on a row; Particle Points make them the Point Set "Swarm Points" and Topology
// Points make the Chain topology "Swarm Chain" through them the line set "Swarm Lines". GPU "Copy" moves particle i onto
// point i of Swarm Points every frame (one frame late, on the GPU); the CPU system "Echo" is born on Swarm Points (read
// back, 2-3 frames late).
internal static partial class TestGraphs
{
    public const string GpuPointSetSwarm = "Swarm", GpuPointSetPoints = "Swarm Points", GpuPointSetChain = "Swarm Chain",
        GpuPointSetLines = "Swarm Lines", GpuPointSetCopy = "Copy";
    public const int GpuPointSetParticles = 16;

    public static GraphSnapshot GpuPointSetSources()
    {
        var root = new GraphBuilder();
        root.Comment("GPU Point Set sources (#140) · GPU Swarm → Particle Points / Topology Points → GPU Copy (GPU, 1 frame) and CPU Echo (readback, 2-3 frames)\n" +
            "GPU Swarm に 16 個の静止した粒を並べ、Particle Points で Point Set「Swarm Points」、Chain の Topology を Topology Points で線の Point Set「Swarm Lines」にします。GPU Copy は i 番目の粒を Swarm Points の i 番目の点に毎フレーム移し（GPU、1 フレーム遅れ）、CPU Echo は Swarm Points の点から生まれます（読み戻し、2〜3 フレーム遅れ）。");
        root.System(false, 0, 30, 1, [1, .6, .2, 1], pointSet: GpuPointSetPoints, pointSetDomain: "vertex", name: "Echo", size: .05);
        var swarm = root.AddChild("GpuParticle", GpuPointSetSwarm, new GraphSnapshot([ParticleEmission.Create(Guid.NewGuid(), 0, GpuPointSetParticles)], []),
            (GpuParticleEditorService.ParameterId, "gpuState", JsonSerializer.SerializeToElement(State("swarm", 64, """
                @Position = float3(particleId * 0.25 - 2, 1, 0);
                @Velocity = float3(0, 0, 0);
                @Lifetime = 1000;
                @Size = float2(0.1, 0.2);
                @Color = float4(0.2, 0.4, 0.6, 1);
                """, "@Velocity = float3(0, 0, 0);"), GpuParticleEditorService.Json)));
        root.SetParameter(swarm, TopologyLayer.ProducerParameter, "string", GpuPointSetSwarm);
        root.AddChild("GpuParticle", GpuPointSetCopy, new GraphSnapshot([ParticleEmission.Create(Guid.NewGuid(), 0, GpuPointSetParticles)], []),
            (GpuParticleEditorService.ParameterId, "gpuState", JsonSerializer.SerializeToElement(State("copy", GpuPointSetParticles, """
                @Position = float3(0, -5, 0);
                @Velocity = float3(0, 0, 0);
                @Lifetime = 1000;
                @Size = float2(0.05, 0.05);
                @Color = float4(1, 1, 1, 1);
                """, $$"""
                let at = pointSetSample("{{GpuPointSetPoints}}:vertex", particleId);
                @Position = pointSetRead("Position", at) + float3(0, 0, 1);
                @Velocity = float3(0, 0, 0);
                """), GpuParticleEditorService.Json)));

        var attributes = new GraphBuilder();
        var points = attributes.Add(PointSetTable.ParticlesKind, "Swarm as points", ("system", "string", GpuPointSetSwarm));
        var pointsOut = attributes.Add(PointSetTable.OutputKind, "Point Set", ("name", "string", GpuPointSetPoints));
        attributes.Wire(points, pointsOut, "model", "points");
        var lines = attributes.Add(PointSetTable.TopologyKind, "Chain as lines", ("topology", "string", GpuPointSetChain));
        var linesOut = attributes.Add(PointSetTable.OutputKind, "Point Set (lines)", ("name", "string", GpuPointSetLines));
        attributes.Wire(lines, linesOut, "model", "points");
        root.AddChild(GraphLayers.AttributeLayerKind, "Attribute Graph", attributes.Graph);
        var topology = new GraphBuilder();
        var source = topology.Add("TopologySource", GpuPointSetSwarm, (TopologyLayer.SourceParameter, "string", GpuPointSetSwarm));
        var rule = topology.Add("TopologyChain", "Birth order", ("maxSegment", "float", 1d));
        var output = topology.Add("TopologyOutput", GpuPointSetChain, (TopologyLayer.OutputParameter, "string", GpuPointSetChain));
        topology.Wire(source, rule, TopologyLayer.DrawPort);
        topology.Wire(rule, output, TopologyLayer.DrawPort);
        var graph = GraphLayers.Ensure(root.Graph, GraphLayer.Topology, out var layer);
        return graph with { Nodes = graph.Nodes.Select(node => node.Id == layer.Id ? node with { ChildGraph = topology.Graph } : node).ToArray() };

        static GpuEditorState State(string id, int capacity, string spawnCode, string updateCode) => GpuPointSetState(id, capacity, spawnCode, updateCode);
    }

    public const string GpuEventSparks = "Sparks", GpuEventDeaths = "Spark deaths", GpuEventEmits = "Spark emits", GpuEventGlitter = "Spark glitter", GpuEventGlitterCopy = "Glitter copy",
        GpuEventPairs = "Pairs", GpuEventLinks = "Snapped links", GpuEventLinkCopy = "Link copy", GpuEventLinkEcho = "Link echo";

    /// <summary>
    /// #175 GPU Event Points (test fixture): 16 GPU sparks in a row (x = id × 0.25 − 2, y = 1) that each fire Emit Event
    /// once they are older than 0.1 s and die at 0.2 + id × 0.01 s. "Spark deaths" (deaths) and "Spark emits" (Emit Event)
    /// are their Event Points; GPU Copy moves particle i to the i-th death of the previous frame (y + 1), CPU Echo is born
    /// from the deaths read back.
    /// #347 names and Velocity: a spark of an even id fires "Glitter", one whose id % 4 is not 2 fires "Smoke" (so id 0, 4, 8, 12 fire both in one
    /// step); "Spark glitter" holds the first name. GPU Glitter copy puts particle i at the Velocity of its point i, 100000 times as large: (0, 0, id + 1).
    /// #193 broken links: four GPU Pairs snap their link at 0.25 s, by the second of their two Constraints (#469); "Snapped links" holds them, GPU Link copy puts particle i at
    /// (PointA, PointB, stretch) of link i, CPU Link echo is born from the links read back.
    /// </summary>
    public static GraphSnapshot GpuEventPointSources()
    {
        var root = new GraphBuilder();
        root.System(false, 0, 30, 1, [1, .6, .2, 1], pointSet: GpuEventDeaths, pointSetDomain: "vertex", name: "Echo", size: .05);
        var sparks = root.AddChild("GpuParticle", GpuEventSparks, new GraphSnapshot([ParticleEmission.Create(Guid.NewGuid(), 0, GpuPointSetParticles)], []),
            (GpuParticleEditorService.ParameterId, "gpuState", JsonSerializer.SerializeToElement(GpuPointSetState("sparks", 64, """
                @Position = float3(particleId * 0.25 - 2, 1, 0);
                @Velocity = float3(0, 0, 0.00001 * (particleId + 1));
                @Lifetime = 0.2 + particleId * 0.01;
                @Size = float2(0.1, 0.1);
                @Color = float4(1, 0.5, 0.1, 1);
                """, """
                let old = saturate((@Age - 0.1) * 1000);
                let quarter = frac(particleId * 0.25);
                let glitter = emitEvent("Glitter", old * (1 - 2 * frac(particleId * 0.5)));
                let smoke = emitEvent("Smoke", old * saturate(abs(quarter - 0.5) * 8));
                @Velocity = float3(0, 0, 0.00001 * (particleId + 1));
                """), GpuParticleEditorService.Json)));
        root.SetParameter(sparks, TopologyLayer.ProducerParameter, "string", GpuEventSparks);
        root.AddChild("GpuParticle", GpuPointSetCopy, new GraphSnapshot([ParticleEmission.Create(Guid.NewGuid(), 0, GpuPointSetParticles)], []),
            (GpuParticleEditorService.ParameterId, "gpuState", JsonSerializer.SerializeToElement(GpuPointSetState("copy", GpuPointSetParticles, """
                @Position = float3(0, -5, 0);
                @Velocity = float3(0, 0, 0);
                @Lifetime = 1000;
                @Size = float2(0.05, 0.05);
                @Color = float4(1, 1, 1, 1);
                """, $$"""
                let at = pointSetSample("{{GpuEventDeaths}}:vertex", particleId);
                let count = pointSetCount("{{GpuEventDeaths}}:points");
                @Position = select(lessthan(particleId, count), pointSetRead("Position", at) + float3(0, 1, 0), @Position);
                @Velocity = float3(0, 0, 0);
                """), GpuParticleEditorService.Json)));
        root.AddChild("GpuParticle", GpuEventGlitterCopy, new GraphSnapshot([ParticleEmission.Create(Guid.NewGuid(), 0, 2)], []),
            (GpuParticleEditorService.ParameterId, "gpuState", JsonSerializer.SerializeToElement(GpuPointSetState("glitterCopy", 2, """
                @Position = float3(0, -5, 0);
                @Velocity = float3(0, 0, 0);
                @Lifetime = 1000;
                @Size = float2(0.05, 0.05);
                @Color = float4(1, 1, 1, 1);
                """, $$"""
                let at = pointSetSample("{{GpuEventGlitter}}:vertex", particleId);
                let count = pointSetCount("{{GpuEventGlitter}}:points");
                @Position = select(lessthan(particleId, count), pointSetRead("Velocity:Float3", at) * 100000, @Position);
                @Velocity = float3(0, 0, 0);
                """, burst: 2), GpuParticleEditorService.Json)));
        root.System(false, 0, 30, 1, [1, .2, .2, 1], pointSet: GpuEventLinks, pointSetDomain: "vertex", name: GpuEventLinkEcho, size: .05);
        var pairsState = GpuPointSetState("pairs", 8, "@Lifetime = 1;", "@Velocity = float3(0, 0, 0);");
        var snap = GpuConstraintSamples.CreateSnap() with { Resources = pairsState.Program.Resources, Flow = pairsState.Program.Flow };
        var pairs = root.AddChild("GpuParticle", GpuEventPairs, new GraphSnapshot([ParticleEmission.Create(Guid.NewGuid(), 0, 8)], []),
            (GpuParticleEditorService.ParameterId, "gpuState", JsonSerializer.SerializeToElement(pairsState, GpuParticleEditorService.Json)));
        root.SetParameter(pairs, TopologyLayer.ProducerParameter, "string", GpuEventPairs);
        root.AddChild("GpuParticle", GpuEventLinkCopy, new GraphSnapshot([ParticleEmission.Create(Guid.NewGuid(), 0, 4)], []),
            (GpuParticleEditorService.ParameterId, "gpuState", JsonSerializer.SerializeToElement(GpuPointSetState("linkCopy", 4, """
                @Position = float3(0, -5, 0);
                @Velocity = float3(0, 0, 0);
                @Lifetime = 1000;
                @Size = float2(0.05, 0.05);
                @Color = float4(1, 1, 1, 1);
                """, $$"""
                let at = pointSetSample("{{GpuEventLinks}}:vertex", particleId);
                let count = pointSetCount("{{GpuEventLinks}}:points");
                let uv = pointSetRead("UV0", at);
                let link = float3(pointSetRead("PointA:Float", at), pointSetRead("PointB:Float", at), uv.x);
                @Position = select(lessthan(particleId, count), link, @Position);
                @Velocity = float3(0, 0, 0);
                """, burst: 4), GpuParticleEditorService.Json)));
        var attributes = new GraphBuilder();
        foreach (var (name, system, kind, fired) in new[]
            { (GpuEventDeaths, GpuEventSparks, "death", ""), (GpuEventEmits, GpuEventSparks, "emitted", ""), (GpuEventLinks, GpuEventPairs, "broken", ""),
                (GpuEventGlitter, GpuEventSparks, "emitted", "Glitter") })
        {
            var events = attributes.Add(PointSetTable.EventsKind, name, ("system", "string", system), ("events", "string", kind), (EventNames.Parameter, "string", fired));
            var output = attributes.Add(PointSetTable.OutputKind, "Point Set", ("name", "string", name));
            attributes.Wire(events, output, "model", "points");
        }
        root.AddChild(GraphLayers.AttributeLayerKind, "Attribute Graph", attributes.Graph);
        var graph = root.Graph;
        return graph with
        {
            Nodes = graph.Nodes.Select(node => node.Id == pairs
                ? WithGpuConstraints(node, snap, [[(GpuConstraintSamples.Links, 0)], []], GpuConstraintSamples.ChainBreak, 2) : node).ToArray()
        };
    }

    private static GpuEditorState GpuPointSetState(string id, int capacity, string spawnCode, string updateCode, int burst = GpuPointSetParticles)
    {
        var spawn = GpuDsl.Compile(spawnCode, "spawn", KernelStage.Spawn);
        var update = GpuDsl.Compile(updateCode, "update", KernelStage.Update);
        var program = GpuSamples.CreateEmitter((uint)capacity) with { Id = id, InitialBurst = (uint)burst, SpawnRate = 0, Kernels = [spawn, update] };
        return new GpuEditorState { Program = program, RendererSettings = new() { ["renderStep"] = new(SizeScale: 1) } };
    }
}
