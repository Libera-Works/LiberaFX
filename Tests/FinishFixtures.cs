using System.Text.Json;
using LiberaFx.Converter.Cpu;
using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.Samples;

namespace LiberaFx.Tests;

// #290 Finish (docs/design/game-api.md §6): the effects the engine checks play. --finish-fixtures DIR writes
//   finish.lfxp          a CPU and a GPU system at the root (30 per second, 2 s each), a Spawnable instance of 10 s,
//                        End automatically when idle off
//   finish-forever.lfxp  a GPU burst that never dies
//   finish-auto.lfxp     a GPU burst of 0.5 s with End automatically when idle on
//   finish-delayed.lfxp  the same burst 0.5 s after On Start, through a Delay at the root (#393)
//   finish-cpu-rockets-fixed.lfxp                      CpuRockets with a Fixed Step of 30 Hz
//   finish-gpu-rockets.lfxp, finish-cpu-rockets.lfxp   GpuRockets and CpuRockets below, End automatically when idle off
//   finish-gpu-rockets-auto.lfxp                       the same GPU effect with it on: it ends by itself
//   finish-launch.lfxp   LaunchedLoop below, End automatically when idle on
// and finish.txt ("<role> <node id>"). In the first four the Update program of each system writes what the particle reads
// from Finish State into its position, (side + Is Finishing, Time Since Finish, Progress) with side = -3 (CPU) or 3
// (GPU), and the Render Graph shows white x (1 - Progress) in colour and alpha: at the end nothing is visible. Owner Destroy of the
// instance sends the Output Signal "ownerEnded", On Destroy of the root sends "finished".
internal static class FinishFixtures
{
    internal const double Life = 2, ChildLife = 10, AutoLife = 0.5, Side = 3;
    internal const int Burst = 16;

