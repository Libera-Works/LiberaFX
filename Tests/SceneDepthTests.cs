using System.Text.Json;
using System.Text.Json.Nodes;
using LiberaFx.Models.Graph;
using LiberaFx.Converter.Cpu;
using LiberaFx.Services.Gpu;
using LiberaFx.Converter.Gpu;

namespace LiberaFx.Tests;

// Scene Depth (world-layers.md W7c): a Field Graph node for the depth of what the camera sees.
// GPU particles read it through World Field (inside, distance, direction, nearest) or Collide,
// which lower to the Scene Depth ops on the program's SceneDepth texture slot.
internal static class SceneDepthTests
{
    private const string Fall = """
        let v = @Velocity + float3(0, 0, -9.8) * dt;
        let p = @Position + v * dt;
        let settings = float3(0.05, 0.5, 0.1);
        @Position = collide("Scene:position", p, v, settings);
        @Velocity = collide("Scene:velocity", p, v, settings);
        @Color = float4(worldField("Scene:distance", @Position), worldField("Scene:inside", @Position), collide("Scene:hit", p, v, settings), 1);
        """;

    public static void Run()
    {
        Require(Definition("WorldFieldSceneDepth").Layers.SequenceEqual(["field"]), "Scene Depth lives in the Field Graph.");

        // DSL: collide parses an output and prints back; sceneDepth is the lowered read.
        var update = GpuDsl.Compile(Fall, "update", KernelStage.Update);
        var collides = update.Nodes.Where(node => node.Op == GpuOp.SceneCollide).ToArray();
        Require(collides.Length == 3 && collides.All(node => node.Resource == "Scene") &&
            collides.Select(node => node.ComponentIndex).Order().SequenceEqual([0, 1, 2]) &&
            collides.Single(node => node.ComponentIndex == 2).Type == GpuType.Float, "collide parses a Scene Depth Field and an output.");
        Require(GpuDsl.Emit(update).Text.Contains("collide(\"Scene:velocity\", ", StringComparison.Ordinal), "collide prints back.");
        Require(GpuDsl.Compile("@Rotation = sceneDepth(\"Scene:distance\", @Position);", "update", KernelStage.Update)
            .Nodes.Single(node => node.Op == GpuOp.SceneDepth).ComponentIndex == 2, "sceneDepth parses an output.");
        try { GpuDsl.Compile("@Position = collide(\"Scene:force\", @Position, @Velocity, float3(0, 0, 0));", "update", KernelStage.Update); throw new InvalidOperationException("An unknown output parsed."); }
        catch (GpuValidationException error) when (error.Diagnostics.Any(d => d.Message.Contains("collide needs", StringComparison.Ordinal))) { }

        // The Field table carries the Scene Depth Field outside the CPU table.
        var graph = Falling();
        var table = WorldFieldTable.Extract(graph);
        Require(table.Fields.Count == 0 && table.SceneDepth("Scene")?.Thickness == 0.25, "Scene Depth is a GPU-only Field with its thickness.");
        Expect(() => table.IndexOf("Scene", "Reader"), "Only GPU particles can read the scene depth");

        // Compilation: World Field reads of it become SceneDepth; the slot follows the fields.
        var package = SpawnableGroupPackage.Compile(graph);
        var delivery = JsonNode.Parse(package.RootGpuPrograms)!["programs"]![0]!["delivery"]!;
        Require(delivery["resourceAssetPaths"]?[GpuSceneDepth.SlotId]?.GetValue<string>() == "builtin:sceneDepth",
            "The SceneDepth slot binds the engine's captured depth.");
        var bound = GpuWorldFieldBinding.Bind(graph, table).Graph;
        var program = GpuParticleEditorService.ReadState(bound.Nodes.Single(node => node.KindDomain == "GpuParticle")).Program;
        var reads = program.Kernels.SelectMany(kernel => kernel.Nodes).Where(node => node.Op is GpuOp.SceneDepth or GpuOp.SceneCollide).ToArray();
        Require(reads.Length == 5 && reads.All(node => node.Value.SequenceEqual([0.25])) && !program.Kernels.SelectMany(k => k.Nodes).Any(n => n.Op == GpuOp.WorldField),
            "World Field reads of Scene and Collide carry its thickness.");
        var compiled = GpuCompiler.Compile(program);
        var slot = compiled.Resources.Single(resource => resource.Kind == ResourceKind.SceneDepth);
        var instructions = compiled.RegisterKernels.SelectMany(kernel => kernel.Instructions)
            .Where(instruction => instruction.Opcode is GpuInstructionOpcode.SceneDepth or GpuInstructionOpcode.SceneCollide).ToArray();
        Require(instructions.Length == 5 && instructions.All(instruction => instruction.Aux == (uint)slot.Register && instruction.FloatImmediate.X == 0.25f),
            "Scene Depth instructions read the slot with the thickness.");
        Require(GpuCompiler.Validate(program with
        {
            Kernels = program.Kernels.Select(kernel => kernel with { Nodes = kernel.Nodes.Select(node => node.Op == GpuOp.SceneCollide ? node with { ComponentIndex = 5 } : node).ToList() }).ToList()
        }).Any(d => d.Code == "SceneDepthReference"), "An unknown Collide output is rejected.");

        // Errors name the problem: Collide without a Scene Depth Field, and a World Field output it lacks.
        Expect(() => SpawnableGroupPackage.Compile(WithUpdate(graph, "@Position = collide(\"Other:position\", @Position, @Velocity, float3(0.1, 0, 0));")), "needs a Scene Depth Field");
        Expect(() => SpawnableGroupPackage.Compile(WithUpdate(graph, "@Color = float4(worldField(\"Scene:count\", @Position), 0, 0, 1);")), "a Scene Depth Field has");

        // The GPU workspace adds Collide on the first Scene Depth Field.
        var workspace = new LiberaFx.ViewModels.Graph.GraphWorkspaceViewModel(new LiberaFx.Models.Commands.UndoRedoManager());
        workspace.InitializeFromSnapshot(graph);
        Require(workspace.SceneDepthNames().SequenceEqual(["Scene"]) && workspace.WorldFieldNames().SequenceEqual(["Scene"]),
            "The workspace lists Scene Depth among the Fields.");
        using (var vm = new LiberaFx.ViewModels.Panels.GpuWorkspaceViewModel(workspace, graph.Nodes.Single(node => node.KindDomain == "GpuParticle").Id))
        {
            vm.EnterKernel(vm.State.Program.Kernels.Single(k => k.Stage == KernelStage.Update).Id);
            var added = vm.Add(GpuOp.SceneCollide, GpuType.Float3);
            Require(added.Resource == "Scene" && added.ComponentIndex == 0 && added.Type == GpuType.Float3 && added.Inputs.Count == 3,
                "Collide starts on the corrected position of the first Scene Depth Field.");
            Require(vm.Palette.All(d => d.Op != GpuOp.SceneDepth), "Scene Depth reads are World Field nodes, not a palette entry.");
        }
        SdfCollide();
        Console.WriteLine("Scene Depth tests passed.");
    }

