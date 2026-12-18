using System.Text.Json;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Compilation;
using LiberaFx.Services.Gpu;
using LiberaFx.Converter.Gpu;

namespace LiberaFx.Tests;

// #224 Spawn timing (docs/design/time-determinism.md, "Start step"): Play runs Core's start step, a zero-delta advance
// at effect time 0. The t = 0 burst is born there, on CPU and GPU alike, and no time passes; each engine frame after
// that advances by its delta. One effect holds a CPU and a GPU system with the same burst of Count particles at Spawn,
// moving at Speed along +X with no other force. Engine checks (Unreal Libera.Runtime.SpawnTiming, Unity
// LiberaSpawnTimingVerification, Godot spawn_timing_smoke) read both systems right after Play and after each of the
// first Frames frames of 1/60 s: both hold Count particles from Play on, at x = Spawn.x + Speed × frame / 60.
// --spawn-timing-fixtures DIR writes spawn-timing.lfxp and spawn-timing.txt ("<role> <node id>" for cpu and gpu).
// Native: liberafx_spawn_timing_tests reads the same package and checks the CPU reference.
internal static class SpawnTimingFixtures
{
    internal const int Count = 8;
    internal const int Frames = 3;
    internal const double Speed = 1;
    internal static readonly double[] Spawn = [0, 1, 0];

    internal static void Write(string directory)
    {
        Directory.CreateDirectory(directory);
        var graph = Graph();
        GraphValidator.ValidateDocument(graph);
        var package = SpawnableGroupPackage.Compile(graph);
        File.WriteAllBytes(Path.Combine(directory, "spawn-timing.lfxp"), SpawnableGroupPackageBinary.Serialize(package));
        File.WriteAllLines(Path.Combine(directory, "spawn-timing.txt"),
            new[] { "cpu", "gpu" }.Select(role => $"{role} {graph.Nodes.Single(node => node.Name == role).Id:D}"));
        Console.WriteLine($"Spawn timing fixtures written to {directory}.");
    }

    /// <summary>.NET side: the fixture compiles one CPU and one GPU system with the same burst and motion.</summary>
    internal static void Run()
    {
        var graph = Graph();
        GraphValidator.ValidateDocument(graph);
        var package = SpawnableGroupPackage.Compile(graph);
        Require(package.CpuPrograms.Length > 0, "The spawn timing fixture compiles its CPU system.");
        var lowered = GpuCompiler.Lower(GpuProgram());
        Require(lowered.Kernels.Any(kernel => kernel.Stage == KernelStage.Spawn), "The GPU system has a Spawn kernel.");
        Require(GpuProgram().InitialBurst == Count, "The GPU system bursts the same count as the CPU system.");
        Console.WriteLine("PASS spawn timing fixture (one CPU and one GPU burst of the same particles)");
    }

    internal static GraphSnapshot Graph() =>
        RibbonTestGraphs.Direct(new GraphSnapshot([Cpu(), Gpu()], []));

    /// <summary>The expected X of every particle after <paramref name="frame"/> frames of 1/60 s (frame 0 = Play).</summary>
    internal static double ExpectedX(int frame) => Spawn[0] + Speed * frame / 60.0;

    // ---- GPU ----

    internal static GpuProgram GpuProgram()
    {
        var spawn = GpuDsl.Compile(FormattableString.Invariant($"""
            @Position = float3({Spawn[0]}, {Spawn[1]}, {Spawn[2]});
            @Velocity = float3({Speed}, 0, 0);
            @Lifetime = 1000;
            @Size = float2(0.2, 0.2);
            @Color = float4(1, 1, 1, 1);
            """), "spawn", KernelStage.Spawn);
        var update = GpuDsl.Compile("@Position += @Velocity * dt;", "update", KernelStage.Update);
        var program = new GpuEditorState().Program with { Capacity = Count, InitialBurst = Count, SpawnRate = 0 };
        return program with { Kernels = [spawn, update] };
    }

