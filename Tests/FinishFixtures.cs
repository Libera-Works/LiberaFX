using System.Text.Json;
using LiberaFx.Converter.Cpu;
using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Gpu;

namespace LiberaFx.Tests;

// #290 Finish (docs/design/game-api.md §6): the effects the engine checks play. --finish-fixtures DIR writes
//   finish.lfxp          a CPU and a GPU system at the root (30 per second, 2 s each), a Spawnable instance of 10 s,
//                        End automatically when idle off
//   finish-forever.lfxp  a GPU burst that never dies
//   finish-auto.lfxp     a GPU burst of 0.5 s with End automatically when idle on
// and finish.txt ("<role> <node id>"). In every effect the Update program of each system writes what the particle reads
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
        foreach (var (name, graph) in new[] { ("finish", Graph()), ("finish-forever", Forever()), ("finish-auto", Automatic()) })
        {
            GraphValidator.ValidateDocument(graph);
            File.WriteAllBytes(Path.Combine(directory, name + ".lfxp"), SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph)));
            lines.AddRange(graph.Nodes.Where(node => node.Name is "cpu" or "gpu" or "child").Select(node => $"{name}.{node.Name} {node.Id:D}"));
        }
        File.WriteAllLines(Path.Combine(directory, "finish.txt"), lines);
        Console.WriteLine($"Finish fixtures written to {directory}.");
    }

    internal static GraphSnapshot Graph() => Root([Cpu(), Gpu(Life, rate: 30), Child()], automatic: false);
    internal static GraphSnapshot Forever() => Root([Gpu(1_000_000, rate: 0)], automatic: false);
    internal static GraphSnapshot Automatic() => Root([Gpu(AutoLife, rate: 0)], automatic: true);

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

    private static GraphNodeSnapshot Signal(string name) => Node("OutputSignal", Parameter("name", "string", name));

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

    internal static GraphNodeSnapshot Gpu(double life, double rate)
    {
        var spawn = GpuDsl.Compile(FormattableString.Invariant($"""
            @Position = float3({Side}, 0, 0);
            @Velocity = float3(0, 0, 0);
            @Lifetime = {life};
            @Size = float2(0.5, 0.5);
            @Color = float4(1, 1, 1, 1);
            """), "spawn", KernelStage.Spawn);
        var update = GpuDsl.Compile(FormattableString.Invariant($"@Position = float3({Side} + isFinishing, timeSinceFinish, finishProgress);"),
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

    internal static GraphNodeSnapshot Cpu()
    {
        var kind = Definition("CpuParticle").Kind;
        var child = CpuParticleSchema.CreateChild(kind);
        return Node("CpuParticle", Parameter("rate", "float", 30d), Parameter("burst", "int", Burst), Parameter("capacity", "int", 256)) with
        {
            Name = "cpu",
            ChildGraph = child with
            {
                Nodes = child.Nodes.Select(node => CpuParticleSchema.Name(node.Kind) switch
                {
                    "CpuParticleSpawn" => node with { ChildGraph = SpawnStage(node.ChildGraph!) },
                    "CpuParticleUpdate" => node with { ChildGraph = UpdateStage() },
                    "CpuParticleSpriteDraw" => Faded(node.Kind) with { Id = node.Id, Parameters = [Parameter("assetPath", "string", "builtin:white")] },
                    _ => node
                }).ToArray()
            }
        };
    }

    private static GraphSnapshot SpawnStage(GraphSnapshot stage)
    {
        var output = stage.Nodes.Single(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleAttributesOutput");
        var position = Node("FloatX3", Parameter("value", "vector3", new[] { -Side, 0, 0 }));
        var size = Node("FloatX2", Parameter("value", "vector2", new[] { 0.5, 0.5 }));
        var life = Node("Float", Parameter("value", "float", Life));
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