    // #111: Collide on an SDF Field lowers to World Field reads and the Scene Collide math (no Scene Depth slot).
    private static void SdfCollide()
    {
        var graph = WithUpdate(Falling(), Fall.Replace("Scene:", "Ground:", StringComparison.Ordinal));
        var container = GraphLayers.Find(graph, GraphLayer.Field)!;
        var shape = Node("WorldFieldSdfShape") with { Parameters = [Parameter("primitive", "float", 4d)] }; // the plane z... y = 0
        var ground = Node("WorldFieldSdf") with { Parameters = [Parameter("fieldName", "string", "Ground"), Parameter("forceMode", "float", 3d)] };
        graph = graph with
        {
            Nodes = graph.Nodes.Select(node => node.Id == container.Id ? node with
            {
                ChildGraph = new GraphSnapshot([shape, ground], [new(shape.Id, ground.Id, "shapes", "shape")])
            } : node).ToArray()
        };
        var table = WorldFieldTable.Extract(graph);
        var program = GpuParticleEditorService.ReadState(GpuWorldFieldBinding.Bind(graph, table).Graph.Nodes.Single(node => node.KindDomain == "GpuParticle")).Program;
        var nodes = program.Kernels.Single(kernel => kernel.Stage == KernelStage.Update).Nodes;
        Require(!nodes.Any(node => node.Op is GpuOp.SceneCollide or GpuOp.SceneDepth) && nodes.Any(node => node.Op == GpuOp.WorldField && node.Resource == "Ground") &&
            !GpuSceneDepth.Uses(program), "Collide on an SDF Field lowers to World Field reads, without the Scene Depth slot.");
        _ = GpuCompiler.Compile(program);

        // The lowered math, evaluated with the SDF's distance and normal: a particle 0.02 above the plane moving down.
        var collide = new GpuNode { Id = "c", Op = GpuOp.SceneCollide, Type = GpuType.Float3, Inputs = ["p", "v", "s"], Resource = "Ground" };
        double[] Evaluate(int output, double height = .02)
        {
            var values = new Dictionary<string, double[]> { ["p"] = [1, height, 0], ["v"] = [2, -3, 0], ["s"] = [.05, .5, .1] };
            foreach (var node in LiberaFx.Services.Gpu.GpuSdfCollide.Expand(collide with { ComponentIndex = output }))
            {
                double[] In(int i) => values[node.Inputs[i]];
                double[] Map(Func<double, double, double> f) { var a = In(0); var b = In(1); return Enumerable.Range(0, Math.Max(a.Length, b.Length)).Select(k => f(a[a.Length == 1 ? 0 : k], b[b.Length == 1 ? 0 : k])).ToArray(); }
                values[node.Id] = node.Op switch
                {
                    GpuOp.Constant => [node.Value[0]],
                    GpuOp.WorldField => node.ComponentIndex == 2 ? [values["p"][1]] : [0, 1, 0],
                    GpuOp.Component => [In(0)[node.ComponentIndex!.Value]],
                    GpuOp.Max => Map(Math.Max),
                    GpuOp.Add => Map((a, b) => a + b),
                    GpuOp.Sub => Map((a, b) => a - b),
                    GpuOp.Mul => Map((a, b) => a * b),
                    GpuOp.LessThan => [In(0)[0] < In(1)[0] ? 1 : 0],
                    GpuOp.Saturate => [Math.Clamp(In(0)[0], 0, 1)],
                    GpuOp.Dot => [In(0).Zip(In(1), (a, b) => a * b).Sum()],
                    GpuOp.Select => In(0)[0] > .5 ? In(1) : In(2),
                    _ => throw new InvalidOperationException($"Unexpected op {node.Op}")
                };
            }
            return values["c"];
        }
        static bool Near(double[] a, double[] b) => a.Length == b.Length && a.Zip(b).All(pair => Math.Abs(pair.First - pair.Second) < 1e-9);
        Require(Near(Evaluate(0), [1, .05, 0]) && Near(Evaluate(1), [1.8, 1.5, 0]) && Near(Evaluate(2), [1]),
            $"SDF Collide pushes out to the radius and bounces: {string.Join(",", Evaluate(0))} / {string.Join(",", Evaluate(1))} / {Evaluate(2)[0]}.");
        // #496: every depth inside counts, so a long step does not take a particle through the ground.
        Require(Near(Evaluate(0, -5), [1, .05, 0]) && Near(Evaluate(1, -5), [1.8, 1.5, 0]) && Near(Evaluate(2, -5), [1]), "SDF Collide brings back a particle deep in the ground.");
    }

