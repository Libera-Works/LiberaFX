using System.Buffers.Binary;
using System.Text.Json;
using LiberaFx.Models.Graph;
using LiberaFx.Models.Commands;
using LiberaFx.Services.Compilation;
using LiberaFx.Services.Samples;
using LiberaFx.ViewModels.Graph;

namespace LiberaFx.Tests;

public static class CpuParticleCompilationTests
{
    internal static GraphSnapshot CreateFusableLifetimeFadeGraph()
    {
        var graph = ParticleSamples.Create("CpuFountain");
        var system = graph.Nodes.Single(Cpu);
        var child = system.ChildGraph!;
        var update = child.Nodes.Single(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleUpdate");
        var ug = update.ChildGraph!;
        var attrsIn = ug.Nodes.Single(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleAttributesInput");
        var attrsOut = ug.Nodes.Single(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleAttributesOutput");
        var divide = Node("Divide");
        var clamp = Node("Clamp", Parameter("b", "float", 0d), Parameter("c", "float", 1d));
        var invert = Node("Subtract", Parameter("a", "float", 1d));
        var rgba = Node("ComposeVector4", Parameter("r", "float", 0.2d), Parameter("g", "float", 0.65d), Parameter("b", "float", 1d));
        var toColor = Node("Vector4ToColor");
        var nodes = ug.Nodes.Where(node =>
                CpuParticleSchema.Name(node.Kind) is not ("GraphGroup" or "FloatFCurve" or "ComposeVector4" or "Vector4ToColor"))
            .Concat([divide, clamp, invert, rgba, toColor]).ToArray();
        var nodeIds = nodes.Select(node => node.Id).ToHashSet();
        var connections = ug.Connections
            .Where(edge => nodeIds.Contains(edge.SourceNodeId) && nodeIds.Contains(edge.TargetNodeId) &&
                           !(edge.TargetNodeId == attrsOut.Id && edge.TargetPortId == "color"))
            .Concat([
                new GraphConnectionSnapshot(attrsIn.Id, divide.Id, "a", "age"),
                new GraphConnectionSnapshot(attrsIn.Id, divide.Id, "b", "life"),
                new GraphConnectionSnapshot(divide.Id, clamp.Id, "a"),
                new GraphConnectionSnapshot(clamp.Id, invert.Id, "b", "value"),
                new GraphConnectionSnapshot(invert.Id, rgba.Id, "a"),
                new GraphConnectionSnapshot(rgba.Id, toColor.Id, "a", "value"),
                new GraphConnectionSnapshot(toColor.Id, attrsOut.Id, "color")
            ]).ToArray();
        update = update with { ChildGraph = ug with { Nodes = nodes, Connections = connections } };
        system = system with { ChildGraph = child with { Nodes = child.Nodes.Select(node => node.Id == update.Id ? update : node).ToArray() } };
        return graph with { Nodes = graph.Nodes.Select(node => node.Id == system.Id ? system : node).ToArray() };
    }

    private static void VerifyAheadOfTimeKernels()
    {
        var graph = CreateFusableLifetimeFadeGraph();
        var saved = JsonSerializer.Deserialize<GraphSnapshot>(JsonSerializer.Serialize(graph))!;
        var original = SpawnableGroupPackage.Compile(graph,
            options: new VfxCompileOptions { OptimizeCpuParticleKernels = false });
        var optimized = SpawnableGroupPackage.Compile(graph);
        Require(original.CpuPrograms.Length - optimized.CpuPrograms.Length == 5 * (256 + 8),
            "Distribution compilation must remove five instructions and their v11 type records.");
        Require(original.ParentBytecode.SequenceEqual(optimized.ParentBytecode),
            "CPU kernel optimization must preserve the outer effect program.");
        Require(GraphSnapshot.ContentEquals(graph, saved), "Offline optimization must preserve the editable source graph.");
        var debug = SpawnableGroupPackage.Compile(graph, options: VfxCompileOptions.LiveTransfer);
        Require(debug.CpuPrograms.SequenceEqual(original.CpuPrograms),
            "Live debug transfer must retain source-node instructions for stepping.");
        var restored = SpawnableGroupPackageBinary.Deserialize(SpawnableGroupPackageBinary.Serialize(optimized));
        Require(restored.CpuPrograms.SequenceEqual(optimized.CpuPrograms),
            "Preoptimized CPU code must survive ordinary package serialization.");
        Require(BinaryPrimitives.ReadUInt32LittleEndian(original.CpuPrograms) == 2,
            "CPU payloads without an emitter mesh must use version 2.");
        var fountain = SpawnableGroupPackage.Compile(LiberaFx.Services.Samples.ParticleSamples.Create("CpuFountain"));
        Require(BinaryPrimitives.ReadUInt32LittleEndian(fountain.CpuPrograms) == 2,
            "CpuFountain must compile to v2.");
        var mesh = SpawnableGroupPackage.Compile(LiberaFx.Services.Samples.ParticleSamples.Create("CpuMeshSurface"));
        Require(BinaryPrimitives.ReadUInt32LittleEndian(mesh.CpuPrograms) == 2,
            "CPU payloads with an emitter mesh must use version 2.");
        VerifyMeshVertexAndCounts();
        var oldPayload = original.CpuPrograms.ToArray();
        BinaryPrimitives.WriteUInt32LittleEndian(oldPayload, 1);
        var oldPackage = SpawnableGroupPackageBinary.Serialize(original with { CpuPrograms = oldPayload });
        Reject(() => CpuParticleBinaryOptimizer.OptimizePackage(oldPackage), "Legacy CPU payload optimization");
        var originalBytes = SpawnableGroupPackageBinary.Serialize(original);
        var savedBytes = originalBytes.ToArray();
        var rewritten = CpuParticleBinaryOptimizer.OptimizePackage(originalBytes);
        Require(rewritten.SequenceEqual(SpawnableGroupPackageBinary.Serialize(optimized)),
            "Optimization from the binary must match optimization from the source program.");
        Require(originalBytes.SequenceEqual(savedBytes), "Binary optimization must preserve its input buffer.");
        Require(CpuParticleBinaryOptimizer.OptimizePackage(rewritten).SequenceEqual(rewritten),
            "Optimizing an already optimized binary must be idempotent.");
        Reject(() => CpuParticleBinaryOptimizer.OptimizePackage(originalBytes[..^1]), "Truncated binary optimization");
        var fireworks = LiberaFx.Services.Samples.ParticleSamples.Create("Fireworks");
        var nestedOriginal = SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(fireworks,
            options: new VfxCompileOptions { OptimizeCpuParticleKernels = false }));
        var nestedOptimized = SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(fireworks));
        Require(CpuParticleBinaryOptimizer.OptimizePackage(nestedOriginal).SequenceEqual(nestedOptimized),
            "Binary optimization must relocate CPU kernels inside nested Spawnable templates too.");
    }

    private static void VerifyUnlimitedCustomAttributes()
    {
        var system = Node("CpuParticle", Parameter("rate", "float", 0d), Parameter("burst", "int", 1)) with
        {
            ChildGraph = CpuParticleSchema.CreateChild(Definition("CpuParticle").Kind)
        };
        var child = system.ChildGraph!;
        var spawn = child.Nodes.Single(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleSpawn");
        var spawnOut = spawn.ChildGraph!.Nodes.Single(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleAttributesOutput") with
        {
            Parameters = [Parameter("customCount", "int", 81)]
        };
        var value = Node("Float", Parameter("value", "float", 42.5));
        spawn = spawn with
        {
            ChildGraph = spawn.ChildGraph with
            {
                Nodes = [.. spawn.ChildGraph.Nodes.Where(n => n.Id != spawnOut.Id), spawnOut, value],
                Connections = [.. spawn.ChildGraph.Connections, new(value.Id, spawnOut.Id, "custom80")]
            }
        };

        var update = child.Nodes.Single(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleUpdate");
        var updateIn = update.ChildGraph!.Nodes.Single(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleAttributesInput") with
        {
            Parameters = [Parameter("customCount", "int", 81)]
        };
        var updateOut = update.ChildGraph.Nodes.Single(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleAttributesOutput");
        var toVec3 = Node("ScalarToVector3");
        update = update with
        {
            ChildGraph = update.ChildGraph with
            {
                Nodes = [.. update.ChildGraph.Nodes.Where(n => n.Id != updateIn.Id), updateIn, toVec3],
                Connections = [.. update.ChildGraph.Connections
                        .Where(edge => !(edge.TargetNodeId == updateOut.Id && edge.TargetPortId == "position")),
                    new(updateIn.Id, toVec3.Id, "a", "custom80"),
                    new(toVec3.Id, updateOut.Id, "position")]
            }
        };

        system = system with
        {
            ChildGraph = child with
            {
                Nodes = child.Nodes.Select(n =>
                    n.Id == spawn.Id ? spawn :
                    n.Id == update.Id ? update :
                    CpuParticleSchema.Name(n.Kind) == "CpuParticleSpriteDraw" ? n with { Parameters = [Parameter("assetPath", "string", "builtin:white")] } :
                    n).ToArray()
            }
        };
        var graph = new GraphSnapshot([system], []);
        GraphValidator.ValidateDocument(graph);
        var package = SpawnableGroupPackage.Compile(graph);
        Require(BinaryPrimitives.ReadUInt32LittleEndian(package.CpuPrograms.AsSpan(76, 4)) == 81,
            "CPU payload header must record the required dynamic customCount (> 64).");
    }

    private static void VerifyReadParticleById()
    {
        var system = Node("CpuParticle", Parameter("rate", "float", 0d), Parameter("burst", "int", 2)) with
        {
            ChildGraph = CpuParticleSchema.CreateChild(Definition("CpuParticle").Kind)
        };
        var child = system.ChildGraph!;
        var update = child.Nodes.Single(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleUpdate");
        var updateIn = update.ChildGraph!.Nodes.Single(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleAttributesInput");
        var updateOut = update.ChildGraph.Nodes.Single(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleAttributesOutput");
        var one = Node("Float", Parameter("value", "float", 1d));
        var sub = Node("Subtract");
        var readById = Node("CpuParticleReadById") with { Parameters = [Parameter("customCount", "int", 1)] };
        update = update with
        {
            ChildGraph = update.ChildGraph with
            {
                Nodes = [.. update.ChildGraph.Nodes, one, sub, readById],
                Connections = [.. update.ChildGraph.Connections
                        .Where(edge => !(edge.TargetNodeId == updateOut.Id && edge.TargetPortId == "position")),
                    new(updateIn.Id, sub.Id, "a", "id"),
                    new(one.Id, sub.Id, "b"),
                    new(sub.Id, readById.Id, "id"),
                    new(readById.Id, updateOut.Id, "position", "position")]
            }
        };
        system = system with
        {
            ChildGraph = child with
            {
                Nodes = child.Nodes.Select(n =>
                    n.Id == update.Id ? update :
                    CpuParticleSchema.Name(n.Kind) == "CpuParticleSpriteDraw" ? n with { Parameters = [Parameter("assetPath", "string", "builtin:white")] } :
                    n).ToArray()
            }
        };
        var graph = new GraphSnapshot([system], []);
        GraphValidator.ValidateDocument(graph);
        var package = SpawnableGroupPackage.Compile(graph);
        Require(package.CpuPrograms.Length > 0, "CpuParticleReadById must compile cleanly.");
    }

    private static void VerifyIntegrateMotion()
    {
        var graph = ParticleSamples.Create("CpuFountain");
        GraphValidator.ValidateDocument(graph);
        var package = SpawnableGroupPackage.Compile(graph);
        Require(package.CpuPrograms.Length > 0, "CpuFountain using CpuParticleIntegrateMotion must compile cleanly.");

        var system = graph.Nodes.Single(n => CpuParticleSchema.Name(n.Kind) == "CpuParticle");
        var child = system.ChildGraph!;
        var update = child.Nodes.Single(n => CpuParticleSchema.Name(n.Kind) == "CpuParticleUpdate");
        var motion = update.ChildGraph!.Nodes.Single(n => CpuParticleSchema.Name(n.Kind) == "CpuParticleIntegrateMotion");
        Require(motion.Parameters?.Any(p => p.Id == "acceleration") == true, "Integrate Motion must preserve acceleration parameter.");
        Require(update.ChildGraph!.Nodes.Any(n => n.Kind == GraphNodeKind.FloatFCurve), "CpuFountain Update must use FloatFCurve for opacity.");
        Require(update.ChildGraph!.Nodes.Any(n => n.GroupAsset?.Id == LiberaFx.Services.Assets.CpuParticleModuleLibrary.NormalizeAgeId),
            "CpuFountain Update must use Normalize Age standard module.");

        var emitterInput = Node("CpuParticleEmitterInput");
        var decompose = Node("DecomposeTransform");
        var sphere = Node("CpuParticleEmitterSphere");
        var spawn = child.Nodes.Single(n => CpuParticleSchema.Name(n.Kind) == "CpuParticleSpawn");
        var spawnEntry = spawn.ChildGraph!.Nodes.Single(n => CpuParticleSchema.Name(n.Kind) == "CpuParticleStageEvent");
        var spawnOut = spawn.ChildGraph!.Nodes.Single(n => CpuParticleSchema.Name(n.Kind) == "CpuParticleAttributesOutput");
        var spawnWithEmitter = spawn with
        {
            ChildGraph = new GraphSnapshot(
                [spawnEntry, emitterInput, decompose, sphere, spawnOut],
                [
                    new(spawnEntry.Id, spawnOut.Id, "signal", "then"),
                    new(emitterInput.Id, decompose.Id, "matrix", "matrix"),
                    new(decompose.Id, spawnOut.Id, "position", "position"),
                    new(sphere.Id, spawnOut.Id, "velocity", "normal"),
                    new(emitterInput.Id, spawnOut.Id, "life", "rate")
                ])
        };
        var updatedSystem = system with { ChildGraph = child with { Nodes = child.Nodes.Select(n => n.Id == spawn.Id ? spawnWithEmitter : n).ToArray() } };
        var emitterGraph = graph with { Nodes = graph.Nodes.Select(n => n.Id == system.Id ? updatedSystem : n).ToArray() };
        GraphValidator.ValidateDocument(emitterGraph);
        var emitterPkg = SpawnableGroupPackage.Compile(emitterGraph);
        Require(emitterPkg.CpuPrograms.Length > 0, "CpuParticleEmitterInput and shape Normal output must compile cleanly.");
    }

    public static void Run()
    {
        VerifyAheadOfTimeKernels();
        VerifyUnlimitedCustomAttributes();
        VerifyReadParticleById();
        VerifyIntegrateMotion();
        VerifyMatrixInputs();
        VerifyFlipbook();
        VerifyParticleMaterials();
        VerifyBurstTriggerLowering();
        VerifyDeltaMatrixAndTrMatrix();
        ParticleAtlasTests.Run();
        var graph = Fixture();
        GraphValidator.ValidateDocument(graph);
        var saved = JsonSerializer.Deserialize<GraphSnapshot>(JsonSerializer.Serialize(graph))!;
        Require(GraphSnapshot.ContentEquals(graph, saved), "CPU stage snapshots must roundtrip with stable IDs.");
        var package = SpawnableGroupPackage.Compile(saved);
        Require(package.Version == SpawnableGroupPackage.FormatVersion && package.CpuPrograms.Length > 0, "CPU must produce executable numeric payload.");
        var bytes = SpawnableGroupPackageBinary.Serialize(package);
        Require(BinaryPrimitives.ReadUInt16LittleEndian(bytes.AsSpan(4)) == 5, "CPU must use the canonical package envelope.");
        var restored = SpawnableGroupPackageBinary.Deserialize(bytes);
        Require(restored.CpuPrograms.SequenceEqual(package.CpuPrograms), "CPU payload must survive package serialization.");
        using var scene = JsonDocument.Parse(restored.RootRenderConfiguration);
        Require(scene.RootElement.GetProperty("cpuParticleVersion").GetInt32() == 1 &&
            scene.RootElement.GetProperty("cpuParticles").GetArrayLength() == 1,
            "CPU batch scene metadata must be present.");
        var stageIds = graph.Nodes.Single(Cpu).ChildGraph!.Nodes
            .Where(node => CpuParticleSchema.IsStage(node.Kind)).SelectMany(node => node.ChildGraph!.Nodes)
            .Where(node => !CpuParticleSchema.IsBoundary(node.Kind)).Select(node => node.Id).ToArray();
        Span<byte> uuid = stackalloc byte[16];
        foreach (var id in stageIds)
        {
            id.TryWriteBytes(uuid, true, out _);
            Require(!ContainsInstructionId(package.ParentBytecode, uuid), "CPU stage nodes must never leak into the parent numeric VM.");
        }
        Reject(() => VfxProgram.Compile(new([Node("CpuParticlePosition")], [])), "Stage-only attributes at root");
        Reject(() => VfxProgram.Compile(graph), "CPU raw-bytecode export");
        VerifyOuterSignalTarget(graph);
        var invalid = graph with { Nodes = [graph.Nodes.Single(Cpu) with
        {
            ChildGraph = graph.Nodes.Single(Cpu).ChildGraph! with
            {
                Nodes = graph.Nodes.Single(Cpu).ChildGraph!.Nodes.Where(node => CpuParticleSchema.Name(node.Kind) != "CpuParticleUpdate").ToArray()
            }
        }] };
        Reject(() => SpawnableGroupPackage.Compile(invalid), "Missing Update stage");
        var legacy = SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(new([Node("Float")], [])));
        Require(BinaryPrimitives.ReadUInt16LittleEndian(legacy.AsSpan(4)) == 5, "Non-CPU packages must use the canonical envelope.");

        var burst = Node("EmitterBurst", Parameter("count", "float", 4d));
        var trigger = Node("Signal");
        var burstProgram = VfxProgram.Compile(new([trigger, burst], [new(trigger.Id, burst.Id, "trigger")]));
        Require(burstProgram.CustomInstructions.Any(item => item.TypeId == GraphLogicalSchema.SignalToNumberTypeId),
            "Burst must lower to real CPU Signal counting, not a catalog-only trigger.");

        var history = new UndoRedoManager();
        var workspace = new GraphWorkspaceViewModel(history);
        var cpuDefinition = Definition("CpuParticle");
        var vm = workspace.CreateNode(cpuDefinition.Kind, 80, 80);
        Require(vm.ChildGraph?.Nodes.Count == 4 && workspace.EnterGraph(vm), "CPU authoring must use ordinary child navigation.");
        var spawn = workspace.Nodes.Single(node => CpuParticleSchema.Name(node.Definition.Kind) == "CpuParticleSpawn");
        var initialSpawnCount = spawn.ChildGraph!.Nodes.Count;
        Require(workspace.EnterGraph(spawn), "Spawn stage must be navigable.");
        var before = workspace.CreateSnapshot();
        workspace.CreateNode(Definition("CpuParticleSetLife").Kind, 800, 100);
        var after = workspace.CreateSnapshot();
        Require(!GraphSnapshot.ContentEquals(before, after), "Nested stage edits must be document state.");
        history.Undo();
        Require(GraphSnapshot.ContentEquals(before, workspace.CreateSnapshot()), "Stage edit Undo must restore the whole document.");
        history.Redo();
        Require(GraphSnapshot.ContentEquals(after, workspace.CreateSnapshot()), "Stage edit Redo must restore IDs and nested edits.");
        // History entry points are the same ordinary workspace commands, not a CPU-specific mutable model.
        workspace.NavigateToGraph(0);
        Require(workspace.Nodes.Single().ChildGraph!.Nodes.Single(node =>
            CpuParticleSchema.Name(node.Kind) == "CpuParticleSpawn").ChildGraph!.Nodes.Count == initialSpawnCount + 1,
            "Leaving a CPU stage must retain edits.");
        CpuParticleFlowTests.Run();
    }

    private static void VerifyOuterSignalTarget(GraphSnapshot graph)
    {
        var system = graph.Nodes.Single(Cpu);
        var output = system.ChildGraph!.Nodes
            .Single(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleUpdate").ChildGraph!.Nodes
            .Single(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleOutputSignal");
        var counter = Node("SignalToNumber");
        var withReset = graph with
        {
            Nodes = [.. graph.Nodes, counter],
            Connections = [.. graph.Connections, new(system.Id, counter.Id, "reset", CpuParticleSchema.PortId(output.Id))]
        };
        var lowered = CpuParticleCompilation.Lower(withReset, null, null);
        var relay = lowered.Graph.Connections.Single(edge => edge.TargetNodeId == counter.Id);
        Require(relay.TargetPortId == "reset" && relay.SourcePortId is null &&
            lowered.Graph.Nodes.Single(node => node.Id == relay.SourceNodeId).Kind == GraphNodeKind.Signal,
            "CPU output Signal must forward through an ordinary VM edge to Reset, not the first input.");
        var program = VfxProgram.Compile(lowered.Graph);
        var route = program.LogicalSignalRoutes.Single(item =>
            program.TypedInstructions[item.SourceIndex].NodeId == relay.SourceNodeId &&
            program.TypedInstructions[item.TargetIndex].NodeId == counter.Id);
        Require(route.TargetInputSlot == 1, "The VM route must encode Reset as slot 1, not Signal as slot 0.");
        var package = SpawnableGroupPackage.Compile(withReset);
        Span<byte> relayId = stackalloc byte[16];
        relay.SourceNodeId.TryWriteBytes(relayId, true, out _);
        Require(package.CpuPrograms.AsSpan().IndexOf(relayId) >= 0 &&
            ContainsInstructionId(package.ParentBytecode, relayId),
            "The CPU payload must dispatch to the compiled relay entry, not directly to the counter.");
    }

    public static GraphSnapshot Fixture()
    {
        var system = Node("CpuParticle", Parameter("rate", "float", 0d), Parameter("burst", "int", 3)) with
        {
            ChildGraph = CpuParticleSchema.CreateChild(Definition("CpuParticle").Kind)
        };
        var child = system.ChildGraph!;
        var update = child.Nodes.Single(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleUpdate");
        var input = Node("CpuParticleInputVector3");
        var setVelocity = Node("CpuParticleSetVelocity");
        var outputId = Node("CpuParticleOutputFloat");
        var id = Node("CpuParticleId");
        var outputSignal = Node("CpuParticleOutputSignal");
        var inputSignal = Node("CpuParticleInputSignal");
        var entry = update.ChildGraph!.Nodes.Single(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleStageEvent");
        var move = Node("CpuParticleMove");
        update = update with { ChildGraph = new(
            [entry, move, input, setVelocity, outputId, id, outputSignal, inputSignal],
            [new(entry.Id, setVelocity.Id, "signal", "then"),
             new(input.Id, setVelocity.Id, "value"), new(setVelocity.Id, move.Id, "signal", "then"),
             new(id.Id, outputId.Id, null, "value"), new(inputSignal.Id, outputSignal.Id)]) };
        system = system with { ChildGraph = child with
        {
            Nodes = child.Nodes.Select(node =>
                node.Id == update.Id ? update :
                CpuParticleSchema.Name(node.Kind) == "CpuParticleSpriteDraw" ? node with { Parameters = [Parameter("assetPath", "string", "builtin:white")] } :
                node).ToArray()
        } };
        var velocity = Node("FloatX3", Parameter("value", "vector3", new[] { 10d, 0, 0 }));
        return new([system, velocity], [new(velocity.Id, system.Id, CpuParticleSchema.PortId(input.Id))]);
    }

    public static GraphSnapshot MatrixFixture()
    {
        var graph = Fixture();
        var system = graph.Nodes.Single(Cpu);
        var spawn = system.ChildGraph!.Nodes.Single(n => CpuParticleSchema.Name(n.Kind) == "CpuParticleSpawn");
        var spawnEntry = spawn.ChildGraph!.Nodes.Single(n => CpuParticleSchema.Name(n.Kind) == "CpuParticleStageEvent");
        var shape = Node("CpuParticleEmitterBox", Parameter("extent", "vector3", new[] { 0d, 0, 0 }));
        var position = Node("CpuParticleSetPosition");
        spawn = spawn with { ChildGraph = new(
            [spawnEntry, shape, position],
            [new(spawnEntry.Id, position.Id, "signal", "then"),
             new(shape.Id, position.Id, "value", "value")]) };
        system = system with { ChildGraph = system.ChildGraph with
            { Nodes = system.ChildGraph.Nodes.Select(n => n.Id == spawn.Id ? spawn : n).ToArray() } };
        var matrix = Node("Transform", Parameter("position", "vector3", new[] { 10d, 20, 30 }));
        return graph with { Nodes = graph.Nodes.Where(n => n.Id != system.Id).Append(system).Append(matrix).ToArray(),
            Connections = [.. graph.Connections, new(matrix.Id, system.Id, "emitterMatrix", "value"),
                new(matrix.Id, system.Id, "drawMatrix", "value")] };
    }

    private static void VerifyMatrixInputs()
    {
        var package = SpawnableGroupPackage.Compile(MatrixFixture());
        using var render = JsonDocument.Parse(package.RootRenderConfiguration);
        var scene = render.RootElement;
        Require(scene.GetProperty("cpuParticleVersion").GetInt32() == 2 &&
            scene.GetProperty("cpuParticles")[0].GetProperty("drawMatrixRowNodeIds").GetArrayLength() == 4,
            "CPU Draw Matrix must automatically select the matching scene format and retain all four row bindings.");
        Span<byte> id = stackalloc byte[16];
        foreach (var row in scene.GetProperty("cpuParticles")[0].GetProperty("drawMatrixRowNodeIds").EnumerateArray())
        {
            row.GetGuid().TryWriteBytes(id, true, out _);
            Require(ContainsInstructionId(package.ParentBytecode, id), "CPU draw rows must be actual root VM values.");
        }
        Require(package.CpuPrograms.Length > 0, "CPU emitter Matrix must retain executable particle stages.");
    }

    private static void VerifyFlipbook()
    {
        var graph = MatrixFixture();
        var system = graph.Nodes.Single(Cpu);
        var child = system.ChildGraph!;
        var draw = child.Nodes.Single(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleSpriteDraw");
        GraphSnapshot WithAtlas(int columns) => graph with
        {
            Nodes = graph.Nodes.Select(node => node.Id != system.Id ? node : system with
            {
                ChildGraph = child with { Nodes = child.Nodes.Select(n => n.Id != draw.Id ? n : draw with
                {
                    Parameters = [Parameter("assetPath", "string", "builtin:white"),
                        Parameter("flipbookEnabled", "bool", true), Parameter("atlasColumns", "int", columns),
                        Parameter("atlasRows", "int", 2), Parameter("atlasFps", "float", 12d),
                        Parameter("atlasStartFrame", "int", 1), Parameter("atlasOverLife", "bool", true)]
                }).ToArray() }
            }).ToArray()
        };
        var source = WithAtlas(2);
        var roundtrip = JsonSerializer.Deserialize<GraphSnapshot>(JsonSerializer.Serialize(source))!;
        var package = SpawnableGroupPackageBinary.Deserialize(SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(roundtrip)));
        using var render = JsonDocument.Parse(package.RootRenderConfiguration);
        var scene = render.RootElement;
        var item = scene.GetProperty("cpuParticles")[0];
        var atlas = item.GetProperty("flipbook");
        Require(scene.GetProperty("cpuParticleVersion").GetInt32() == 3 &&
            item.GetProperty("drawMatrixRowNodeIds").GetArrayLength() == 4 &&
            atlas.GetProperty("columns").GetInt32() == 2 && atlas.GetProperty("rows").GetInt32() == 2 &&
            atlas.GetProperty("startFrame").GetInt32() == 1 && atlas.GetProperty("overLife").GetBoolean(),
            "Flipbook must survive document/package serialization alongside Draw Matrix, with an explicit runtime version.");
        Reject(() => SpawnableGroupPackage.Compile(WithAtlas(65)), "Out of range atlas");
    }

    private static void VerifyParticleMaterials()
    {
        var procTex = Node("ProceduralTexture");
        var procMat = Node("ProceduralMaterial");
        var system = Node("CpuParticle");
        var child = CpuParticleSchema.CreateChild(Definition("CpuParticle").Kind);
        var inputMat = child.Nodes.Single(n => CpuParticleSchema.Name(n.Kind) == "CpuParticleInputMaterial");
        var matSchema = RenderNodeSchema.EncodeMaterials([new(0, "/Game/Materials/M_CpuMat", "M_CpuMat", [])]);
        var engineMat = Node("EngineMaterial", Parameter("materialSchema", "string", matSchema));
        system = system with { ChildGraph = child };
        var engineGraph = new GraphSnapshot([engineMat, system],
            [new(engineMat.Id, system.Id, CpuParticleSchema.PortId(inputMat.Id), "value")]);
        var enginePkg = SpawnableGroupPackage.Compile(engineGraph);
        using (var engineRender = JsonDocument.Parse(enginePkg.RootRenderConfiguration))
        {
            var item = engineRender.RootElement.GetProperty("cpuParticles")[0];
            Require(item.GetProperty("materials")[0].GetProperty("path").GetString() == "/Game/Materials/M_CpuMat",
                "EngineMaterial connected to CpuParticle Material pin must emit its material path.");
            Require(!item.TryGetProperty("proceduralMaterial", out _),
                "EngineMaterial-wired CPU particle must not emit proceduralMaterial.");
        }
        var cpuGraph = new GraphSnapshot([procTex, procMat, system],
            [new(procTex.Id, procMat.Id, "texture0", "value"), new(procMat.Id, system.Id, CpuParticleSchema.PortId(inputMat.Id), "value")]);
        var cpuPkg = SpawnableGroupPackage.Compile(cpuGraph);
        using (var render = JsonDocument.Parse(cpuPkg.RootRenderConfiguration))
        {
            var root = render.RootElement;
            Require(root.GetProperty("cpuParticleVersion").GetInt32() == 5, "CPU particle materials require version 5.");
            var item = root.GetProperty("cpuParticles")[0];
            Require(item.GetProperty("proceduralMaterial").GetGuid() == procMat.Id, "CPU particle must emit proceduralMaterial.");
            Require(!item.TryGetProperty("materials", out _),
                "ProceduralMaterial-wired CPU particle must not emit engine materials.");
            Require(root.GetProperty("proceduralResources").EnumerateArray()
                .Any(r => r.GetProperty("nodeId").GetGuid() == procMat.Id),
                "CPU particle proceduralMaterial must be included in proceduralResources.");
        }

        var gpu = Node("GpuParticle", Parameter("materialSchema", "string", matSchema));
        var gpuGraph = new GraphSnapshot([procTex, procMat, gpu],
            [new(procTex.Id, procMat.Id, "texture0", "value"), new(procMat.Id, gpu.Id, "proceduralMaterial", "value")]);
        var gpuPkg = SpawnableGroupPackage.Compile(gpuGraph);
        using (var gpuRender = JsonDocument.Parse(gpuPkg.RootRenderConfiguration))
        {
            Require(gpuRender.RootElement.GetProperty("proceduralResources").EnumerateArray()
                .Any(r => r.GetProperty("nodeId").GetGuid() == procMat.Id),
                "GPU particle proceduralMaterial must be included in proceduralResources.");
        }
        using var gpuPayload = JsonDocument.Parse(gpuPkg.RootGpuPrograms);
        var rb = gpuPayload.RootElement.GetProperty("programs")[0].GetProperty("unreal").GetProperty("rendererBindings")[0];
        Require(gpuPayload.RootElement.GetProperty("programs")[0].GetProperty("unreal").GetProperty("rendererBindingsVersion").GetInt32() == 3,
            "GPU particle materials require rendererBindingsVersion 3.");
        Require(rb.GetProperty("proceduralMaterial").GetGuid() == procMat.Id, "GPU particle must emit proceduralMaterial.");
        Require(rb.GetProperty("materials")[0].GetProperty("path").GetString() == "/Game/Materials/M_CpuMat",
            "GPU particle must emit engine material slot 0.");
    }

    // Called only by an explicitly invoked fixture command; never runs a build/editor.
    public static void WriteNativeFixture(string directory)
    {
        if (!Path.IsPathFullyQualified(directory) || Directory.Exists(directory))
        {
            throw new ArgumentException("Supply an absolute NEW isolated temporary directory.");
        }
        Directory.CreateDirectory(directory);
        File.WriteAllBytes(Path.Combine(directory, "cpu-emitter-matrix.lfxp"),
            SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(MatrixFixture())));
        File.WriteAllBytes(Path.Combine(directory, "cpu-particles.lfxp"),
            SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(Fixture())));
        var atlasSystem = Node("CpuParticle", Parameter("rate", "float", 0d), Parameter("burst", "int", 1)) with
        { ChildGraph = CpuParticleSchema.CreateChild(Definition("CpuParticle").Kind) };
        atlasSystem = atlasSystem with { ChildGraph = atlasSystem.ChildGraph! with
        {
            Nodes = atlasSystem.ChildGraph!.Nodes.Select(node => CpuParticleSchema.Name(node.Kind) != "CpuParticleSpriteDraw" ? node : node with
            {
                Parameters = [Parameter("assetPath", "string", "/Game/LibraTests/Atlas.Atlas"), Parameter("flipbookEnabled", "bool", true),
                    Parameter("atlasColumns", "int", 2), Parameter("atlasRows", "int", 2), Parameter("atlasFps", "float", 4d)]
            }).ToArray()
        } };
        File.WriteAllBytes(Path.Combine(directory, "cpu-flipbook.lfxp"),
            SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(new([atlasSystem], []))));
        var renderGraph = Fixture();
        var system = renderGraph.Nodes.Single(Cpu);
        var child = system.ChildGraph!;
        var spawn = child.Nodes.Single(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleSpawn");
        var velocity = spawn.ChildGraph!.Nodes.Single(node =>
            CpuParticleSchema.Name(node.Kind) == "CpuParticleAttributesOutput");
        var color = Node("CpuParticleSetColor",
            Parameter("value", "color", new[] { 1d, 0.1, 0.05, 0.5 }));
        spawn = spawn with { ChildGraph = spawn.ChildGraph with
        {
            Nodes = [.. spawn.ChildGraph.Nodes, color],
            Connections = [.. spawn.ChildGraph.Connections, new(velocity.Id, color.Id, "signal", "then")]
        } };
        system = system with { ChildGraph = child with
        {
            Nodes = child.Nodes.Select(node => node.Id == spawn.Id ? spawn : node).ToArray()
        } };
        renderGraph = renderGraph with
        {
            Nodes = renderGraph.Nodes.Select(node => node.Id == system.Id ? system : node).ToArray()
        };
        File.WriteAllBytes(Path.Combine(directory, "cpu-particles-render.lfxp"),
            SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(renderGraph)));
    }
    private static void VerifyMeshVertexAndCounts()
    {
        var graph = ParticleSamples.Create("CpuMeshSurface");
        var system = graph.Nodes.Single(Cpu);
        var child = system.ChildGraph!;
        var spawn = child.Nodes.Single(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleSpawn");
        var spawnGraph = spawn.ChildGraph!;
        var meshInfo = spawnGraph.Nodes.Single(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleGetMeshInfo");
        var vertexPos = Node("CpuParticleMeshVertexPosition");
        var setPos = spawnGraph.Nodes.Single(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleAttributesOutput");
        var updatedConnections = spawnGraph.Connections
            .Where(edge => !(edge.TargetNodeId == setPos.Id && edge.TargetPortId == "position"))
            .Append(new GraphConnectionSnapshot(meshInfo.Id, vertexPos.Id, "vertex", "vertexCount"))
            .Append(new GraphConnectionSnapshot(vertexPos.Id, setPos.Id, "position", "value"))
            .ToArray();
        spawn = spawn with { ChildGraph = spawnGraph with { Nodes = [.. spawnGraph.Nodes, vertexPos], Connections = updatedConnections } };
        system = system with { ChildGraph = child with { Nodes = child.Nodes.Select(node => node.Id == spawn.Id ? spawn : node).ToArray() } };
        var compiled = SpawnableGroupPackage.Compile(graph with { Nodes = graph.Nodes.Select(node => node.Id == system.Id ? system : node).ToArray() });
        Require(BinaryPrimitives.ReadUInt32LittleEndian(compiled.CpuPrograms) == 2,
            "CPU payloads with mesh vertex and count nodes must compile to v2.");
    }
    private static bool Cpu(GraphNodeSnapshot node) => CpuParticleSchema.IsContainer(node.Kind);
    private static GraphNodeDefinition Definition(string name) => GraphNodeDefinition.All.Single(item => item.TypeName == name);
    private static void VerifyBurstTriggerLowering()
    {
        // 1. CPU Particle: OnStart -> CpuParticle.burstTrigger with burstCount=12
        var cpuGraph = ParticleSamples.Create("CpuFountain");
        var system = cpuGraph.Nodes.Single(Cpu);
        var start = Node("OnStart");
        var cpuParams = (system.Parameters ?? []).Where(p => p.Id is not "rate" and not "burst" and not "burstCount")
            .Concat([Parameter("rate", "float", 0d), Parameter("burst", "int", 0), Parameter("burstCount", "float", 12d)]).ToArray();
        var cpuWithBurst = new GraphSnapshot(
            cpuGraph.Nodes.Select(n => n.Id == system.Id ? n with { Parameters = cpuParams } : n).Append(start).ToArray(),
            cpuGraph.Connections.Append(new GraphConnectionSnapshot(start.Id, system.Id, "burstTrigger", "then")).ToArray());
        GraphValidator.ValidateDocument(cpuWithBurst);
        var cpuPkg = SpawnableGroupPackage.Compile(cpuWithBurst);
        var expectedBurstTypeId = system.Id.ToByteArray(bigEndian: true);
        expectedBurstTypeId[0] ^= 0x4c; expectedBurstTypeId[1] ^= 0x42; expectedBurstTypeId[2] ^= 0x46; expectedBurstTypeId[3] ^= 0x58;
        Require(cpuPkg.ParentBytecode.AsSpan().IndexOf(expectedBurstTypeId) >= 0,
            "CPU burstTrigger must compile into the parent VFX program with deterministic burst signal TypeId.");

        // 2. GPU Particle: OnStart -> GpuParticle.burstTrigger with wired burstCount=24
        var gpuGraph = ParticleSamples.Create("GpuCurl100k");
        var gpuNode = gpuGraph.Nodes.Single(n => n.Kind.Value == "GpuParticle");
        var gpuStart = Node("OnStart");
        var countNode = Node("Float", Parameter("value", "float", 24d));
        var gpuWithBurst = new GraphSnapshot(
            gpuGraph.Nodes.Concat([gpuStart, countNode]).ToArray(),
            gpuGraph.Connections.Concat([
                new GraphConnectionSnapshot(gpuStart.Id, gpuNode.Id, "burstTrigger", "then"),
                new GraphConnectionSnapshot(countNode.Id, gpuNode.Id, "burstCount")
            ]).ToArray());
        GraphValidator.ValidateDocument(gpuWithBurst);
        var gpuPkg = SpawnableGroupPackage.Compile(gpuWithBurst);
        using var renderDoc = JsonDocument.Parse(gpuPkg.RootRenderConfiguration);
        Require(renderDoc.RootElement.TryGetProperty("gpuBurstTriggers", out var triggers) &&
            triggers.GetArrayLength() == 1 &&
            triggers[0].GetProperty("nodeId").GetString() == gpuNode.Id.ToString("D"),
            "GPU burstTrigger must emit gpuBurstTriggers metadata in render_config.");
    }

    private static void VerifyDeltaMatrixAndTrMatrix()
    {
        var trGraph = new GraphSnapshot(
            [Node("Transform", Parameter("position", "vector3", new double[] { 1, 2, 3 }), Parameter("scale", "vector3", new double[] { 5, 6, 7 })),
             Node("ExtractTRMatrix")],
            []);
        var trNodes = trGraph.Nodes.ToArray();
        trGraph = trGraph with { Connections = [new(trNodes[0].Id, trNodes[1].Id, "matrix", "value")] };
        GraphValidator.ValidateDocument(trGraph);
        var trProgram = VfxProgram.Compile(trGraph);
        Require(trProgram.TypedInstructions.Count > 0, "ExtractTRMatrix must compile cleanly.");

        var graph = ParticleSamples.Create("CpuFountain");
        var system = graph.Nodes.Single(Cpu);
        var child = system.ChildGraph!;
        var update = child.Nodes.Single(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleUpdate");
        var ug = update.ChildGraph!;
        var attrsIn = ug.Nodes.Single(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleAttributesInput");
        var attrsOut = ug.Nodes.Single(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleAttributesOutput");
        LiberaFx.Services.Assets.CpuParticleModuleLibrary.TryCreate(
            LiberaFx.Services.Assets.CpuParticleModuleLibrary.FollowEmitterId, out var followAsset);
        var followId = Guid.NewGuid();
        var followNode = new GraphNodeSnapshot(followId, GraphNodeKind.GraphGroup, followAsset.Name, 300, 300,
            "Float", GraphPortCategory.Parameter, ChildGraph: followAsset.Graph,
            GroupAsset: new GroupAssetReference(followAsset.Id, followAsset.Revision, false));
        var posInPort = GroupBoundarySchema.InputPortId(
            followAsset.Graph.Nodes.Single(n => n.Kind.Value == "GroupInputVector3" && n.Name == "Position").Id);
        var posOutPort = GroupBoundarySchema.OutputPortId(
            followAsset.Graph.Nodes.Single(n => n.Kind.Value == "GroupOutputVector3").Id);
        var newUg = ug with
        {
            Nodes = [.. ug.Nodes, followNode],
            Connections = [.. ug.Connections.Where(e => !(e.TargetNodeId == attrsOut.Id && e.TargetPortId == "position")),
                new(attrsIn.Id, followId, posInPort, "position"),
                new(followId, attrsOut.Id, "position", posOutPort)]
        };
        var transform = Node("Transform", Parameter("position", "vector3", new double[] { 2, 0, 0 }));
        var fullGraph = graph with
        {
            Nodes = [.. graph.Nodes.Select(n => n.Id != system.Id ? n : system with
            {
                ChildGraph = child with { Nodes = child.Nodes.Select(s => s.Id != update.Id ? s : s with { ChildGraph = newUg }).ToArray() }
            }), transform],
            Connections = [.. graph.Connections, new(transform.Id, system.Id, "emitterMatrix", "value")]
        };
        GraphValidator.ValidateDocument(fullGraph);
        var pkg = SpawnableGroupPackage.Compile(fullGraph);
        Require(pkg.CpuPrograms.Length > 0, "Follow Emitter with Delta Matrix must compile cleanly.");

        // Preview Solo/Mute visibility filter must hide non-soloed systems cleanly without mutating Distribution.
        var hidden = PreviewVisibilityFilter.ComputeHiddenIds(fullGraph, new HashSet<Guid>(), new HashSet<Guid> { system.Id });
        Require(!hidden.Contains(system.Id), "Soloed CpuParticle system must stay visible.");
        var mutedHidden = PreviewVisibilityFilter.ComputeHiddenIds(fullGraph, new HashSet<Guid> { system.Id }, new HashSet<Guid>());
        Require(mutedHidden.Contains(system.Id), "Muted CpuParticle system must be hidden.");
        var mutedScene = CpuParticleCompilation.AddDraws("{\"type\":\"render_config\",\"nodes\":[]}"u8.ToArray(),
            fullGraph, null, new VfxCompileOptions { HiddenPreviewNodeIds = mutedHidden });
        using var mutedDoc = JsonDocument.Parse(mutedScene);
        Require(mutedDoc.RootElement.GetProperty("cpuParticles").GetArrayLength() == 0,
            "Muted CpuParticle system must emit zero preview draws.");

        // Multi-renderer stack: two CpuParticleSpriteDraw nodes in one CpuParticle container + per-Draw Solo.
        var baseDraw = child.Nodes.Single(n => CpuParticleSchema.Name(n.Kind) == "CpuParticleSpriteDraw");
        var secondDraw = Node("CpuParticleSpriteDraw",
            Parameter("textureSource", "enum:ab42721e-d2c3-43e9-a96d-c80000000001", 2),
            Parameter("blendMode", "string", "Alpha"),
            Parameter("drawScale", "float", 2.5));
        var multiDrawGraph = graph with
        {
            Nodes = graph.Nodes.Select(n => n.Id != system.Id ? n : system with
            {
                ChildGraph = child with { Nodes = [.. child.Nodes, secondDraw] }
            }).ToArray()
        };
        GraphValidator.ValidateDocument(multiDrawGraph);
        var multiPkg = SpawnableGroupPackage.Compile(multiDrawGraph);
        using var multiRender = JsonDocument.Parse(multiPkg.RootRenderConfiguration);
        Require(multiRender.RootElement.GetProperty("cpuParticles").GetArrayLength() == 2,
            "Multi-renderer CpuParticle container must emit both CpuParticleSpriteDraw entries.");
        var soloDrawHidden = PreviewVisibilityFilter.ComputeHiddenIds(multiDrawGraph, new HashSet<Guid>(), new HashSet<Guid> { secondDraw.Id });
        var soloDrawScene = CpuParticleCompilation.AddDraws("{\"type\":\"render_config\",\"nodes\":[]}"u8.ToArray(),
            multiDrawGraph, null, new VfxCompileOptions { HiddenPreviewNodeIds = soloDrawHidden });
        using var soloDrawDoc = JsonDocument.Parse(soloDrawScene);
        Require(soloDrawDoc.RootElement.GetProperty("cpuParticles").GetArrayLength() == 1 &&
            soloDrawDoc.RootElement.GetProperty("cpuParticles")[0].GetProperty("drawScale").GetDouble() == 2.5,
            "Soloing one Draw inside a multi-renderer CpuParticle must emit only that Draw.");

        // Verify all Location modules & TransformSpawn compile cleanly inside Spawn.
        foreach (var moduleId in new[]
        {
            LiberaFx.Services.Assets.CpuParticleModuleLibrary.TransformSpawnId,
            LiberaFx.Services.Assets.CpuParticleModuleLibrary.SphereLocationId,
            LiberaFx.Services.Assets.CpuParticleModuleLibrary.BoxLocationId,
            LiberaFx.Services.Assets.CpuParticleModuleLibrary.TorusLocationId,
            LiberaFx.Services.Assets.CpuParticleModuleLibrary.ConeLocationId,
            LiberaFx.Services.Assets.CpuParticleModuleLibrary.MeshShellId
        })
        {
            Require(LiberaFx.Services.Assets.CpuParticleModuleLibrary.TryCreate(moduleId, out var modAsset),
                $"Standard module {moduleId} must load.");
            var modSpawn = child.Nodes.Single(n => CpuParticleSchema.Name(n.Kind) == "CpuParticleSpawn");
            var mg = modSpawn.ChildGraph!;
            var modOut = mg.Nodes.Single(n => CpuParticleSchema.Name(n.Kind) == "CpuParticleAttributesOutput");
            var modNodeId = Guid.NewGuid();
            var modNode = new GraphNodeSnapshot(modNodeId, GraphNodeKind.GraphGroup, modAsset.Name, 300, 300,
                "Float", GraphPortCategory.Parameter, ChildGraph: modAsset.Graph,
                GroupAsset: new GroupAssetReference(modAsset.Id, modAsset.Revision, false));
            var outPort = GroupBoundarySchema.OutputPortId(
                modAsset.Graph.Nodes.First(n => n.Kind.Value == "GroupOutputVector3").Id);
            var modMg = mg with
            {
                Nodes = [.. mg.Nodes, modNode],
                Connections = [.. mg.Connections.Where(e => !(e.TargetNodeId == modOut.Id && e.TargetPortId == "position")),
                    new(modNodeId, modOut.Id, "position", outPort)]
            };
            var modGraph = graph with
            {
                Nodes = graph.Nodes.Select(n => n.Id != system.Id ? n : system with
                {
                    ChildGraph = child with { Nodes = child.Nodes.Select(s => s.Id != modSpawn.Id ? s : s with { ChildGraph = modMg }).ToArray() }
                }).ToArray()
            };
            GraphValidator.ValidateDocument(modGraph);
            Require(SpawnableGroupPackage.Compile(modGraph).CpuPrograms.Length > 0,
                $"Module {modAsset.Name} must compile cleanly.");
        }
    }

    private static GraphNodeSnapshot Node(string name, params NodeParameterSnapshot[] parameters)
    {
        var definition = Definition(name);
        return new(Guid.NewGuid(), definition.Kind, definition.Name, 80, 80, definition.PortType,
            definition.PortCategory, Parameters: parameters.Length == 0 ? null : parameters);
    }
    private static NodeParameterSnapshot Parameter<T>(string id, string type, T value) => new(id, type, JsonSerializer.SerializeToElement(value));
    private static bool ContainsInstructionId(byte[] bytes, ReadOnlySpan<byte> id)
    {
        var count = BinaryPrimitives.ReadInt32LittleEndian(bytes.AsSpan(8));
        var stride = bytes[4] >= 3 ? 256 : 96;
        for (var index = 0; index < count; index++)
        {
            if (bytes.AsSpan(16 + index * stride, 16).SequenceEqual(id))
            {
                return true;
            }
        }
        return false;
    }
    private static void Reject(Action action, string message)
    {
        try
        {
            action();
        }
        catch (InvalidDataException)
        {
            return;
        }
        throw new InvalidOperationException(message + " must fail explicitly.");
    }
    private static void Require(bool condition, string message)
    {
        if (!condition)
        {
            throw new InvalidOperationException(message);
        }
    }
}
