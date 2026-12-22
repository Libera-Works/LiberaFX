using System.Buffers.Binary;
using System.Text.Json;
using LiberaFx.Models.Graph;
using LiberaFx.Converter.Cpu;
using LiberaFx.Services.Gpu;
using LiberaFx.Converter.Gpu;

namespace LiberaFx.Tests;

// Particle Goal (#99, docs/design/particle-goal.md): CPU Target / Target Color / Home channels, Spring and
// Arrive lowering, and the GPU ops through the editor service. Numeric GPU checks live in
// Converter/Gpu.Tests (GoalTests); CPU runtime checks in Core/tests/Particles/ParticleGoalTests.cpp.
public static class ParticleGoalTests
{
    // The first system's custom channel count in a CPU payload: version, system count, then the system
    // header (id 16, capacity 4, seed 4, queue 4, rate 8, burst 4, reserved 8, emission id 16, component 4).
    private const int FirstCustomCountOffset = 8 + 16 + 4 + 4 + 4 + 8 + 4 + 8 + 16 + 4;

    public static void Run()
    {
        VerifyChannelLayout();
        VerifyExplicitHome();
        VerifyHomeNeedsSpawnPosition();
        VerifyArriveCompiles();
        VerifyPlainParticleUnchanged();
        VerifyGpuEditor();
        Console.WriteLine("Particle Goal checks passed.");
    }

    /// <summary>Compiler fixtures for liberafx_particle_goal_tests: goal-arrive and goal-spring (.lfxp + .id).</summary>
    public static void WriteFixtures(string directory)
    {
        if (!Path.IsPathFullyQualified(directory) || Directory.Exists(directory))
            throw new ArgumentException("Supply an absolute NEW isolated temporary directory.");
        Directory.CreateDirectory(directory);
        Write(directory, "goal-arrive", ArriveGraph());
        Write(directory, "goal-spring", SpringGraph());
        // #197 Moving Home: a calm and a pushed particle whose Home drifts on curl noise.
        MovingHomeFixtures.WriteNative(directory);
    }