    private static GraphNodeSnapshot Gpu()
    {
        var state = new GpuEditorState();
        state = state with
        {
            Program = GpuProgram(),
            ResourceAssetPaths = state.Program.Resources.ToDictionary(r => r.Id, _ => "builtin:white")
        };
        var definition = Definition("GpuParticle");
        var id = Guid.NewGuid();
        return RenderGraphSchema.WithDefault(new GraphNodeSnapshot(id, definition.Kind, "gpu", 0, 0, definition.PortType, definition.PortCategory,
            Parameters: [new(GpuParticleEditorService.ParameterId, "gpuState", JsonSerializer.SerializeToElement(state, GpuParticleEditorService.Json))],
            ChildGraph: new GraphSnapshot([ParticleEmission.Create(id, 0, Count)], [])));
    }

    // ---- CPU ----

    internal static GraphNodeSnapshot Cpu()
    {
        var system = Node("CpuParticle", Parameter("rate", "float", 0d), Parameter("burst", "int", Count), Parameter("capacity", "int", Count)) with
        {
            Name = "cpu", ChildGraph = CpuParticleSchema.CreateChild(Definition("CpuParticle").Kind)
        };
        var child = system.ChildGraph!;
        return system with
        {
            ChildGraph = child with
            {
                Nodes = child.Nodes.Select(node => CpuParticleSchema.Name(node.Kind) switch
                {
                    "CpuParticleSpawn" => node with { ChildGraph = SpawnStage(node.ChildGraph!) },
                    "CpuParticleUpdate" => node with { ChildGraph = UpdateStage() },
                    "CpuParticleSpriteDraw" => node with { Parameters = [Parameter("assetPath", "string", "builtin:white")] },
                    _ => node
                }).ToArray()
            }
        };
    }

    private static GraphSnapshot SpawnStage(GraphSnapshot stage)
    {
        var output = stage.Nodes.Single(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleAttributesOutput");
        var position = Node("FloatX3", Parameter("value", "vector3", Spawn));
        var velocity = Node("FloatX3", Parameter("value", "vector3", new[] { Speed, 0, 0 }));
        var life = Node("Float", Parameter("value", "float", 1000d));
        var kept = stage.Connections.Where(edge => !(edge.TargetNodeId == output.Id && edge.TargetPortId is "position" or "velocity" or "life")).ToArray();
        return stage with
        {
            Nodes = [.. stage.Nodes, position, velocity, life],
            Connections = [.. kept, new(position.Id, output.Id, "position", null), new(velocity.Id, output.Id, "velocity", null),
                new(life.Id, output.Id, "life", null)]
        };
    }

    // Update: position += velocity × dt, nothing else.
    private static GraphSnapshot UpdateStage()
    {
        var entry = Node("CpuParticleStageEvent");
        var input = Node("CpuParticleAttributesInput");
        var output = Node("CpuParticleAttributesOutput");
        var motion = Node("CpuParticleIntegrateMotion");
        return new GraphSnapshot([entry, input, output, motion],
        [
            new(entry.Id, output.Id, "signal", "then"),
            new(input.Id, motion.Id, "position", "position"),
            new(input.Id, motion.Id, "velocity", "velocity"),
            new(input.Id, motion.Id, "delta", "stepDelta"),
            new(motion.Id, output.Id, "position", "position"),
            new(motion.Id, output.Id, "velocity", "velocity")
        ]);
    }

    private static GraphNodeDefinition Definition(string name) => GraphNodeDefinition.All.Single(item => item.TypeName == name);
    private static GraphNodeSnapshot Node(string name, params NodeParameterSnapshot[] parameters)
    {
        var definition = Definition(name);
        return new GraphNodeSnapshot(Guid.NewGuid(), definition.Kind, definition.Name, 0, 0, definition.PortType, definition.PortCategory,
            Parameters: parameters.Length == 0 ? null : parameters);
    }
    private static NodeParameterSnapshot Parameter<T>(string id, string type, T value) => new(id, type, JsonSerializer.SerializeToElement(value));
    private static void Require(bool valid, string message) { if (!valid) throw new InvalidOperationException(message); }
}
