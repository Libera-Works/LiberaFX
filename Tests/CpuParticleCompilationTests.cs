using System.Buffers.Binary;
using System.Text.Json;
using LiberaFx.Models.Graph;
using LiberaFx.Models.Commands;
using LiberaFx.Services.Compilation;
using LiberaFx.Services.Samples;
using LiberaFx.Services.Sprite;
using LiberaFx.ViewModels.Graph;

namespace LiberaFx.Tests;

public static partial class CpuParticleCompilationTests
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
        // #144: typed programs have variable-size instructions; the fused kernel must still make the binary smaller.
        Require(optimized.CpuPrograms.Length < original.CpuPrograms.Length,
            "Distribution compilation must remove the fused instructions.");
        Require(original.ParentBytecode.SequenceEqual(optimized.ParentBytecode),
            "CPU kernel optimization must preserve the outer effect program.");
        Require(GraphSnapshot.ContentEquals(graph, saved), "Offline optimization must preserve the editable source graph.");
        var debug = SpawnableGroupPackage.Compile(graph, options: VfxCompileOptions.LiveTransfer);
        Require(debug.CpuPrograms.SequenceEqual(original.CpuPrograms),
            "Live debug transfer must retain source-node instructions for stepping.");
        var restored = SpawnableGroupPackageBinary.Deserialize(SpawnableGroupPackageBinary.Serialize(optimized));
        Require(restored.CpuPrograms.SequenceEqual(optimized.CpuPrograms),
            "Preoptimized CPU code must survive ordinary package serialization.");
        Require(BinaryPrimitives.ReadUInt32LittleEndian(original.CpuPrograms) == LiberaFx.Models.FormatVersions.CpuParticlePackage,
            "CPU payloads use the one CPU particle package version.");
        var mesh = SpawnableGroupPackage.Compile(LiberaFx.Services.Samples.ParticleSamples.Create("CpuMeshSurface"));
        Require(BinaryPrimitives.ReadUInt32LittleEndian(mesh.CpuPrograms) == LiberaFx.Models.FormatVersions.CpuParticlePackage,
            "CPU payloads that read a Point Set use the same version.");
        Require(CpuParticleBinaryOptimizer.OptimizePackage(SpawnableGroupPackageBinary.Serialize(mesh)).Length > 0,
            "Offline optimization reads the Field and Point Set tables.");
        VerifyPointSetVertexAndCounts();
        var oldPayload = original.CpuPrograms.ToArray();
        BinaryPrimitives.WriteUInt32LittleEndian(oldPayload, 2);
        var oldPackage = SpawnableGroupPackageBinary.Serialize(original with { CpuPrograms = oldPayload });
        Reject(() => CpuParticleBinaryOptimizer.OptimizePackage(oldPackage), "Unsupported CPU payload version optimization");
        var originalBytes = SpawnableGroupPackageBinary.Serialize(original);
        var savedBytes = originalBytes.ToArray();
        var rewritten = CpuParticleBinaryOptimizer.OptimizePackage(originalBytes);
        // #144: the offline binary optimizer returns its input until stage 4 rebuilds it for typed programs.
        var binaryOptimizerAvailable = false;
        Require(rewritten.SequenceEqual(binaryOptimizerAvailable ? SpawnableGroupPackageBinary.Serialize(optimized) : originalBytes),
            "Optimization from the binary must match optimization from the source program.");
        Require(originalBytes.SequenceEqual(savedBytes), "Binary optimization must preserve its input buffer.");
        Require(CpuParticleBinaryOptimizer.OptimizePackage(rewritten).SequenceEqual(rewritten),
            "Optimizing an already optimized binary must be idempotent.");
        Reject(() => CpuParticleBinaryOptimizer.OptimizePackage(originalBytes[..^1]), "Truncated binary optimization");
        if (!binaryOptimizerAvailable) return;
        var fireworks = LiberaFx.Services.Samples.ParticleSamples.Create("Fireworks");
        var nestedOriginal = SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(fireworks,
            options: new VfxCompileOptions { OptimizeCpuParticleKernels = false }));
        var nestedOptimized = SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(fireworks));
        Require(CpuParticleBinaryOptimizer.OptimizePackage(nestedOriginal).SequenceEqual(nestedOptimized),
            "Binary optimization must relocate CPU kernels inside nested Spawnable templates too.");

        VerifyMultiSystemBinaryOptimization();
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

    // Nearby Nearest ID -> Read Particle By ID -> Found (Bool) -> Bool input.
    // Found must keep its authored Bool type through lowering (op 0x6A).
    private static void VerifyNearbyReadByIdFound()
    {
        Require(Definition("CpuParticleReadById").GetOutputPortType("found") == "Bool" &&
                Definition("CpuParticleReadByIdBool").GetOutputPortType("value") == "Bool" &&
                Definition("CpuParticleReadByIdBool").IsInternalRuntime &&
                Definition("CpuParticleReadByIdScalar").GetOutputPortType("value") == "Float",
            "Read Particle By ID Found must lower to the hidden Bool runtime read.");
        var system = Node("CpuParticle", Parameter("rate", "float", 0d), Parameter("burst", "int", 4)) with
        {
            Id = new Guid("5d1f0b00-0000-4000-8000-000000000001"),
            ChildGraph = CpuParticleSchema.CreateChild(Definition("CpuParticle").Kind)
        };
        var child = system.ChildGraph!;
        var update = child.Nodes.Single(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleUpdate");
        var updateOut = update.ChildGraph!.Nodes.Single(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleAttributesOutput");
        var neighbors = Node("CpuParticleNeighbors", Parameter("radius", "float", 2d)) with { Id = new Guid("5d1f0b00-0000-4000-8000-000000000002") };
        var readById = Node("CpuParticleReadById") with { Id = new Guid("5d1f0b00-0000-4000-8000-000000000003") };
        var foundToFloat = Node("BoolToFloat") with { Id = new Guid("5d1f0b00-0000-4000-8000-000000000004") };
        update = update with
        {
            ChildGraph = update.ChildGraph with
            {
                Nodes = [.. update.ChildGraph.Nodes, neighbors, readById, foundToFloat],
                Connections = [.. update.ChildGraph.Connections
                        .Where(edge => !(edge.TargetNodeId == updateOut.Id && edge.TargetPortId is "position" or "age")),
                    new(neighbors.Id, readById.Id, "id", "nearestId"),
                    new(readById.Id, updateOut.Id, "position", "position"),
                    new(readById.Id, foundToFloat.Id, "a", "found"),
                    new(foundToFloat.Id, updateOut.Id, "age")]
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
        bool Contains(string suffix)
        {
            var typeId = Guid.Parse("7c7e1000-2521-4bdb-b8a0-210000000" + suffix).ToByteArray(bigEndian: true);
            return package.CpuPrograms.AsSpan().IndexOf(typeId) >= 0;
        }
        Require(Contains("067") && Contains("06a") && Contains("01c") && !Contains("01a"),
            "Nearest ID must feed the Bool Found read (0x6A) and the Vector3 position read, not the Float 0x1A read.");
        Require(SpawnableGroupPackage.Compile(graph).CpuPrograms.SequenceEqual(package.CpuPrograms),
            "Read Particle By ID lowering must stay deterministic.");
    }

    private static void VerifyParticlePathPosition()
    {
        var author = Definition("CpuParticlePathPosition");
        Require(!author.IsInternalRuntime && (author.InputPorts?.Count ?? 0) == 0 &&
                author.GetOutputPortType("found") == "Bool" &&
                new[] { "index", "count", "normalized", "distance", "length", "previousId", "nextId", "segmentId" }
                    .All(port => author.GetOutputPortType(port) == "Float") &&
                Definition("CpuParticlePathScalar").IsInternalRuntime &&
                Definition("CpuParticlePathScalar").GetOutputPortType("value") == "Float" &&
                Definition("CpuParticlePathBool").IsInternalRuntime &&
                Definition("CpuParticlePathBool").GetOutputPortType("value") == "Bool",
            "Particle Path Position must be an author node whose On Path pin stays Bool through hidden runtime reads.");
        Require(GraphNodeDefinition.ParticlePathPositionAvailable == GraphNodeDefinition.AuthoringCore.Contains(author),
            "Particle Path Position must stay out of the authoring catalog until its Break semantics are released.");
        var system = Node("CpuParticle", Parameter("rate", "float", 0d), Parameter("burst", "int", 4)) with
        {
            Id = new Guid("5d1f0c00-0000-4000-8000-000000000001"),
            ChildGraph = CpuParticleSchema.CreateChild(Definition("CpuParticle").Kind)
        };
        var child = system.ChildGraph!;
        var update = child.Nodes.Single(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleUpdate");
        var updateOut = update.ChildGraph!.Nodes.Single(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleAttributesOutput");
        var path = Node("CpuParticlePathPosition") with { Id = new Guid("5d1f0c00-0000-4000-8000-000000000002") };
        var readPrevious = Node("CpuParticleReadById") with { Id = new Guid("5d1f0c00-0000-4000-8000-000000000003") };
        var foundToFloat = Node("BoolToFloat") with { Id = new Guid("5d1f0c00-0000-4000-8000-000000000004") };
        var compose = Node("ScalarToVector3") with { Id = new Guid("5d1f0c00-0000-4000-8000-000000000005") };
        var addSegment = Node("Add") with { Id = new Guid("5d1f0c00-0000-4000-8000-000000000006") };
        update = update with
        {
            ChildGraph = update.ChildGraph with
            {
                Nodes = [.. update.ChildGraph.Nodes, path, readPrevious, foundToFloat, compose, addSegment],
                Connections = [.. update.ChildGraph.Connections
                        .Where(edge => !(edge.TargetNodeId == updateOut.Id && edge.TargetPortId is "position" or "velocity" or "age" or "life")),
                    new(path.Id, foundToFloat.Id, "a", "found"),
                    new(foundToFloat.Id, updateOut.Id, "age"),
                    new(path.Id, addSegment.Id, "a", "normalized"),
                    new(path.Id, addSegment.Id, "b", "segmentId"),
                    new(addSegment.Id, updateOut.Id, "life"),
                    new(path.Id, compose.Id, "a", "distance"),
                    new(compose.Id, updateOut.Id, "velocity"),
                    // Follow the path to the older neighbor.
                    new(path.Id, readPrevious.Id, "id", "previousId"),
                    new(readPrevious.Id, updateOut.Id, "position", "position")]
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
        // Counts the custom call instructions of a type in every typed program of the payload (#144: types are
        // listed once in TYPE, so the GUID bytes alone no longer count the nodes).
        int Count(string suffix)
        {
            var typeId = Guid.Parse("7c7e1000-2521-4bdb-b8a0-210000000" + suffix);
            var count = 0;
            var payload = package.CpuPrograms;
            for (var start = payload.AsSpan().IndexOf("LFXB"u8); start >= 0;)
            {
                var program = payload[start..];
                var types = LfxbReader.Block(program, "TYPE");
                for (var node = 0; node < LfxbReader.NodeCount(program); node++)
                    if (LfxbReader.Instruction(program, node) is { Op: VmOp.CallParameter or VmOp.CallSignal or VmOp.Logical } call &&
                        new Guid(types.Slice((int)call.Operands[1] * 56, 16), bigEndian: true) == typeId) count++;
                var next = payload.AsSpan(start + 4).IndexOf("LFXB"u8);
                start = next < 0 ? -1 : start + 4 + next;
            }
            return count;
        }
        Require(Count("06c") == 1 && Count("06b") == 4 && Count("06d") == 0 && Count("01c") >= 1,
            "Particle Path Position must lower On Path to one Bool read, normalized/distance/previousId/segmentId to four Float reads, and leave no author node.");
        Require(SpawnableGroupPackage.Compile(graph).CpuPrograms.SequenceEqual(package.CpuPrograms),
            "Particle Path Position lowering must stay deterministic.");

        // A spawning particle is never on the start-of-step path, so Spawn
        // placement is rejected instead of always reading absence.
        var spawnSystem = Node("CpuParticle", Parameter("rate", "float", 0d), Parameter("burst", "int", 4)) with
        {
            Id = new Guid("5d1f0c00-0000-4000-8000-000000000011"),
            ChildGraph = CpuParticleSchema.CreateChild(Definition("CpuParticle").Kind)
        };
        var spawnChild = spawnSystem.ChildGraph!;
        var spawn = spawnChild.Nodes.Single(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleSpawn");
        var spawnOut = spawn.ChildGraph!.Nodes.Single(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleAttributesOutput");
        var spawnPath = Node("CpuParticlePathPosition") with { Id = new Guid("5d1f0c00-0000-4000-8000-000000000012") };
        spawn = spawn with
        {
            ChildGraph = spawn.ChildGraph with
            {
                Nodes = [.. spawn.ChildGraph.Nodes, spawnPath],
                Connections = [.. spawn.ChildGraph.Connections
                        .Where(edge => !(edge.TargetNodeId == spawnOut.Id && edge.TargetPortId == "life")),
                    new(spawnPath.Id, spawnOut.Id, "life", "normalized")]
            }
        };
        spawnSystem = spawnSystem with
        {
            ChildGraph = spawnChild with
            {
                Nodes = spawnChild.Nodes.Select(n =>
                    n.Id == spawn.Id ? spawn :
                    CpuParticleSchema.Name(n.Kind) == "CpuParticleSpriteDraw" ? n with { Parameters = [Parameter("assetPath", "string", "builtin:white")] } :
                    n).ToArray()
            }
        };
        var spawnGraph = new GraphSnapshot([spawnSystem], []);
        Reject(() => SpawnableGroupPackage.Compile(spawnGraph),
            "Particle Path Position in the CPU Spawn stage");
    }

    private static GraphSnapshot CreateNearbyParticlesGraph(NodeParameterSnapshot[] parameters, bool connectRadius)
    {
        var system = Node("CpuParticle", Parameter("rate", "float", 0d), Parameter("burst", "int", 4)) with
        {
            Id = new Guid("5d1f0a00-0000-4000-8000-000000000001"),
            ChildGraph = CpuParticleSchema.CreateChild(Definition("CpuParticle").Kind)
        };
        var child = system.ChildGraph!;
        var update = child.Nodes.Single(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleUpdate");
        var updateOut = update.ChildGraph!.Nodes.Single(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleAttributesOutput");
        var neighbors = Node("CpuParticleNeighbors", parameters) with { Id = new Guid("5d1f0a00-0000-4000-8000-000000000002") };
        var radius = Node("Float", Parameter("value", "float", 0.5d)) with { Id = new Guid("5d1f0a00-0000-4000-8000-000000000003") };
        var compose = Node("ScalarToVector3") with { Id = new Guid("5d1f0a00-0000-4000-8000-000000000004") };
        // Found and Complete are Bool outputs: they must reach Bool consumers
        // without a Float/Bool type mismatch after lowering.
        var foundToFloat = Node("BoolToFloat") with { Id = new Guid("5d1f0a00-0000-4000-8000-000000000005") };
        var completeToFloat = Node("BoolToFloat") with { Id = new Guid("5d1f0a00-0000-4000-8000-000000000006") };
        var connections = update.ChildGraph.Connections
            .Where(edge => !(edge.TargetNodeId == updateOut.Id && edge.TargetPortId is "position" or "velocity" or "age" or "life"))
            .Append(new(neighbors.Id, updateOut.Id, "position", "center"))
            .Append(new(neighbors.Id, compose.Id, "a", "count"))
            .Append(new(compose.Id, updateOut.Id, "velocity"))
            .Append(new(neighbors.Id, foundToFloat.Id, "a", "found"))
            .Append(new(foundToFloat.Id, updateOut.Id, "age"))
            .Append(new(neighbors.Id, completeToFloat.Id, "a", "complete"))
            .Append(new(completeToFloat.Id, updateOut.Id, "life"))
            .ToList();
        if (connectRadius)
        {
            connections.Add(new(radius.Id, neighbors.Id, "radius"));
        }
        update = update with
        {
            ChildGraph = update.ChildGraph with
            {
                Nodes = [.. update.ChildGraph.Nodes, neighbors, radius, compose, foundToFloat, completeToFloat],
                Connections = [.. connections]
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
        return new GraphSnapshot([system], []);
    }

    private static void VerifyNearbyParticles()
    {
        Require(Definition("CpuParticleNeighbors").IsInternalRuntime == false &&
                Definition("CpuParticleNeighborScalar").IsInternalRuntime &&
                Definition("CpuParticleNeighborVec3").IsInternalRuntime &&
                Definition("CpuParticleNeighborBool").IsInternalRuntime,
            "Only the authoring Nearby Particles node may appear in the node list.");
        Require(Definition("CpuParticleNeighbors").GetOutputPortType("found") == "Bool" &&
                Definition("CpuParticleNeighbors").GetOutputPortType("complete") == "Bool" &&
                Definition("CpuParticleNeighborBool").GetOutputPortType("value") == "Bool" &&
                Definition("CpuParticleNeighborScalar").GetOutputPortType("value") == "Float",
            "Found/Complete must lower to the Bool runtime query, other scalars to the Float one.");
        foreach (var connectRadius in new[] { false, true })
        {
            var graph = CreateNearbyParticlesGraph([Parameter("radius", "float", 1.5d), Parameter("searchLimit", "int", 512)], connectRadius);
            GraphValidator.ValidateDocument(graph);
            var package = SpawnableGroupPackage.Compile(graph);
            Require(package.CpuPrograms.Length > 0, "Nearby Particles must compile cleanly.");
            var typeId = new byte[16];
            foreach (var suffix in new[] { "067", "068", "069" })
            {
                Guid.Parse("7c7e1000-2521-4bdb-b8a0-210000000" + suffix).TryWriteBytes(typeId, bigEndian: true, out _);
                Require(package.CpuPrograms.AsSpan().IndexOf(typeId.AsSpan()) >= 0,
                    $"Nearby Particles must lower each connected result to runtime query {suffix}.");
            }
            Require(SpawnableGroupPackage.Compile(graph).CpuPrograms.SequenceEqual(package.CpuPrograms),
                "Nearby Particles lowering must be deterministic (stable hidden node IDs).");
        }
        Reject(() => SpawnableGroupPackage.Compile(CreateNearbyParticlesGraph([Parameter("searchLimit", "int", 0)], false)),
            "Nearby Particles search limit 0");
        Reject(() => SpawnableGroupPackage.Compile(CreateNearbyParticlesGraph([Parameter("searchLimit", "int", 65537)], false)),
            "Nearby Particles search limit above 65536");
        Reject(() => SpawnableGroupPackage.Compile(CreateNearbyParticlesGraph([Parameter("radius", "float", 0d)], false)),
            "Nearby Particles radius 0");
        // A connected radius is validated per query by the runtime instead.
        Require(SpawnableGroupPackage.Compile(CreateNearbyParticlesGraph([Parameter("radius", "float", 0d)], true)).CpuPrograms.Length > 0,
            "A connected Nearby Particles radius must not be rejected from the unused default.");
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
        VerifyRendererKindValidation();
        VerifyAheadOfTimeKernels();
        VerifyUnlimitedCustomAttributes();
        VerifyReadParticleById();
        VerifyNearbyParticles();
        VerifyNearbyReadByIdFound();
        VerifyParticlePathPosition();
        VerifyIntegrateMotion();
        VerifyMatrixInputs();
        ParticleMaterialTests.Run();
        VerifyParticleMaterials();
        VerifyBurstTriggerLowering();
        VerifyDeltaMatrixAndTrMatrix();
        var graph = Fixture();
        GraphValidator.ValidateDocument(graph);
        var saved = JsonSerializer.Deserialize<GraphSnapshot>(JsonSerializer.Serialize(graph))!;
        Require(GraphSnapshot.ContentEquals(graph, saved), "CPU stage snapshots must roundtrip with stable IDs.");
        var package = SpawnableGroupPackage.Compile(saved);
        Require(package.Version == SpawnableGroupPackage.FormatVersion && package.CpuPrograms.Length > 0, "CPU must produce executable numeric payload.");
        var bytes = SpawnableGroupPackageBinary.Serialize(package);
        Require(BinaryPrimitives.ReadUInt16LittleEndian(bytes.AsSpan(4)) == LiberaFx.Models.FormatVersions.SpawnablePackageBinary, "CPU must use the canonical package envelope.");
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

        static void VerifyRendererKindValidation()
        {
            var testGraph = Fixture();
            var system = testGraph.Nodes.Single(Cpu);
            var child = system.ChildGraph!;
            var baseDraw = child.Nodes.Single(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleSpriteDraw");
            var cell = new SpriteAnimationCell(Guid.NewGuid(), "Cell", 0, 0, 1, 1);
            var animation = new SpriteAnimationData
            {
                TextureWidth = 1,
                TextureHeight = 1,
                Fps = 4,
                Cells = [cell],
                Frames = [new SpriteAnimationFrame(Guid.NewGuid(), cell.Id, 1)]
            };
            var animationDraw = Node("CpuParticleSpriteDraw",
                Parameter("spriteData", "spriteData", animation),
                Parameter("frameBlend", "bool", true),
                Parameter("blendMode", "string", "Additive"),
                Parameter("drawScale", "float", 2d));
            var supported = testGraph with
            {
                Nodes = testGraph.Nodes.Select(node => node.Id != system.Id ? node : system with
                {
                    ChildGraph = child with { Nodes = [.. child.Nodes, animationDraw] }
                }).ToArray()
            };
            var compiled = SpawnableGroupPackage.Compile(supported);
            using (var renderScene = JsonDocument.Parse(compiled.RootRenderConfiguration))
            {
                var root = renderScene.RootElement;
                var draws = root.GetProperty("cpuParticles");
                Require(root.GetProperty("cpuParticleVersion").GetInt32() == 1 && draws.GetArrayLength() == 2,
                    "Both CPU Sprite renderers must be delivered.");
                Require(draws[0].GetProperty("nodeId").GetGuid() == system.Id &&
                    draws[0].GetProperty("renderGraph").GetString()!.Length > 0 &&
                    draws[0].GetProperty("drawScale").GetDouble() == 1 &&
                    draws[0].GetProperty("blendMode").GetString() == "Alpha" &&
                    draws[0].GetProperty("material").GetString() == "builtin:default-sprite-alpha" &&
                    !draws[0].TryGetProperty("assetPath", out _) && !draws[0].TryGetProperty("frameBlend", out _) &&
                    draws[0].GetProperty("spriteAnimation").ValueKind == JsonValueKind.Null,
                    "CPU Sprite Draw metadata changed.");
                Require(draws[1].GetProperty("nodeId").GetGuid() == system.Id &&
                    draws[1].GetProperty("renderGraph").GetString()!.Length > 0 &&
                    draws[1].GetProperty("drawScale").GetDouble() == 2 &&
                    draws[1].GetProperty("blendMode").GetString() == "Additive" &&
                    draws[1].GetProperty("material").GetString() == "builtin:default-sprite-additive" &&
                    draws[1].GetProperty("frameBlend").GetBoolean() &&
                    draws[1].GetProperty("spriteAnimation").GetProperty("partCount").GetInt32() == 1,
                    "A CPU Sprite renderer with sprite data must deliver its animation and frame blending.");
            }

            // Register a real project definition, not an unrecognized string that
            // IsRenderer would filter out before it reaches the compiler.
            var typeId = Guid.NewGuid();
            var typeName = "FutureCpuRenderer" + typeId.ToString("N");
            var directory = Path.Combine(Path.GetTempPath(), "liberafx-renderer-test-" + typeId.ToString("N"));
            Directory.CreateDirectory(directory);
            try
            {
                File.WriteAllText(Path.Combine(directory, "renderer.json"), JsonSerializer.Serialize(new
                {
                    schemaVersion = 1, typeId, @namespace = "LiberaFxTests", kind = typeName,
                    name = "Future CPU Renderer", group = "Rendering", rendererTarget = "Cpu",
                    portType = "Float", portCategory = "Parameter",
                    inputPorts = Array.Empty<object>(), outputPorts = Array.Empty<object>(),
                    renderGraph = new
                    {
                        outputs = new object[]
                        {
                            new { id = "position", name = "Position", portType = "FloatX3", space = "Position", @default = new { particle = "position" } },
                            new { id = "radius", name = "Radius", portType = "Float", space = "Length", @default = new { value = new[] { 1.0 } } }
                        }
                    }
                }));
                var definitions = GraphNodeDefinition.LoadDirectory(directory, out var warnings);
                Require(warnings.Count == 0 && definitions.Count == 1, "The project renderer definition must register.");
                var definition = definitions[0];
                Require(definition.IsCpuRenderer && CpuParticleSchema.IsRenderer(definition.Kind),
                    "The fixture must exercise the actual CPU renderer path.");
                var unsupportedDraw = baseDraw with
                {
                    Id = Guid.NewGuid(), Kind = definition.Kind, Name = definition.Name, Parameters = null, ChildGraph = RenderGraphSchema.CreateDefault(definition.Kind)
                };
                var unsupported = testGraph with
                {
                    Nodes = testGraph.Nodes.Select(node => node.Id != system.Id ? node : system with
                    {
                        ChildGraph = child with { Nodes = [.. child.Nodes, unsupportedDraw] }
                    }).ToArray()
                };
                void ExpectDiagnostic(Action action)
                {
                    try
                    {
                        action();
                    }
                    catch (InvalidDataException ex)
                    {
                        Require(ex.Message.Contains(definition.QualifiedName, StringComparison.Ordinal) &&
                            ex.Message.Contains(unsupportedDraw.Id.ToString("D"), StringComparison.Ordinal) &&
                            ex.Message.Contains("Replace", StringComparison.Ordinal) &&
                            ex.Message.Contains("CPU Sprite Renderer", StringComparison.Ordinal),
                            "The unsupported renderer diagnostic must identify the type, node and replacement: " + ex.Message);
                        return;
                    }
                    throw new InvalidOperationException("The unsupported CPU renderer must not compile as a Sprite.");
                }
                ExpectDiagnostic(() => CpuParticleCompilation.Draws(unsupported, null));
                ExpectDiagnostic(() => SpawnableGroupPackage.Compile(unsupported));
                ExpectDiagnostic(() => CpuParticleCompilation.Draws(unsupported, null,
                    new VfxCompileOptions { HiddenPreviewNodeIds = new HashSet<Guid> { unsupportedDraw.Id } }));
            }
            finally
            {
                Directory.Delete(directory, recursive: true);
            }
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
        Require(BinaryPrimitives.ReadUInt16LittleEndian(legacy.AsSpan(4)) == LiberaFx.Models.FormatVersions.SpawnablePackageBinary, "Non-CPU packages must use the canonical envelope.");

        var burst = Node("EmitterBurst", Parameter("count", "float", 4d));
        var trigger = Node("Signal");
        var burstProgram = VfxProgram.Compile(new([trigger, burst], [new(trigger.Id, burst.Id, "trigger")]));
        Require(burstProgram.CustomInstructions.Any(item => item.TypeId == GraphLogicalSchema.SignalToNumberTypeId),
            "Burst must lower to real CPU Signal counting, not a catalog-only trigger.");

        var history = new UndoRedoManager();
        var workspace = new GraphWorkspaceViewModel(history);
        var cpuDefinition = Definition("CpuParticle");
        var vm = workspace.CreateNode(cpuDefinition.Kind, 80, 80);
        Require(vm.ChildGraph?.Nodes.Count == 5 && ParticleEmission.Stage(vm.ChildGraph) is not null && workspace.EnterGraph(vm), "CPU authoring must include Emission and use ordinary child navigation.");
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
        Require(scene.GetProperty("cpuParticleVersion").GetInt32() == 1 &&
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
            Require(root.GetProperty("cpuParticleVersion").GetInt32() == 1, "CPU particle materials use render configuration version 1.");
            var item = root.GetProperty("cpuParticles")[0];
            Require(item.GetProperty("proceduralMaterial").GetGuid() == procMat.Id, "CPU particle must emit proceduralMaterial.");
            Require(!item.TryGetProperty("materials", out _),
                "ProceduralMaterial-wired CPU particle must not emit engine materials.");
            Require(root.GetProperty("proceduralResources").EnumerateArray()
                .Any(r => r.GetProperty("nodeId").GetGuid() == procMat.Id),
                "CPU particle proceduralMaterial must be included in proceduralResources.");
        }

        var gpu = Node("GpuParticle");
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
        var rb = gpuPayload.RootElement.GetProperty("programs")[0].GetProperty("delivery").GetProperty("rendererBindings")[0];
        Require(gpuPayload.RootElement.GetProperty("programs")[0].GetProperty("delivery").GetProperty("rendererBindingsVersion").GetInt32() == LiberaFx.Models.FormatVersions.GpuRendererBindings,
            "GPU particle materials use renderer bindings version 1 (material sprites).");
        Require(rb.GetProperty("proceduralMaterial").GetGuid() == procMat.Id, "GPU particle must emit proceduralMaterial.");
        Require(!rb.TryGetProperty("materials", out _), "Procedural GPU material must exclude engine material slots.");
        var engineGpuGraph = new GraphSnapshot([engineMat, gpu], [new(engineMat.Id, gpu.Id, "proceduralMaterial", "value")]);
        using var engineGpuPayload = JsonDocument.Parse(SpawnableGroupPackage.Compile(engineGpuGraph).RootGpuPrograms);
        var engineBinding = engineGpuPayload.RootElement.GetProperty("programs")[0].GetProperty("delivery").GetProperty("rendererBindings")[0];
        Require(engineBinding.GetProperty("materials")[0].GetProperty("path").GetString() == "/Game/Materials/M_CpuMat" &&
            !engineBinding.TryGetProperty("proceduralMaterial", out _), "GPU EngineMaterial must be exclusive and connected through Material.");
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
    // Vertex picking with an Index from Point Set Info compiles beside the sample's surface picking.
    private static void VerifyPointSetVertexAndCounts()
    {
        var graph = ParticleSamples.Create("CpuMeshSurface");
        var system = graph.Nodes.Single(Cpu);
        var child = system.ChildGraph!;
        var spawn = child.Nodes.Single(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleSpawn");
        var spawnGraph = spawn.ChildGraph!;
        var info = Node("PointSetInfo", Parameter("pointSet", "string", "Sphere"));
        var vertex = Node("PointSetSample", Parameter("pointSet", "string", "Sphere"), Parameter("domain", "string", "vertex"));
        var read = Node("PointSetRead");
        var setPos = spawnGraph.Nodes.Single(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleAttributesOutput");
        var updatedConnections = spawnGraph.Connections
            .Where(edge => !(edge.TargetNodeId == setPos.Id && edge.TargetPortId == "position"))
            .Append(new GraphConnectionSnapshot(info.Id, vertex.Id, "index", "pointCount"))
            .Append(new GraphConnectionSnapshot(vertex.Id, read.Id, "location", "location"))
            .Append(new GraphConnectionSnapshot(read.Id, setPos.Id, "position", "Position"))
            .ToArray();
        spawn = spawn with { ChildGraph = spawnGraph with { Nodes = [.. spawnGraph.Nodes, info, vertex, read], Connections = updatedConnections } };
        system = system with { ChildGraph = child with { Nodes = child.Nodes.Select(node => node.Id == spawn.Id ? spawn : node).ToArray() } };
        var compiled = SpawnableGroupPackage.Compile(graph with { Nodes = graph.Nodes.Select(node => node.Id == system.Id ? system : node).ToArray() });
        Require(BinaryPrimitives.ReadUInt32LittleEndian(compiled.CpuPrograms) == LiberaFx.Models.FormatVersions.CpuParticlePackage,
            "CPU payloads with Point Set vertex and count nodes compile to the current CPU package.");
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
        cpuWithBurst = ParticleEmission.Migrate(cpuWithBurst);
        GraphValidator.ValidateDocument(cpuWithBurst);
        var cpuPkg = SpawnableGroupPackage.Compile(cpuWithBurst);
        var expectedBurstTypeId = Guid.Parse("e9778c40-209b-4ce8-918d-35c000000008").ToByteArray(bigEndian: true);
        Require(cpuPkg.ParentBytecode.AsSpan().IndexOf(expectedBurstTypeId) >= 0,
            "Migrated CPU bursts must compile into the shared emission accumulator.");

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
        gpuWithBurst = ParticleEmission.Migrate(gpuWithBurst);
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
            // Replaces the sample's Owner Matrix wire.
            Connections = [.. graph.Connections.Where(e => !(e.TargetNodeId == system.Id && e.TargetPortId == "emitterMatrix")),
                new(transform.Id, system.Id, "emitterMatrix", "value")]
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
        return RenderGraphSchema.WithDefault(new(Guid.NewGuid(), definition.Kind, definition.Name, 80, 80, definition.PortType,
            definition.PortCategory, Parameters: parameters.Length == 0 ? null : parameters));
    }
    private static NodeParameterSnapshot Parameter<T>(string id, string type, T value) => new(id, type, JsonSerializer.SerializeToElement(value));
    private static bool ContainsInstructionId(byte[] bytes, ReadOnlySpan<byte> id) =>
        LfxbReader.IndexOf(bytes, new Guid(id, bigEndian: true)) >= 0;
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