    private static void Write(string directory, string name, GraphSnapshot graph)
    {
        File.WriteAllBytes(Path.Combine(directory, name + ".lfxp"),
            SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph)));
        var id = new byte[16];
        graph.Nodes.Single(node => CpuParticleSchema.IsContainer(node.Kind)).Id.TryWriteBytes(id, true, out _);
        File.WriteAllBytes(Path.Combine(directory, name + ".id"), id);
    }

    internal static uint CustomCount(GraphSnapshot graph)
    {
        var payload = SpawnableGroupPackage.Compile(graph).CpuPrograms;
        Require(payload.Length > FirstCustomCountOffset + 4, "A CPU payload is written.");
        return BinaryPrimitives.ReadUInt32LittleEndian(payload.AsSpan(FirstCustomCountOffset));
    }

    // Spawn writes Target and Target Color; Update springs home: Target 3 + Target Color 4 + Home 3 channels.
    private static void VerifyChannelLayout()
    {
        var graph = SpringGraph(targetColor: true);
        Require(CustomCount(graph) == 10, "Target, Target Color and Home take 3 + 4 + 3 custom channels.");
        // A user custom channel stays first; the goals follow it.
        var withCustom = Edit(graph, update: stage =>
        {
            var output = Single(stage, "CpuParticleAttributesOutput");
            var value = Node("Float", ("value", "float", 0.5));
            // custom1 exists once the output declares two custom channels.
            var declared = output with { Parameters = [.. (output.Parameters ?? []).Where(p => p.Id != "customCount"), Parameter("customCount", "int", 2)] };
            return stage with
            {
                Nodes = [.. stage.Nodes.Select(node => node.Id == output.Id ? declared : node), value],
                Connections = [.. stage.Connections, new(value.Id, output.Id, "custom1", null)]
            };
        });
        Require(CustomCount(withCustom) == 12, "Goal channels follow the user's custom channels (2 + 10).");
    }

    // Spawn writing Home itself turns off the automatic record; the channel count is the same.
    private static void VerifyExplicitHome()
    {
        var graph = Edit(SpringGraph(), spawn: stage =>
        {
            var output = Single(stage, "CpuParticleAttributesOutput");
            var home = Node("FloatX3", ("value", "vector3", new[] { 0d, 1, 0 }));
            return stage with { Nodes = [.. stage.Nodes, home], Connections = [.. stage.Connections, new(home.Id, output.Id, "home", null)] };
        });
        Require(CustomCount(graph) == 6, "An explicit Home compiles with Target and Home (3 + 3).");
    }

    private static void VerifyHomeNeedsSpawnPosition()
    {
        var graph = Edit(SpringGraph(), spawn: stage =>
        {
            var output = Single(stage, "CpuParticleAttributesOutput");
            return stage with { Connections = stage.Connections.Where(edge => !(edge.TargetNodeId == output.Id && edge.TargetPortId == "position")).ToArray() };
        });
        try
        {
            SpawnableGroupPackage.Compile(graph);
            throw new InvalidOperationException("Home without a Spawn position must be rejected.");
        }
        catch (InvalidDataException error) when (error.Message.Contains("Home records the position Spawn writes", StringComparison.Ordinal)) { }
    }

    private static void VerifyArriveCompiles()
    {
        Require(CustomCount(ArriveGraph()) == 6, "Arrive from Home to Target uses 3 + 3 channels.");
        // Normalized age and a wired Time both compile; a wired Start needs no Home.
        var normalized = Edit(ArriveGraph(), update: stage =>
        {
            var arrive = Single(stage, "CpuParticleArrive");
            var start = Node("FloatX3", ("value", "vector3", new[] { 0d, 0, 0 }));
            return stage with
            {
                Nodes = [.. stage.Nodes.Select(node => node.Id == arrive.Id ? node with { Parameters = [.. node.Parameters!,
                    Parameter("timeMode", "enum:f83d512a-1a0f-4715-8d02-014aa0fe0a60", 1)] } : node), start],
                Connections = [.. stage.Connections, new(start.Id, arrive.Id, "start", null)]
            };
        });
        Require(CustomCount(normalized) == 3, "A wired Start leaves only the Target channels.");
    }

    private static void VerifyPlainParticleUnchanged() =>
        Require(CustomCount(CpuParticleCompilationTests.Fixture()) == 0, "A particle without goals has no goal channels.");

    // GPU: the ops compile through the editor service, a declared Home is written by Spawn, and the packets
    // contain only existing interpreter opcodes.
    private static void VerifyGpuEditor()
    {
        try { VerifyGpuEditorCore(); }
        catch (LiberaFx.Converter.Gpu.GpuValidationException error)
        {
            throw new InvalidOperationException("GPU goal program: " + string.Join("; ", error.Diagnostics.Select(d => d.ToString())), error);
        }
    }

    private static void VerifyGpuEditorCore()
    {
        var program = GpuSamples.CreateEmitter() with { Id = "goal" };
        program.Attributes.Add(new AttributeDeclaration(GpuGoalLowering.HomeAttribute, GpuType.Float3));
        program.Attributes.Add(new AttributeDeclaration(GpuGoalLowering.TargetAttribute, GpuType.Float3));
        var attributes = new DslLoweringOptions { AttributeDeclarations = program.Attributes };
        var spawn = program.Kernels.Single(kernel => kernel.Stage == KernelStage.Spawn);
        var spawnText = GpuDsl.Emit(spawn).Text + "@Target = float3(1, 2, 3);\n";
        var update = GpuDsl.Compile("""
            let a = spring(@Position, @Velocity, @Home, 30, 1);
            @Velocity += a * dt;
            @Position += @Velocity * dt;
            @Color = float4(1, 1, 1, arriveProgress(@Age, 1, 9));
            """, program.Kernels.Single(kernel => kernel.Stage == KernelStage.Update).Id, KernelStage.Update, options: attributes);
        program = program with { Kernels = [GpuDsl.Compile(spawnText, spawn.Id, KernelStage.Spawn, options: attributes), update] };
        var compiled = GpuParticleEditorService.Compile(new GpuEditorState { Program = program });
        Require(compiled.CustomFloatStride == 6, "Home and Target are six custom floats.");
        foreach (var kernel in compiled.RegisterKernels)
            Require(kernel.Instructions.All(instruction => (uint)instruction.Opcode < 60u),
                $"Kernel {kernel.KernelId} uses only existing interpreter opcodes.");
        var lowered = GpuGoalLowering.Lower(program);
        Require(lowered.Kernels.Single(kernel => kernel.Stage == KernelStage.Spawn).Writes.Any(write => write.Attribute == GpuGoalLowering.HomeAttribute),
            "A declared Home is recorded in Spawn.");
        Require(lowered.Kernels.All(kernel => !kernel.Nodes.Any(node => GpuGoalLowering.IsGoalOp(node.Op))), "Goal ops are lowered.");
        // Rejected in render kernels.
        var render = new KernelGraph { Id = "render", Stage = KernelStage.Render, Nodes = [new GpuNode
        {
            Id = "p", Op = GpuOp.ArriveProgress, Type = GpuType.Float, Inputs = ["", "", ""]
        }] };
        Require(GpuCompiler.Validate(program with { Kernels = [.. program.Kernels, render] }).Any(d => d.Code == "GoalStage"),
            "Spring and Arrive are rejected in render kernels.");
    }

    // ---- graphs ----

    /// <summary>One particle that leaves home upward (Spawn velocity) and is sprung back (critical damping).</summary>
    internal static GraphSnapshot SpringGraph(bool targetColor = false)
    {
        var graph = Container();
        graph = Edit(graph, spawn: stage =>
        {
            var output = Single(stage, "CpuParticleAttributesOutput");
            var target = Node("FloatX3", ("value", "vector3", new[] { 1d, 2, -3 }));
            var nodes = new List<GraphNodeSnapshot>(stage.Nodes) { target };
            var edges = new List<GraphConnectionSnapshot>(stage.Connections) { new(target.Id, output.Id, "target", null) };
            if (targetColor)
            {
                var color = Node("Color", ("value", "color", new[] { 1d, 0.5, 0.25, 1 }));
                nodes.Add(color);
                edges.Add(new(color.Id, output.Id, "targetColor", null));
            }
            return stage with { Nodes = nodes.ToArray(), Connections = edges.ToArray() };
        });
        return Edit(graph, update: stage =>
        {
            var input = Single(stage, "CpuParticleAttributesInput");
            var motion = Single(stage, "CpuParticleIntegrateMotion");
            var spring = Node("CpuParticleSpring", ("stiffness", "float", 30d), ("dampingRatio", "float", 1d));
            return stage with
            {
                Nodes = [.. stage.Nodes.Select(node => node.Id == motion.Id ? node with { Parameters = null } : node), spring],
                Connections = [.. stage.Connections, new(spring.Id, motion.Id, "acceleration", "acceleration")]
            };
        });
    }

    /// <summary>One particle that arrives from Home (the origin) at Target (1, 2, -3) after 0.5 s, linearly.</summary>
    internal static GraphSnapshot ArriveGraph()
    {
        var graph = Edit(Container(), spawn: stage =>
        {
            var output = Single(stage, "CpuParticleAttributesOutput");
            var target = Node("FloatX3", ("value", "vector3", new[] { 1d, 2, -3 }));
            return stage with { Nodes = [.. stage.Nodes, target], Connections = [.. stage.Connections, new(target.Id, output.Id, "target", null)] };
        });
        return Edit(graph, update: stage =>
        {
            var entry = Single(stage, "CpuParticleStageEvent");
            var output = Single(stage, "CpuParticleAttributesOutput");
            var arrive = Node("CpuParticleArrive", ("arrivalTime", "float", 0.5));
            return new GraphSnapshot([entry, output, arrive],
                [new(entry.Id, output.Id, "signal", "then"), new(arrive.Id, output.Id, "position", "position")]);
        });
    }

    /// <summary>A CPU particle with one burst particle and a long life, built from the default stages.</summary>
    internal static GraphSnapshot Container()
    {
        var definition = GraphNodeDefinition.All.Single(item => item.TypeName == "CpuParticle");
        var system = new GraphNodeSnapshot(Guid.NewGuid(), definition.Kind, definition.Name, 80, 80, definition.PortType, definition.PortCategory,
            ChildGraph: CpuParticleSchema.CreateChild(definition.Kind),
            Parameters: [Parameter("rate", "float", 0d), Parameter("burst", "int", 1), Parameter("capacity", "int", 4)]);
        var graph = new GraphSnapshot([system], []);
        // Long life so the particle outlives the checks.
        return Edit(graph, spawn: stage =>
        {
            var output = Single(stage, "CpuParticleAttributesOutput");
            var lifeEdge = stage.Connections.Single(edge => edge.TargetNodeId == output.Id && edge.TargetPortId == "life");
            return stage with { Nodes = stage.Nodes.Select(node => node.Id == lifeEdge.SourceNodeId
                ? node with { Parameters = [Parameter("value", "float", 100d)] } : node).ToArray() };
        });
    }

    internal static GraphSnapshot Edit(GraphSnapshot graph, Func<GraphSnapshot, GraphSnapshot>? spawn = null, Func<GraphSnapshot, GraphSnapshot>? update = null)
    {
        var system = graph.Nodes.Single(node => CpuParticleSchema.IsContainer(node.Kind));
        var child = system.ChildGraph!;
        GraphNodeSnapshot Stage(GraphNodeSnapshot node)
        {
            var name = CpuParticleSchema.Name(node.Kind);
            var edit = name == "CpuParticleSpawn" ? spawn : name == "CpuParticleUpdate" ? update : null;
            return edit is null ? node : node with { ChildGraph = edit(node.ChildGraph!) };
        }
        system = system with { ChildGraph = child with { Nodes = child.Nodes.Select(Stage).ToArray() } };
        return graph with { Nodes = graph.Nodes.Select(node => node.Id == system.Id ? system : node).ToArray() };
    }

    private static GraphNodeSnapshot Single(GraphSnapshot graph, string name) =>
        graph.Nodes.Single(node => CpuParticleSchema.Name(node.Kind) == name);

    private static GraphNodeSnapshot Node(string name, params (string Id, string Type, object Value)[] parameters)
    {
        var definition = GraphNodeDefinition.All.Single(item => item.TypeName == name);
        return new(Guid.NewGuid(), definition.Kind, definition.Name, 80, 80, definition.PortType, definition.PortCategory,
            Parameters: parameters.Length == 0 ? null : parameters.Select(p => Parameter(p.Id, p.Type, p.Value)).ToArray());
    }

    private static NodeParameterSnapshot Parameter<T>(string id, string type, T value) => new(id, type, JsonSerializer.SerializeToElement(value));

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }
}