    // Unreal acceptance (Libera.Runtime.SceneDepth): sixteen GPU particles fall from z = 2 onto the
    // depth of a plane at z = 0 that the test injects.
    public static void WriteFixtures(string directory)
    {
        if (!Path.IsPathFullyQualified(directory) || Directory.Exists(directory))
            throw new ArgumentException("Supply an absolute NEW isolated fixture directory.");
        Directory.CreateDirectory(directory);
        var falling = Falling();
        File.WriteAllBytes(Path.Combine(directory, "gpu-scene-depth.lfxp"), SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(falling)));
        // #404: the same at the owner's place, so that two of them read different parts of the picture.
        File.WriteAllBytes(Path.Combine(directory, "gpu-scene-depth-placed.lfxp"), SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(WorldFieldTests.OwnerPlaced(falling))));
        // #496: played in steps of 150 ms.
        var longSteps = Falling(LongSpawn, LongUpdate);
        File.WriteAllBytes(Path.Combine(directory, "gpu-scene-depth-long.lfxp"), SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(longSteps)));
        File.WriteAllText(Path.Combine(directory, "gpu-scene-depth-long.node.txt"), longSteps.Nodes.Single(node => node.KindDomain == "GpuParticle").Id.ToString("D"));
        // Unity binds GPU programs by node id.
        File.WriteAllText(Path.Combine(directory, "gpu-scene-depth.node.txt"), falling.Nodes.Single(node => node.KindDomain == "GpuParticle").Id.ToString("D"));
        // #175 CPU scene-depth collision: CollideFixtures.SceneDepth (sparks from 1.2 m onto the injected floor) and
        // its particle system's node id (the engines read its particles back by it).
        var sparks = LiberaFx.Tests.CollideFixtures.SceneDepth();
        File.WriteAllBytes(Path.Combine(directory, "cpu-scene-depth.lfxp"), SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(sparks)));
        File.WriteAllText(Path.Combine(directory, "cpu-scene-depth.node.txt"),
            sparks.Nodes.Single(node => CpuParticleSchema.IsContainer(node.Kind)).Id.ToString("D"));
        // #390: the same with an Output Signal, which the warning of a run without a graphics device names.
        var start = Node("OnStart");
        var hit = FinishFixtures.Signal("hit");
        File.WriteAllBytes(Path.Combine(directory, "cpu-scene-depth-hit.lfxp"), SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(
            sparks with { Nodes = [.. sparks.Nodes, start, hit], Connections = [.. sparks.Connections, new(start.Id, hit.Id, "signal", "then")] })));
    }

    private const string FallSpawn = """
        @Position = float3(0, 0, 2);
        @Velocity = float3(0, 0, 0);
        @Lifetime = 100;
        @Size = float2(0.1, 0.1);
        @Color = float4(1, 1, 1, 1);
        """;

    // #496, three kinds of particles, told apart by x. 0: falls onto the plane z = 0 and moves about 1 m in the step that meets it.
    // 1: comes from behind the plane at 6 m/s towards the camera. 2: is behind the plane and flies away from the camera.
    // Kinds 1 and 2 never hit: at every time z of 1 plus twice z of 2 is -2.7. Color.y counts the hits.
    private const string LongSpawn = """
        let kind = floor(random(@Seed, 1u) * 2.999);
        let back = lessthan(kind, 1.5);
        let falls = lessthan(kind, 0.5);
        @Position = float3(kind, 0, select(falls, 2.4, select(back, -1.5, -0.6)));
        @Velocity = float3(0, 0, select(falls, 0, select(back, 6, -3)));
        @Lifetime = 100;
        @Size = float2(0.1, 0.1);
        @Color = float4(0, 0, 0, 1);
        """;
    private const string LongUpdate = """
        let v = @Velocity + float3(0, 0, select(lessthan(@Position.x, 0.5), -9.8, 0)) * dt;
        let p = @Position + v * dt;
        let settings = float3(0.05, 0.5, 0.1);
        @Position = collide("Scene:position", p, v, settings);
        @Velocity = collide("Scene:velocity", p, v, settings);
        @Color = float4(0, @Color.y + collide("Scene:hit", p, v, settings), 0, 1);
        """;

    private static GraphSnapshot Falling(string spawnText = FallSpawn, string updateText = Fall)
    {
        var spawn = GpuDsl.Compile(spawnText, "spawn", KernelStage.Spawn);
        var state = new GpuEditorState();
        state = state with
        {
            ResourceAssetPaths = state.Program.Resources.ToDictionary(r => r.Id, _ => "builtin:white"),
            Program = state.Program with { Capacity = 16, InitialBurst = 16, SpawnRate = 0, Kernels = [spawn, GpuDsl.Compile(updateText, "update", KernelStage.Update)] }
        };
        var definition = Definition("GpuParticle");
        var id = Guid.NewGuid();
        var gpu = RenderGraphSchema.WithDefault(new GraphNodeSnapshot(id, definition.Kind, "Falling", 0, 0, definition.PortType, definition.PortCategory,
            Parameters: [new(GpuParticleEditorService.ParameterId, "gpuState", JsonSerializer.SerializeToElement(state, GpuParticleEditorService.Json))],
            ChildGraph: new GraphSnapshot([ParticleEmission.Create(id, 0, 16)], [])));
        var graph = GraphLayers.Ensure(new GraphSnapshot([gpu], []), GraphLayer.Field, out var container);
        var depth = Node("WorldFieldSceneDepth") with { Parameters = [Parameter("fieldName", "string", "Scene"), Parameter("thickness", "float", 0.25)] };
        return graph with
        {
            Nodes = graph.Nodes.Select(node => node.Id == container.Id ? node with { ChildGraph = new GraphSnapshot([depth], []) } : node).ToArray()
        };
    }

    private static GraphSnapshot WithUpdate(GraphSnapshot graph, string source) => graph with
    {
        Nodes = graph.Nodes.Select(node =>
        {
            if (node.KindDomain != "GpuParticle") return node;
            var state = GpuParticleEditorService.ReadState(node);
            state = state with
            {
                Program = state.Program with
                {
                    Kernels = state.Program.Kernels.Select(kernel => kernel.Stage == KernelStage.Update ? GpuDsl.Compile(source, kernel.Id, KernelStage.Update) : kernel).ToList()
                }
            };
            return node with
            {
                Parameters = (node.Parameters ?? []).Where(p => p.Id != GpuParticleEditorService.ParameterId)
                    .Append(new NodeParameterSnapshot(GpuParticleEditorService.ParameterId, "gpuState", JsonSerializer.SerializeToElement(state, GpuParticleEditorService.Json))).ToArray()
            };
        }).ToArray()
    };

    private static void Expect(Action action, string fragment)
    {
        try { action(); }
        catch (Exception error) when (error.Message.Contains(fragment, StringComparison.Ordinal)) { return; }
        throw new InvalidOperationException("Expected an error containing: " + fragment);
    }

    private static GraphNodeDefinition Definition(string name) => GraphNodeDefinition.All.Single(item => item.TypeName == name);
    private static GraphNodeSnapshot Node(string name)
    {
        var definition = Definition(name);
        return new GraphNodeSnapshot(Guid.NewGuid(), definition.Kind, definition.Name, 0, 0, definition.PortType, definition.PortCategory);
    }
    private static NodeParameterSnapshot Parameter<T>(string id, string type, T value) => new(id, type, JsonSerializer.SerializeToElement(value));
    private static void Require(bool valid, string message) { if (!valid) throw new InvalidOperationException(message); }
}
