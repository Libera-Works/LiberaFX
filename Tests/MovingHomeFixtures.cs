using System.Text.Json;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Compilation;
using LiberaFx.Services.Gpu;
using LiberaFx.Converter.Gpu;

namespace LiberaFx.Tests;

// #197 Moving Home: Update moves Home with the same curl noise the particle drifts on (and nothing else), and a
// Spring pulls the particle toward it. A particle that is pushed off its path therefore settles back onto the path
// it would have followed, not back to where it was born. One effect holds a calm and a pushed copy for CPU and GPU;
// the pushed copies get a sideways push between ages 0.5 and 1 s. Same start, same noise, same steps: after the push
// ends, each pushed particle converges to its calm twin, and the calm one has drifted far from its birth place.
// --moving-home-fixtures DIR writes moving-home.lfxp and moving-home.txt ("<role> <node id>" for cpu-calm, cpu-pushed,
// gpu-calm, gpu-pushed); engine checks: Unreal Libera.Runtime.MovingHome, Unity LiberaMovingHomeVerification,
// Godot moving_home_smoke. Native: liberafx_particle_goal_tests reads goal-moving-home-calm / -pushed (CPU only).
internal static class MovingHomeFixtures
{
    internal const double Strength = 0.6;       // curl speed, m/s per unit of noise
    internal const double Stiffness = 6;        // Spring to Home, critically damped
    internal const float CurlSeed = 7;
    internal static readonly double[] Spawn = [0, 1, 0];
    internal static readonly double[] Push = [6, 0, 3]; // m/s², ages 0.5–1 s

    internal static void Write(string directory)
    {
        Directory.CreateDirectory(directory);
        var graph = Graph();
        GraphValidator.ValidateDocument(graph);
        var package = SpawnableGroupPackage.Compile(graph);
        File.WriteAllBytes(Path.Combine(directory, "moving-home.lfxp"), SpawnableGroupPackageBinary.Serialize(package));
        File.WriteAllLines(Path.Combine(directory, "moving-home.txt"),
            new[] { "cpu-calm", "cpu-pushed", "gpu-calm", "gpu-pushed" }.Select(role => $"{role} {graph.Nodes.Single(node => node.Name == role).Id:D}"));
        Console.WriteLine($"Moving Home fixtures written to {directory}.");
    }

