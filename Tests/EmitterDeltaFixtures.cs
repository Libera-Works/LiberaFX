using System.Text.Json;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Compilation;
using LiberaFx.Services.Gpu;
using LiberaFx.Converter.Gpu;

namespace LiberaFx.Tests;

// #182 Emitter Delta Matrix on the GPU: one effect whose Owner Matrix is the Emitter Matrix (and Draw Matrix) of a CPU
// particle system and of a GPU Particle. Each step the CPU system writes Decompose(Delta Matrix) into its particle
// (Position, Color = Rotation (Quaternion)) and the GPU Particle does the same from emitterDeltaMatrix (Velocity =
// emitterDeltaPosition). The engine checks (Unreal Libera.Runtime.GpuEmitterDelta, Unity LiberaGpuEmitterDeltaVerification,
// Godot gpu_emitter_delta_smoke) move and turn the owner every step and compare the GPU particle with the CPU one.
// --emitter-delta-fixtures DIR writes emitter-delta.lfxp and emitter-delta.txt ("cpu <system id>", "gpu <node id>").
internal static class EmitterDeltaFixtures
{
    internal const string CpuName = "DeltaCpu";

    internal static void Write(string directory)
    {
        Directory.CreateDirectory(directory);
        var graph = Graph();
        GraphValidator.ValidateDocument(graph);
        var package = SpawnableGroupPackage.Compile(graph);
        Require(package.CpuPrograms.Length > 0, "The fixture compiles its CPU system.");
        File.WriteAllBytes(Path.Combine(directory, "emitter-delta.lfxp"), SpawnableGroupPackageBinary.Serialize(package));
        File.WriteAllLines(Path.Combine(directory, "emitter-delta.txt"),
            [$"cpu {graph.Nodes.Single(node => node.Name == CpuName).Id:D}",
             $"gpu {graph.Nodes.Single(node => node.Kind.Value == "GpuParticle").Id:D}"]);
        Console.WriteLine($"Emitter Delta fixtures written to {directory}.");
    }

    // .NET side: the fixture validates and compiles, and its GPU program reads the four delta rows and the delta position.
    internal static void Run()
    {
        var graph = Graph();
        GraphValidator.ValidateDocument(graph);
        var package = SpawnableGroupPackage.Compile(graph);
        Require(package.CpuPrograms.Length > 0, "The Emitter Delta fixture compiles its CPU system.");
        var lowered = GpuCompiler.Lower(GpuProgram()).Kernels.Single(kernel => kernel.Stage == KernelStage.Update);
        Require(new[] { "emitterDeltaRow0", "emitterDeltaRow1", "emitterDeltaRow2", "emitterDeltaRow3", "emitterDeltaPosition" }
                .All(row => lowered.Nodes.Any(node => node.Op == GpuOp.ReadUniform && node.Uniform == row)),
            "The GPU program reads the Emitter Delta rows and position.");
        var metadata = GpuCompiler.Compile(GpuProgram()).GetExportMetadata();
        Require(metadata.EmitterDeltaMatrix, "The compiled metadata marks the Emitter Delta Matrix.");
        Console.WriteLine("PASS Emitter Delta fixture (CPU system + GPU Particle reading the delta)");
    }

    internal static GpuProgram GpuProgram()
    {
        var spawn = GpuDsl.Compile("""
            @Position = float3(0, 0, 0);
            @Velocity = float3(0, 0, 0);
            @Lifetime = 1000;
            @Size = float2(0.2, 0.2);
            @Color = float4(0, 0, 0, 1);
            """, "spawn", KernelStage.Spawn);
        var update = GpuDsl.Compile("""
            @Position = decompose("position", emitterDeltaMatrix);
            @Velocity = emitterDeltaPosition;
            @Color = decompose("quaternion", emitterDeltaMatrix);
            """, "update", KernelStage.Update);
        return new GpuEditorState().Program with { Capacity = 4, InitialBurst = 1, SpawnRate = 0, Kernels = [spawn, update] };
    }

    internal static GraphSnapshot Graph()
    {
        var owner = Node("OwnerMatrix");
        var cpu = Node("CpuParticle", Parameter("rate", "float", 0d), Parameter("burst", "int", 1)) with
        {
            Name = CpuName, ChildGraph = CpuParticleSchema.CreateChild(Definition("CpuParticle").Kind)
        };
        var child = cpu.ChildGraph!;
        cpu = cpu with
        {
            ChildGraph = child with
            {
                Nodes = child.Nodes.Select(node => CpuParticleSchema.Name(node.Kind) switch
                {
                    "CpuParticleUpdate" => Update(node),
                    "CpuParticleSpriteDraw" => node with { Parameters = [Parameter("assetPath", "string", "builtin:white")] },
                    _ => node
                }).ToArray()
            }
        };
        var state = new GpuEditorState();
        state = state with
        {
            Program = GpuProgram(),
            ResourceAssetPaths = state.Program.Resources.ToDictionary(r => r.Id, _ => "builtin:white")
        };
        var definition = Definition("GpuParticle");
        var id = Guid.NewGuid();
        var gpu = RenderGraphSchema.WithDefault(new GraphNodeSnapshot(id, definition.Kind, "DeltaGpu", 0, 0, definition.PortType, definition.PortCategory,
            Parameters: [new(GpuParticleEditorService.ParameterId, "gpuState", JsonSerializer.SerializeToElement(state, GpuParticleEditorService.Json))],
            ChildGraph: new GraphSnapshot([ParticleEmission.Create(id, 0, 1)], [])));
        var edges = new[] { cpu, gpu }.SelectMany(system => new[]
        {
            new GraphConnectionSnapshot(owner.Id, system.Id, "emitterMatrix", "value"),
            new GraphConnectionSnapshot(owner.Id, system.Id, "drawMatrix", "value")
        }).ToArray();
        return RibbonTestGraphs.Direct(new GraphSnapshot([owner, cpu, gpu], edges));
    }

    // Update: Position = Decompose(Delta Matrix).Position, Color = its Rotation (Quaternion), Velocity 0.
    private static GraphNodeSnapshot Update(GraphNodeSnapshot stage)
    {
        var graph = stage.ChildGraph!;
        var output = graph.Nodes.Single(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleAttributesOutput");
        var input = Node("CpuParticleEmitterInput");
        var decompose = Node("DecomposeTransform");
        var color = Node("Vector4ToColor");
        var edges = graph.Connections.Where(edge => !(edge.TargetNodeId == output.Id && edge.TargetPortId is "color" or "position" or "velocity"))
            .Concat([
                new(input.Id, decompose.Id, "matrix", "deltaMatrix"),
                new(decompose.Id, output.Id, "position", "position"),
                new(decompose.Id, color.Id, "a", "quaternion"),
                new(color.Id, output.Id, "color")
            ]).ToArray();
        return stage with { ChildGraph = graph with { Nodes = [.. graph.Nodes, input, decompose, color], Connections = edges } };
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