    internal static void Write(string directory)
    {
        Directory.CreateDirectory(directory);
        var lines = new List<string>();
        foreach (var (name, graph) in new[] { ("finish", Graph()), ("finish-forever", Forever()), ("finish-auto", Automatic()), ("finish-delayed", Delayed()),
            ("finish-gpu-rockets", GpuRockets()), ("finish-gpu-rockets-auto", GpuRockets(automatic: true)), ("finish-cpu-rockets", CpuRockets()),
            ("finish-cpu-rockets-fixed", CpuRockets() with { FixedStepRate = 30 }),
            ("finish-launch", LaunchedLoop()) })
        {
            GraphValidator.ValidateDocument(graph);
            File.WriteAllBytes(Path.Combine(directory, name + ".lfxp"), SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph)));
            lines.AddRange(graph.Nodes.Where(node => node.Name is "cpu" or "gpu" or "child" or "Rockets" or "Sparks" or "explosion").Select(node => $"{name}.{node.Name!.ToLowerInvariant()} {node.Id:D}"));
        }
        File.WriteAllLines(Path.Combine(directory, "finish.txt"), lines);
        Console.WriteLine($"Finish fixtures written to {directory}.");
    }

    internal static GraphSnapshot Graph() => Root([Cpu(), Gpu(Life, rate: 30), Child()], automatic: false);
    internal static GraphSnapshot Forever() => Root([Gpu(1_000_000, rate: 0)], automatic: false);
    internal static GraphSnapshot Automatic() => Root([Gpu(AutoLife, rate: 0)], automatic: true);

    internal static GraphSnapshot Delayed()
    {
        var gpu = Gpu(AutoLife, rate: 0);
        var fed = ParticleEmission.Create(gpu.Id, 0, 0, Burst, true);
        gpu = gpu with { ChildGraph = gpu.ChildGraph! with { Nodes = gpu.ChildGraph.Nodes.Select(node => node.Kind == fed.Kind ? fed : node).ToArray() } };
        var start = Node("OnStart");
        var delay = Node("Delay", Parameter("seconds", "float", AutoLife));
        var graph = Root([gpu], automatic: true);
        return graph with
        {
            Nodes = [.. graph.Nodes, start, delay],
            Connections = [.. graph.Connections, new(start.Id, delay.Id, "signal", "then"),
                new(delay.Id, gpu.Id, ParticleEmission.PortId(ParticleEmission.DerivedId(gpu.Id, "burstSignal")), "then")]
        };
    }

    internal static GraphSnapshot WithSparkLife(GraphSnapshot graph, string seconds) => graph with
    {
        Nodes = graph.Nodes.Select(node =>
        {
            if (node.Name != ParticleSamples.GpuFireworksSparks) return node;
            var state = GpuParticleEditorService.ReadState(node);
            state = state with { Program = state.Program with { Kernels = [SparkSpawn(seconds), state.Program.Kernels[1]] } };
            return node with { Parameters = [.. node.Parameters!.Where(item => item.Id != GpuParticleEditorService.ParameterId),
                new(GpuParticleEditorService.ParameterId, "gpuState", JsonSerializer.SerializeToElement(state, GpuParticleEditorService.Json))] };
        }).ToArray()
    };

    private static KernelGraph SparkSpawn(string seconds) => GpuDsl.Compile($$"""
        let at = pointSetSample("{{ParticleSamples.GpuFireworksDeaths}}:vertex", floor(spawnIndex / {{ParticleSamples.GpuFireworksPerEvent}}));
        @Position = pointSetRead("Position", at);
        @Velocity = float3(0, 0, 0);
        @Lifetime = {{seconds}};
        @Size = float2(0.08, 0.08);
        @Color = float4(1, 0.4, 0.1, 1);
        """, "spawn", KernelStage.Spawn);

    // 8 rockets fired at the start and 24 (GPU) or 40 (CPU) sparks of 0.5 s per rocket that dies: the event
    // checks' graphs as one shot. GPU rockets die at 0.3 to 0.65 s and count on the GPU, CPU ones all at 0.5 s.
    internal static GraphSnapshot GpuRockets(bool automatic = false) =>
        WithSparkLife(ParticleSamples.GpuEventRockets(), "0.5") with { AutoDestroyWhenIdle = automatic };

    /// <summary>The same with the sparks counting their own deaths: every spark makes sparks, so there is no last one.</summary>
    internal static GraphSnapshot GpuEndlessSparks()
    {
        var graph = GpuRockets();
        static GraphNodeSnapshot Own(GraphNodeSnapshot node) => node.Kind.Value != PointSetTable.EventsKind ? node : node with
        {
            Parameters = [.. node.Parameters!.Where(item => item.Id != "system"), Parameter("system", "string", ParticleSamples.GpuFireworksSparks)]
        };
        return graph with { Nodes = graph.Nodes.Select(node => node.Kind.Value != GraphLayers.AttributeLayerKind ? node
            : node with { ChildGraph = node.ChildGraph! with { Nodes = node.ChildGraph.Nodes.Select(Own).ToArray() } }).ToArray() };
    }

    /// <summary>automatic: the rockets and sparks alone, with End automatically when idle on.</summary>
    internal static GraphSnapshot CpuRockets(bool automatic = false)
    {
        var graph = ParticleSamples.CpuEventRockets();
        static GraphNodeSnapshot Short(GraphNodeSnapshot node) => node.Name == "Life" && node.Kind.Value == "Float"
            ? node with { Parameters = [Parameter("value", "float", 0.5)] }
            : node.ChildGraph is { } child ? node with { ChildGraph = child with { Nodes = child.Nodes.Select(Short).ToArray() } } : node;
        static GraphNodeSnapshot Once(GraphNodeSnapshot rockets) => rockets with { ChildGraph = rockets.ChildGraph! with {
            Nodes = rockets.ChildGraph.Nodes.Select(stage => stage.Kind.Value == "ParticleEmission" ? ParticleEmission.Create(Guid.NewGuid(), 0, 8) : stage).ToArray() } };
        return graph with
        {
            AutoDestroyWhenIdle = automatic,
            // "cpu" outlives them, so the effect still plays when a test looks for sparks that must not come.
            Nodes = graph.Nodes.Select(node => node.Name == "Rockets" ? Once(Short(node)) : node.Name == "Sparks" ? Short(node) : node)
                .Concat(automatic ? [] : new[] { Cpu(rate: 0) }).ToArray()
        };
    }

    // "Ending an effect with a Signal" in docs/site/signals-and-lifecycle.md. On Start: "launch" (a burst of 0.5 s) and,
    // 0.5 s later, "flight" (30 per second, without an end). The game's Input Signal "hit": flight's End input (Force
    // Current) and "explosion" (a burst of 0.5 s). Then nothing is left to do and the effect ends by itself.
    internal static GraphSnapshot EndedBySignal() => SignalEnded(launched: false);

    // The same effect without the Delay: the launch's own end (Destroy) starts the flight.
    internal static GraphSnapshot LaunchedLoop() => SignalEnded(launched: true);

    private static GraphSnapshot SignalEnded(bool launched)
    {
        static GraphNodeSnapshot Group(string name, double rate, params GraphNodeSnapshot[] end) => Node("SpawnableGroup") with
        {
            Name = name, ChildGraph = new GraphSnapshot([Cpu(AutoLife, rate), .. end], end is [var signal, var force] ? [new(signal.Id, force.Id, "signal", "then")] : [])
        };
        static GraphNodeSnapshot Life() => Node("LifeTime", Parameter("seconds", "float", AutoLife));
        static GraphNodeSnapshot Both() => Node("Sequence", Parameter("outputs", "int", 2));
        var input = Node("SpawnInputSignal") with { Name = "End" };
        var launch = Group("launch", 0, Life());
        var flight = Group("flight", 30, input, Node("ForceCurrent"));
        var explosion = Group("explosion", 0, Life());
        var start = Node("OnStart");
        var started = Both();
        var delay = Node("Delay", Parameter("seconds", "float", AutoLife));
        var hit = Node("InputSignal", Parameter("name", "string", "hit"));
        var wasHit = Both();
        var destroy = Node("OnDestroy");
        var finished = Signal("finished");
        GraphNodeSnapshot[] beginning = launched ? [start] : [start, started, delay];
        GraphConnectionSnapshot[] begins = launched
            ? [new(start.Id, launch.Id, "spawn", "then"), new(launch.Id, flight.Id, "spawn", "destroy")]
            : [new(start.Id, started.Id, "signal", "then"), new(started.Id, launch.Id, "spawn", "then_0"),
                new(started.Id, delay.Id, "signal", "then_1"), new(delay.Id, flight.Id, "spawn", "then")];
        return new GraphSnapshot([launch, flight, explosion, .. beginning, hit, wasHit, destroy, finished],
        [
            .. begins,
            new(hit.Id, wasHit.Id, "signal", "then"), new(wasHit.Id, flight.Id, SpawnableGroupSchema.PortId(input.Id), "then_0"),
            new(wasHit.Id, explosion.Id, "spawn", "then_1"), new(destroy.Id, finished.Id, "signal", "then")
        ]) with { AutoDestroyWhenIdle = true };
    }

    private static GraphSnapshot Root(GraphNodeSnapshot[] systems, bool automatic)
    {
        var destroy = Node("OnDestroy");
        var finished = Signal("finished");
        var nodes = systems.Concat([destroy, finished]).ToList();
        var edges = new List<GraphConnectionSnapshot> { new(destroy.Id, finished.Id, "signal", "then") };
        if (systems.FirstOrDefault(node => node.Name == "child") is { } child)
        {
            var start = Node("OnStart");
            var ended = Signal("ownerEnded");
            nodes.AddRange([start, ended]);
            edges.Add(new(start.Id, child.Id, "spawn", "then"));
            edges.Add(new(child.Id, ended.Id, "signal", SpawnableGroupSchema.OutputPortId(
                child.ChildGraph!.Nodes.Single(node => node.Kind.Value == "SpawnOutputSignal").Id)));
        }
        return new GraphSnapshot(nodes, edges) with { AutoDestroyWhenIdle = automatic };
    }

    internal static GraphNodeSnapshot Signal(string name) => Node("OutputSignal", Parameter("name", "string", name));

    private static GraphNodeSnapshot Child()
    {
        var life = Node("LifeTime", Parameter("seconds", "float", ChildLife));
        var owner = Node("OwnerDestroy");
        var output = Node("SpawnOutputSignal");
        return Node("SpawnableGroup") with
        {
            Name = "child", ChildGraph = new GraphSnapshot([life, owner, output], [new(owner.Id, output.Id, "signal", "then")])
        };
    }

    // finish: its Update writes the Finish State; a file with that cannot be brought to a card of today (no node for isFinishing).
    internal static GraphNodeSnapshot Gpu(double life, double rate, bool finish = true)
    {
        var spawn = GpuDsl.Compile(FormattableString.Invariant($"""
            @Position = float3({Side}, 0, 0);
            @Velocity = float3(0, 0, 0);
            @Lifetime = {life};
            @Size = float2(0.5, 0.5);
            @Color = float4(1, 1, 1, 1);
            """), "spawn", KernelStage.Spawn);
        var update = GpuDsl.Compile(finish ? FormattableString.Invariant($"@Position = float3({Side} + isFinishing, timeSinceFinish, finishProgress);")
            : "@Position += @Velocity * dt;",
            "update", KernelStage.Update);
        var state = new GpuEditorState();
        var program = state.Program with { Capacity = 256, InitialBurst = Burst, SpawnRate = rate, Kernels = [spawn, update] };
        state = state with { Program = program, ResourceAssetPaths = program.Resources.ToDictionary(r => r.Id, _ => "builtin:white") };
        var id = Guid.NewGuid();
        var definition = Definition("GpuParticle");
        // The card keeps the parameters that tie it to the program's draw step.
        var child = GpuRenderGraph.Synchronize(new GraphSnapshot([ParticleEmission.Create(id, rate, Burst)], []), state, id);
        child = child with { Nodes = child.Nodes.Select(node => node.Kind == GpuRenderGraph.SpriteRendererKind
            ? node with { ChildGraph = Faded(node.Kind).ChildGraph } : node).ToArray() };
        return new GraphNodeSnapshot(id, definition.Kind, "gpu", 0, 0, definition.PortType, definition.PortCategory,
            Parameters: [new(GpuParticleEditorService.ParameterId, "gpuState", JsonSerializer.SerializeToElement(state, GpuParticleEditorService.Json))],
            ChildGraph: child);
    }

    internal static GraphNodeSnapshot Cpu(double life = Life, double rate = 30)
    {
        var kind = Definition("CpuParticle").Kind;
        var child = CpuParticleSchema.CreateChild(kind);
        return Node("CpuParticle", Parameter("rate", "float", rate), Parameter("burst", "int", Burst), Parameter("capacity", "int", 256)) with
        {
            Name = "cpu",
            ChildGraph = child with
            {
                Nodes = child.Nodes.Select(node => CpuParticleSchema.Name(node.Kind) switch
                {
                    "CpuParticleSpawn" => node with { ChildGraph = SpawnStage(node.ChildGraph!, life) },
                    "CpuParticleUpdate" => node with { ChildGraph = UpdateStage() },
                    "CpuParticleSpriteDraw" => Faded(node.Kind) with { Id = node.Id, Parameters = [Parameter("assetPath", "string", "builtin:white")] },
                    _ => node
                }).ToArray()
            }
        };
    }

    private static GraphSnapshot SpawnStage(GraphSnapshot stage, double seconds)
    {
        var output = stage.Nodes.Single(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleAttributesOutput");
        var position = Node("FloatX3", Parameter("value", "vector3", new[] { -Side, 0, 0 }));
        var size = Node("FloatX2", Parameter("value", "vector2", new[] { 0.5, 0.5 }));
        var life = Node("Float", Parameter("value", "float", seconds));
        return stage with
        {
            Nodes = [.. stage.Nodes, position, size, life],
            Connections = [.. stage.Connections.Where(edge => !(edge.TargetNodeId == output.Id && edge.TargetPortId is "position" or "size" or "life")),
                new(position.Id, output.Id, "position", null), new(size.Id, output.Id, "size", null), new(life.Id, output.Id, "life", null)]
        };
    }

    private static GraphSnapshot UpdateStage()
    {
        var entry = Node("CpuParticleStageEvent");
        var output = Node("CpuParticleAttributesOutput");
        var finish = Node("FinishState");
        var finishing = Node("BoolToFloat");
        var side = Node("Add", Parameter("b", "float", -Side));
        var position = Node("ComposeVector3");
        return new GraphSnapshot([entry, output, finish, finishing, side, position],
        [
            new(entry.Id, output.Id, "signal", "then"), new(finish.Id, finishing.Id, "a", "finishing"), new(finishing.Id, side.Id, "a", null),
            new(side.Id, position.Id, "x", null), new(finish.Id, position.Id, "y", "time"), new(finish.Id, position.Id, "z", "progress"),
            new(position.Id, output.Id, "position", "value")
        ]);
    }

    /// <summary>A sprite renderer whose Render Graph shows white × (1 - Progress).</summary>
    internal static GraphNodeSnapshot Faded(GraphNodeKind kind)
    {
        var definition = GraphNodeDefinition.Find(kind)!;
        var graph = RenderGraphSchema.CreateDefault(kind);
        var output = graph.Nodes.Single(node => node.Kind.Value == RenderGraphSchema.OutputKind);
        var finish = Node("FinishState");
        var fade = Node("Subtract", Parameter("a", "float", 1d));
        var color = Node("ComposeVector4");
        var typed = Node("Vector4ToColor");
        return new GraphNodeSnapshot(Guid.NewGuid(), kind, definition.Name, 0, 0, definition.PortType, definition.PortCategory, ChildGraph: graph with
        {
            Nodes = [.. graph.Nodes, finish, fade, color, typed],
            Connections = [.. graph.Connections.Where(edge => edge.TargetNodeId != output.Id || edge.TargetPortId != "color"),
                new(finish.Id, fade.Id, "b", "progress"), .. new[] { "r", "g", "b", "a" }.Select(lane => new GraphConnectionSnapshot(fade.Id, color.Id, lane, null)), new(color.Id, typed.Id, "a", "value"),
                new(typed.Id, output.Id, "color", null)]
        });
    }

    private static GraphNodeDefinition Definition(string name) =>
        GraphNodeDefinition.All.Single(item => item.TypeName == name && (item.Namespace == "LiberaFx" || name.StartsWith("GpuParticle", StringComparison.Ordinal)));
    internal static GraphNodeSnapshot Node(string name, params NodeParameterSnapshot[] parameters)
    {
        var definition = Definition(name);
        return new GraphNodeSnapshot(Guid.NewGuid(), definition.Kind, definition.Name, 0, 0, definition.PortType, definition.PortCategory,
            Parameters: parameters.Length == 0 ? null : parameters);
    }
    internal static NodeParameterSnapshot Parameter<T>(string id, string type, T value) => new(id, type, JsonSerializer.SerializeToElement(value));
}