    /// <summary>CPU-only single-system packages for the native test (one particle each).</summary>
    internal static void WriteNative(string directory)
    {
        foreach (var pushed in new[] { false, true })
        {
            var system = Cpu(pushed ? "cpu-pushed" : "cpu-calm", pushed);
            var graph = new GraphSnapshot([system], []);
            var name = pushed ? "goal-moving-home-pushed" : "goal-moving-home-calm";
            File.WriteAllBytes(Path.Combine(directory, name + ".lfxp"),
                SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph)));
            var id = new byte[16];
            system.Id.TryWriteBytes(id, true, out _);
            File.WriteAllBytes(Path.Combine(directory, name + ".id"), id);
        }
    }

    // .NET side: Update may write Home on CPU and GPU, and Spawn still records Home from the Spawn position.
    internal static void Run()
    {
        var graph = Graph();
        GraphValidator.ValidateDocument(graph);
        var package = SpawnableGroupPackage.Compile(graph);
        Require(package.CpuPrograms.Length > 0, "The Moving Home fixture compiles its CPU systems.");
        var lowered = GpuCompiler.Lower(GpuProgram(pushed: false));
        var spawn = lowered.Kernels.Single(kernel => kernel.Stage == KernelStage.Spawn);
        var update = lowered.Kernels.Single(kernel => kernel.Stage == KernelStage.Update);
        Require(spawn.Writes.Any(write => write.Attribute == GpuGoalLowering.HomeAttribute), "GPU Spawn still records Home.");
        Require(update.Writes.Any(write => write.Attribute == GpuGoalLowering.HomeAttribute), "The GPU Update writes Home.");
        Require(GpuCompiler.Compile(GpuProgram(pushed: true)).CustomFloatStride == 3, "Home is three custom floats.");
        // The samples: Update writes Home (moved by the drift only), and both compile.
        foreach (var name in new[] { LiberaFx.Services.Samples.ParticleSamples.CpuDriftHome, LiberaFx.Services.Samples.ParticleSamples.GpuDriftHome })
        {
            var sample = LiberaFx.Services.Samples.ParticleSamples.Create(name);
            GraphValidator.ValidateDocument(sample);
            Require(SpawnableGroupPackage.Compile(sample).CpuPrograms.Length > 0, $"{name} compiles.");
        }
        Console.WriteLine("PASS Moving Home fixture (Update writes Home on CPU and GPU; Spawn records it)");
    }

    internal static GraphSnapshot Graph()
    {
        var nodes = new List<GraphNodeSnapshot> { Cpu("cpu-calm", false), Cpu("cpu-pushed", true), Gpu("gpu-calm", false), Gpu("gpu-pushed", true) };
        return RibbonTestGraphs.Direct(new GraphSnapshot(nodes.ToArray(), []));
    }

    // ---- GPU ----

    private static readonly AttributeDeclaration[] HomeAttributes = [new(GpuGoalLowering.HomeAttribute, GpuType.Float3)];
    private static DslLoweringOptions Options => new() { AttributeDeclarations = [.. ParticleAbi.Attributes, .. HomeAttributes] };

    internal static GpuProgram GpuProgram(bool pushed)
    {
        var spawn = GpuDsl.Compile(FormattableString.Invariant($"""
            @Position = float3({Spawn[0]}, {Spawn[1]}, {Spawn[2]});
            @Velocity = float3(0, 0, 0);
            @Lifetime = 1000;
            @Size = float2(0.2, 0.2);
            @Color = float4(1, 1, 1, 1);
            """), "spawn", KernelStage.Spawn, options: Options);
        var push = pushed
            ? FormattableString.Invariant($"(clamp((@Age - 0.5) * 1000, 0, 1) - clamp((@Age - 1) * 1000, 0, 1)) * float3({Push[0]}, {Push[1]}, {Push[2]})")
            : "float3(0, 0, 0)";
        // Home is read by the Spring before it moves, as the particle's own position is.
        var update = GpuDsl.Compile(FormattableString.Invariant($"""
            let pull = spring(@Position, @Velocity, @Home, {Stiffness}, 1);
            @Velocity += (pull + {push}) * dt;
            let drift = curlnoise(@Position, 7u, 2i, 0.5) * {Strength};
            @Home += curlnoise(@Home, 7u, 2i, 0.5) * {Strength} * dt;
            @Position += (@Velocity + drift) * dt;
            """), "update", KernelStage.Update, options: Options);
        var program = new GpuEditorState().Program with { Capacity = 4, InitialBurst = 1, SpawnRate = 0 };
        program = program with
        {
            Attributes = [.. program.Attributes, .. HomeAttributes],
            Kernels = [spawn, update]
        };
        return program;
    }

    private static GraphNodeSnapshot Gpu(string name, bool pushed)
    {
        var state = new GpuEditorState();
        state = state with
        {
            Program = GpuProgram(pushed),
            ResourceAssetPaths = state.Program.Resources.ToDictionary(r => r.Id, _ => "builtin:white")
        };
        var definition = Definition("GpuParticle");
        var id = Guid.NewGuid();
        return RenderGraphSchema.WithDefault(new GraphNodeSnapshot(id, definition.Kind, name, 0, 0, definition.PortType, definition.PortCategory,
            Parameters: [new(GpuParticleEditorService.ParameterId, "gpuState", JsonSerializer.SerializeToElement(state, GpuParticleEditorService.Json))],
            ChildGraph: new GraphSnapshot([ParticleEmission.Create(id, 0, 1)], [])));
    }

    // ---- CPU ----

    internal static GraphNodeSnapshot Cpu(string name, bool pushed)
    {
        var system = Node("CpuParticle", Parameter("rate", "float", 0d), Parameter("burst", "int", 1), Parameter("capacity", "int", 4)) with
        {
            Name = name, ChildGraph = CpuParticleSchema.CreateChild(Definition("CpuParticle").Kind)
        };
        var child = system.ChildGraph!;
        return system with
        {
            ChildGraph = child with
            {
                Nodes = child.Nodes.Select(node => CpuParticleSchema.Name(node.Kind) switch
                {
                    "CpuParticleSpawn" => node with { ChildGraph = SpawnStage(node.ChildGraph!) },
                    "CpuParticleUpdate" => node with { ChildGraph = UpdateStage(pushed) },
                    "CpuParticleSpriteDraw" => node with { Parameters = [Parameter("assetPath", "string", "builtin:white")] },
                    _ => node
                }).ToArray()
            }
        };
    }

    // Spawn at a fixed point with no speed and a long life (Home is recorded from this position).
    private static GraphSnapshot SpawnStage(GraphSnapshot stage)
    {
        var output = stage.Nodes.Single(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleAttributesOutput");
        var position = Node("FloatX3", Parameter("value", "vector3", Spawn));
        var velocity = Node("FloatX3", Parameter("value", "vector3", new double[] { 0, 0, 0 }));
        var life = Node("Float", Parameter("value", "float", 1000d));
        var kept = stage.Connections.Where(edge => !(edge.TargetNodeId == output.Id && edge.TargetPortId is "position" or "velocity" or "life")).ToArray();
        return stage with
        {
            Nodes = [.. stage.Nodes, position, velocity, life],
            Connections = [.. kept, new(position.Id, output.Id, "position", null), new(velocity.Id, output.Id, "velocity", null),
                new(life.Id, output.Id, "life", null)]
        };
    }

    // Update: Home += curl(Home) × s × dt; velocity += (Spring to Home + push) × dt; position += (velocity + curl(position) × s) × dt.
    private static GraphSnapshot UpdateStage(bool pushed)
    {
        var nodes = new List<GraphNodeSnapshot>();
        var edges = new List<GraphConnectionSnapshot>();
        GraphNodeSnapshot Add(string kind, params NodeParameterSnapshot[] parameters)
        {
            var node = Node(kind, parameters);
            nodes.Add(node);
            return node;
        }
        void Wire(GraphNodeSnapshot source, GraphNodeSnapshot target, string port, string? output = null) =>
            edges.Add(new(source.Id, target.Id, port, output));

        var entry = Add("CpuParticleStageEvent");
        var input = Add("CpuParticleAttributesInput");
        var output = Add("CpuParticleAttributesOutput");
        Wire(entry, output, "signal", "then");
        // dt × strength, as a vector.
        var step = Add("Multiply", Parameter("b", "float", Strength));
        Wire(input, step, "a", "stepDelta");
        var stepVector = Add("ScalarToVector3");
        Wire(step, stepVector, "a");
        GraphNodeSnapshot Drift(string port)
        {
            var curl = Add("CurlNoise", Parameter("seed", "float", (double)CurlSeed), Parameter("octaves", "float", 2d), Parameter("gain", "float", .5));
            Wire(input, curl, "position", port);
            var scaled = Add("MultiplyVector3");
            Wire(curl, scaled, "a", "value");
            Wire(stepVector, scaled, "b");
            return scaled;
        }
        // The moving Home: the same drift, nothing else.
        var home = Add("AddVector3");
        Wire(input, home, "a", "home");
        Wire(Drift("home"), home, "b");
        Wire(home, output, "home");
        // The particle: Spring to Home (+ the push), integrated, plus the same drift at its own position.
        var spring = Add("CpuParticleSpring", Parameter("goal", "enum:d39718f6-2089-493a-90b6-b9cab4dafad2", 1),
            Parameter("stiffness", "float", Stiffness), Parameter("dampingRatio", "float", 1d));
        var acceleration = spring;
        string? accelerationPort = "acceleration";
        if (pushed)
        {
            GraphNodeSnapshot Gate(double edge)
            {
                var shifted = Add("Add", Parameter("b", "float", -edge));
                Wire(input, shifted, "a", "age");
                var steep = Add("Multiply", Parameter("b", "float", 1000d));
                Wire(shifted, steep, "a");
                var saturated = Add("Saturate");
                Wire(steep, saturated, "a");
                return saturated;
            }
            var window = Add("Subtract");
            Wire(Gate(0.5), window, "a", "value");
            Wire(Gate(1.0), window, "b", "value");
            var windowVector = Add("ScalarToVector3");
            Wire(window, windowVector, "a");
            var push = Add("MultiplyVector3", Parameter("b", "vector3", Push));
            Wire(windowVector, push, "a");
            var total = Add("AddVector3");
            Wire(spring, total, "a", "acceleration");
            Wire(push, total, "b");
            acceleration = total;
            accelerationPort = null;
        }
        var motion = Add("CpuParticleIntegrateMotion");
        Wire(input, motion, "position", "position");
        Wire(input, motion, "velocity", "velocity");
        Wire(input, motion, "delta", "stepDelta");
        Wire(acceleration, motion, "acceleration", accelerationPort);
        var position = Add("AddVector3");
        Wire(motion, position, "a", "position");
        Wire(Drift("position"), position, "b");
        Wire(position, output, "position");
        Wire(motion, output, "velocity", "velocity");
        return new GraphSnapshot(nodes.ToArray(), edges.ToArray());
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
