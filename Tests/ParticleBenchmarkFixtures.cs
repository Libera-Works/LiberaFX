using System.Text.Json;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Samples;
using LiberaFx.Services.Compilation;

internal static class ParticleBenchmarkFixtures
{
    public static void Write(string directory)
    {
        if (!Path.IsPathFullyQualified(directory) || Directory.Exists(directory))
            throw new ArgumentException("Use an absolute new isolated benchmark fixture directory.");
        Directory.CreateDirectory(directory);
        var meshGraph = ParticleSamples.Create("CpuMeshSurface");
        File.WriteAllBytes(Path.Combine(directory, "CpuMesh-static.lfxp"),
            SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(meshGraph)));
        var animatedMesh = meshGraph with { Nodes = meshGraph.Nodes.Select(node =>
        {
            if (ProceduralResourceSchema.Name(node.Kind) == "ProceduralModel")
            {
                var recipe = new ProceduralRecipe { Shape = 11, Size = [2, 2, 2], SegmentsU = 24, SegmentsV = 12,
                    Modifiers = [new() { Kind = 3, Values = [.4f, 2f, 0f, 1f, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0] }] };
                return node with { Parameters = [new("proceduralState", "proceduralState",
                    JsonSerializer.SerializeToElement(ProceduralResourceSchema.Encode(recipe)))] };
            }
            if (CpuParticleSchema.IsContainer(node.Kind))
            {
                var parameters = node.Parameters?.Where(p => p.Id is not "rate" and not "burst").ToList() ?? [];
                parameters.Add(new("rate", "float", JsonSerializer.SerializeToElement(80d)));
                parameters.Add(new("burst", "int", JsonSerializer.SerializeToElement(16)));
                return node with { Parameters = parameters.ToArray() };
            }
            return node;
        }).ToArray() };
        File.WriteAllBytes(Path.Combine(directory, "CpuMesh-animated.lfxp"),
            SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(animatedMesh)));
        var referenceOptions = new VfxCompileOptions { OptimizeCpuParticleKernels = false };
        foreach (var count in new[] { 100, 512, 1000, 10000 })
        {
            var graph = LiberaFx.Tests.CpuParticleCompilationTests.CreateFusableLifetimeFadeGraph();
            GraphNodeSnapshot Transform(GraphNodeSnapshot node)
            {
                var parameters = node.Parameters?.ToList() ?? [];
                void Set<T>(string id, string type, T value)
                {
                    parameters.RemoveAll(parameter => parameter.Id == id);
                    parameters.Add(new(id, type, JsonSerializer.SerializeToElement(value)));
                }
                if (CpuParticleSchema.IsContainer(node.Kind))
                { Set("capacity", "int", count); Set("burst", "int", count); Set("rate", "float", 0d); }
                if (CpuParticleSchema.Name(node.Kind) == "Float" && node.Name == "Particle lifetime") Set("value", "float", 10000d);
                return node with { Parameters = parameters.ToArray(), ChildGraph = node.ChildGraph is not { } child ? null :
                    child with { Nodes = child.Nodes.Select(Transform).ToArray() } };
            }
            graph = graph with { Nodes = graph.Nodes.Select(Transform).ToArray() };
            var fountainPackage = SpawnableGroupPackage.Compile(graph, options: referenceOptions);
            File.WriteAllBytes(Path.Combine(directory, "CpuFountain-" + count + ".lfxp"), SpawnableGroupPackageBinary.Serialize(fountainPackage));
            // #251: the compiled cost weight, for liberafx_thread_provider_tests (thread-provider.md §6b).
            File.WriteAllText(Path.Combine(directory, "CpuFountain-" + count + ".weight"), fountainPackage.CostWeight.ToString());
            File.WriteAllBytes(Path.Combine(directory, "CpuFountain-aot-" + count + ".lfxp"),
                SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph)));
            if (count is 1000 or 10000)
                File.WriteAllBytes(Path.Combine(directory, "CpuMatrix-" + count + ".lfxp"),
                    SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(MatrixVariant(graph), options: referenceOptions)));
            // The same Fountain with the signal command Particle Move instead of Integrate Motion feeding the
            // attribute card: the 2026-11 benchmark graph shape (regression analysis, #144 stage 0).
            if (count is 1000 or 10000)
                File.WriteAllBytes(Path.Combine(directory, "CpuFountain-move-" + count + ".lfxp"),
                    SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(MoveVariant(graph), options: referenceOptions)));
            var systemId = new byte[16];
            graph.Nodes.Single(node => CpuParticleSchema.IsContainer(node.Kind)).Id.TryWriteBytes(systemId, true, out _);
            File.WriteAllBytes(Path.Combine(directory, "CpuFountain-" + count + ".id"), systemId);
            if (count == 1000)
            {
                GraphNodeSnapshot Port(string kind, string name, int? valueType = null)
                {
                    var definition = GraphNodeDefinition.All.Single(item => item.TypeName == kind);
                    var parameters = new List<NodeParameterSnapshot>();
                    if (definition.Parameters.Any(item => item.Id == "name")) parameters.Add(new("name", "string", JsonSerializer.SerializeToElement(name)));
                    if (valueType is { } type) parameters.Add(new("valueType", definition.Parameters.Single(item => item.Id == "valueType").Type,
                        JsonSerializer.SerializeToElement(type)));
                    return new(Guid.NewGuid(), definition.Kind, name, 0, 0, definition.PortType, definition.PortCategory,
                        Parameters: parameters.Count == 0 ? null : parameters.ToArray());
                }
                var input = Port("InputProperty", "position", 2);
                var output = Port("OutputProperty", "echo", 2);
                var trigger = Port("InputSignal", "trigger");
                var done = Port("OutputSignal", "done");
                var owner = Port("OwnerMatrix", "owner");
                var withGameIo = graph with { Nodes = [.. graph.Nodes, input, output, trigger, done, owner],
                    Connections = [.. graph.Connections, new(input.Id, output.Id, "value", "value"), new(trigger.Id, done.Id, "signal", "then")] };
                File.WriteAllBytes(Path.Combine(directory, "CpuPool-gameio.lfxp"),
                    SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(withGameIo)));

                GraphNodeSnapshot ShortLived(GraphNodeSnapshot node)
                {
                    var parameters = node.Parameters?.ToList() ?? [];
                    void Set<T>(string id, string type, T value)
                    {
                        parameters.RemoveAll(parameter => parameter.Id == id);
                        parameters.Add(new(id, type, JsonSerializer.SerializeToElement(value)));
                    }
                    if (CpuParticleSchema.IsContainer(node.Kind)) { Set("burst", "int", 61); Set("rate", "float", 97d); }
                    if (CpuParticleSchema.Name(node.Kind) == "Float" && node.Name == "Particle lifetime") Set("value", "float", .75);
                    return node with { Parameters = parameters.ToArray(), ChildGraph = node.ChildGraph is not { } child ? null :
                        child with { Nodes = child.Nodes.Select(ShortLived).ToArray() } };
                }
                var shortLived = graph with { Nodes = graph.Nodes.Select(ShortLived).ToArray() };
                File.WriteAllBytes(Path.Combine(directory, "CpuFountain-retirement.lfxp"),
                    SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(shortLived, options: referenceOptions)));
                File.WriteAllBytes(Path.Combine(directory, "CpuFountain-aot-retirement.lfxp"),
                    SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(shortLived)));
                File.WriteAllBytes(Path.Combine(directory, "CpuBatch-math.lfxp"),
                    SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(MathVariant(graph), options: referenceOptions)));
                File.WriteAllBytes(Path.Combine(directory, "CpuBatch-divide-zero.lfxp"),
                    SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(MathVariant(graph, divideByZero: true), options: referenceOptions)));
                File.WriteAllBytes(Path.Combine(directory, "CpuBatch-error-order.lfxp"),
                    SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(MathVariant(graph, mixedError: true), options: referenceOptions)));
                // #270 D: the first error falls on particle 40, inside a chunk but past its first 32-particle block.
                File.WriteAllBytes(Path.Combine(directory, "CpuBatch-late-error.lfxp"),
                    SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(MathVariant(graph, lateError: true), options: referenceOptions)));
                foreach (var mode in new[] { "divide", "mixed", "zero-life", "unsupported", "neighbor" })
                    File.WriteAllBytes(Path.Combine(directory, "CpuBirth-" + mode + ".lfxp"),
                        SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(BirthVariant(graph, mode), options: referenceOptions)));
            }
        }
        // The shipped CpuFountain sample (the engine comparison packages): the batch ctest compares it too (#144 stage 4).
        EngineComparisonFixtures.Write(Path.Combine(directory, "comparison"));
        WriteEmitPatterns(directory);
    }

    // #257 (docs/site/emit-without-new-effects.md): the two launcher samples for liberafx_emit_patterns_fixture_tests and
    // the engines' emit-pattern timings. ElementHits.ids = the Fire hit group, then its sparks system (16 bytes each,
    // big-endian GUIDs); BulletHell.id = its Bullets system.
    private static void WriteEmitPatterns(string directory)
    {
        static byte[] Id(Guid id) { var bytes = new byte[16]; id.TryWriteBytes(bytes, true, out _); return bytes; }
        var hits = ParticleSamples.Create(ParticleSamples.ElementHitsName);
        File.WriteAllBytes(Path.Combine(directory, "ElementHits.lfxp"),
            SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(hits)));
        var fire = hits.Nodes.Single(node => node.Kind == GraphNodeKind.SpawnableGroup && node.Name == "Fire hit");
        var sparks = fire.ChildGraph!.Nodes.Single(node => CpuParticleSchema.IsContainer(node.Kind));
        File.WriteAllBytes(Path.Combine(directory, "ElementHits.ids"), [.. Id(fire.Id), .. Id(sparks.Id)]);
        var bullets = ParticleSamples.Create(ParticleSamples.BulletHellName);
        File.WriteAllBytes(Path.Combine(directory, "BulletHell.lfxp"),
            SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(bullets)));
        File.WriteAllBytes(Path.Combine(directory, "BulletHell.id"),
            Id(bullets.Nodes.Single(node => CpuParticleSchema.IsContainer(node.Kind)).Id));
    }

    private static GraphSnapshot BirthVariant(GraphSnapshot graph, string mode)
    {
        var system = graph.Nodes.Single(node => CpuParticleSchema.IsContainer(node.Kind));
        GraphNodeSnapshot TransformStage(GraphNodeSnapshot stage)
        {
            var stageName = CpuParticleSchema.Name(stage.Kind);
            if (stageName is not ("CpuParticleSpawn" or "CpuParticleUpdate")) return stage;
            var spawn = stageName == "CpuParticleSpawn";
            var nodes = stage.ChildGraph!.Nodes.ToList();
            var edges = stage.ChildGraph.Connections.ToList();
            GraphNodeSnapshot Add(string kind, params (string Id, string Type, object Value)[] parameters)
            {
                var definition = GraphNodeDefinition.All.Single(item => item.TypeName == kind);
                var node = new GraphNodeSnapshot(Guid.NewGuid(), definition.Kind, definition.Name, 0, 0,
                    definition.PortType, definition.PortCategory, Parameters: parameters.Select(parameter =>
                        new NodeParameterSnapshot(parameter.Id, parameter.Type, JsonSerializer.SerializeToElement(parameter.Value))).ToArray());
                nodes.Add(node); return node;
            }
            void Wire(GraphNodeSnapshot source, GraphNodeSnapshot target, string input) => edges.Add(new(source.Id, target.Id, input,
                GraphNodeDefinition.All.Single(item => item.Kind == source.Kind).OutputPorts?.FirstOrDefault()?.Id));
            if (spawn && mode is "divide" or "mixed")
            {
                var id = Add("CpuParticleId");
                var denominator = Add("Subtract", ("b", "float", 2d)); Wire(id, denominator, "a");
                var division = Add("Divide", ("a", "float", 1d)); Wire(denominator, division, "b");
            }
            if (!spawn && mode == "mixed")
            {
                var command = Add("CpuParticleSetLife", ("value", "float", -1d));
                var previous = nodes.Single(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleAttributesOutput");
                edges.Add(new(previous.Id, command.Id, "signal", "then"));
            }
            if (mode == "zero-life")
            {
                if (spawn)
                    nodes = nodes.Select(node => !(CpuParticleSchema.Name(node.Kind) == "Float" && node.Name == "Particle lifetime") ? node : node with
                    { Parameters = [new("value", "float", JsonSerializer.SerializeToElement(0d))] }).ToList();
                else Add("Divide", ("a", "float", 1d), ("b", "float", 0d));
            }
            // A Logical node (Compare) keeps Spawn on the interpreter while Update stays batched.
            if (spawn && mode == "unsupported")
            {
                var id = Add("CpuParticleId");
                var compare = Add("Compare"); Wire(id, compare, "a"); Wire(id, compare, "b");
            }
            // #151 part 2: Nearby Particles runs on the batch path (one thread: its index builds lazily).
            if (spawn && mode == "neighbor") Add("CpuParticleNeighborScalar", ("radius", "float", .5));
            return stage with { ChildGraph = stage.ChildGraph with { Nodes = nodes.ToArray(), Connections = edges.ToArray() } };
        }
        system = system with { ChildGraph = system.ChildGraph! with
            { Nodes = system.ChildGraph.Nodes.Select(TransformStage).ToArray() } };
        return graph with { Nodes = graph.Nodes.Select(node => node.Id == system.Id ? system : node).ToArray() };
    }

    // Matrix-heavy Update for #144 baselines: per particle it builds a TRS matrix, multiplies it with a
    // constant parent, inverts the product, round-trips the position through both and decomposes the product.
    private static GraphSnapshot MatrixVariant(GraphSnapshot graph)
    {
        var system = graph.Nodes.Single(node => CpuParticleSchema.IsContainer(node.Kind));
        var update = system.ChildGraph!.Nodes.Single(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleUpdate");
        var nodes = update.ChildGraph!.Nodes.ToList();
        var edges = update.ChildGraph.Connections.ToList();
        GraphNodeSnapshot Add(string kind, params (string Id, string Type, object Value)[] parameters)
        {
            var definition = GraphNodeDefinition.All.Single(item => item.TypeName == kind);
            var node = new GraphNodeSnapshot(Guid.NewGuid(), definition.Kind, definition.Name, 0, 0,
                definition.PortType, definition.PortCategory, Parameters: parameters.Select(parameter =>
                    new NodeParameterSnapshot(parameter.Id, parameter.Type, JsonSerializer.SerializeToElement(parameter.Value))).ToArray());
            nodes.Add(node); return node;
        }
        // Nodes without declared output ports (vector math) take a null source port.
        void Wire(GraphNodeSnapshot source, string output, GraphNodeSnapshot target, string input) => edges.Add(new(source.Id, target.Id, input,
            GraphNodeDefinition.All.Single(item => item.Kind == source.Kind).OutputPorts is { Count: > 0 } ? output : null));
        var position = Add("CpuParticlePosition");
        var velocity = Add("CpuParticleVelocity");
        var parent = Add("MatrixCompose", ("row0", "vector4", new double[] { 0, -1, 0, .5 }),
            ("row1", "vector4", new double[] { 1, 0, 0, -.25 }), ("row2", "vector4", new double[] { 0, 0, 1, 2 }),
            ("row3", "vector4", new double[] { 0, 0, 0, 1 }));
        var local = Add("Transform", ("scale", "vector3", new double[] { 1, 1, 1 }));
        Wire(position, "value", local, "position"); Wire(velocity, "value", local, "rotation");
        var product = Add("MatrixMultiply"); Wire(parent, "value", product, "parent"); Wire(local, "value", product, "local");
        var inverse = Add("MatrixInverse"); Wire(product, "value", inverse, "matrix");
        var toLocal = Add("TransformPoint"); Wire(inverse, "value", toLocal, "matrix"); Wire(position, "value", toLocal, "point");
        var back = Add("TransformPoint"); Wire(product, "value", back, "matrix"); Wire(toLocal, "value", back, "point");
        var decompose = Add("DecomposeTransform"); Wire(product, "value", decompose, "matrix");
        var scaled = Add("MultiplyVector3"); Wire(velocity, "value", scaled, "a"); Wire(decompose, "scale", scaled, "b");
        var previous = nodes.Single(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleAttributesOutput");
        foreach (var (kind, value) in new[] { ("CpuParticleSetPosition", back), ("CpuParticleSetVelocity", scaled) })
        {
            var command = Add(kind);
            Wire(value, "value", command, "value");
            edges.Add(new(previous.Id, command.Id, "signal", "then")); previous = command;
        }
        update = update with { ChildGraph = update.ChildGraph with { Nodes = nodes.ToArray(), Connections = edges.ToArray() } };
        system = system with { ChildGraph = system.ChildGraph with
            { Nodes = system.ChildGraph.Nodes.Select(node => node.Id == update.Id ? update : node).ToArray() } };
        return graph with { Nodes = graph.Nodes.Select(node => node.Id == system.Id ? system : node).ToArray() };
    }

    private static GraphSnapshot MoveVariant(GraphSnapshot graph)
    {
        var system = graph.Nodes.Single(node => CpuParticleSchema.IsContainer(node.Kind));
        var update = system.ChildGraph!.Nodes.Single(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleUpdate");
        var child = update.ChildGraph!;
        var motion = child.Nodes.Single(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleIntegrateMotion");
        var tick = child.Nodes.Single(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleStageEvent");
        var output = child.Nodes.Single(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleAttributesOutput");
        var definition = GraphNodeDefinition.All.Single(item => item.TypeName == "CpuParticleMove");
        var acceleration = motion.Parameters!.Single(parameter => parameter.Id == "acceleration");
        var move = new GraphNodeSnapshot(Guid.NewGuid(), definition.Kind, "Velocity + gravity", 0, 0, definition.PortType,
            definition.PortCategory, Parameters: [acceleration]);
        var nodes = child.Nodes.Where(node => node.Id != motion.Id).Append(move).ToArray();
        var edges = child.Connections.Where(edge => edge.SourceNodeId != motion.Id && edge.TargetNodeId != motion.Id &&
                !(edge.SourceNodeId == tick.Id && edge.TargetNodeId == output.Id))
            .Concat([new GraphConnectionSnapshot(tick.Id, move.Id, "signal", "then"), new GraphConnectionSnapshot(move.Id, output.Id, "signal", "then")])
            .ToArray();
        update = update with { ChildGraph = child with { Nodes = nodes, Connections = edges } };
        system = system with { ChildGraph = system.ChildGraph with
            { Nodes = system.ChildGraph.Nodes.Select(node => node.Id == update.Id ? update : node).ToArray() } };
        return graph with { Nodes = graph.Nodes.Select(node => node.Id == system.Id ? system : node).ToArray() };
    }

    private static GraphSnapshot MathVariant(GraphSnapshot graph, bool divideByZero = false, bool mixedError = false,
        bool lateError = false)
    {
        var system = graph.Nodes.Single(node => CpuParticleSchema.IsContainer(node.Kind));
        var update = system.ChildGraph!.Nodes.Single(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleUpdate");
        var nodes = update.ChildGraph!.Nodes.ToList();
        var edges = update.ChildGraph.Connections.ToList();
        GraphNodeSnapshot Add(string kind, params (string Id, string Type, object Value)[] parameters)
        {
            var definition = GraphNodeDefinition.All.Single(item => item.TypeName == kind);
            var node = new GraphNodeSnapshot(Guid.NewGuid(), definition.Kind, definition.Name, 0, 0,
                definition.PortType, definition.PortCategory, Parameters: parameters.Select(parameter =>
                    new NodeParameterSnapshot(parameter.Id, parameter.Type, JsonSerializer.SerializeToElement(parameter.Value))).ToArray());
            nodes.Add(node); return node;
        }
        void Wire(GraphNodeSnapshot source, GraphNodeSnapshot target, string input) => edges.Add(new(source.Id, target.Id, input,
            GraphNodeDefinition.All.Single(item => item.Kind == source.Kind).OutputPorts?.FirstOrDefault()?.Id));
        var attrsIn = nodes.First(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleAttributesInput");
        var position = Add("CpuParticlePosition");
        var velocity = Add("CpuParticleVelocity");
        var size = Add("CpuParticleSize");
        var color = Add("CpuParticleColor");
        // Reuse the very same output in two expressions: separate attribute
        // nodes would not exercise the optimizer's shared-register boundary.
        var offset = Add("FloatX3", ("value", "vector3", new double[] { .25, -.1, .4 }));
        var moved = Add("AddVector3"); Wire(position, moved, "a"); Wire(offset, moved, "b");
        var accelerated = Add("MultiplyVector3", ("b", "vector3", new double[] { .99, 1.01, .98 })); Wire(velocity, accelerated, "a");
        var resized = Add("MultiplyVector2", ("b", "vector2", new double[] { .999, 1.001 })); Wire(size, resized, "a");
        var shortened = Add("Subtract", ("b", "float", .001)); edges.Add(new(attrsIn.Id, shortened.Id, "a", "life"));
        if (divideByZero)
        {
            var denominator = Add("Subtract", ("b", "float", .25));
            edges.Add(new(attrsIn.Id, denominator.Id, "a", "age"));
            var division = Add("Divide", ("a", "float", 1d)); Wire(denominator, division, "b");
        }
        if (mixedError)
        {
            var id = Add("CpuParticleId");
            var offsetId = Add("Add", ("b", "float", 999d)); Wire(id, offsetId, "a");
            var ageFactor = Add("Multiply", ("b", "float", 4004d)); edges.Add(new(attrsIn.Id, ageFactor.Id, "a", "age"));
            var denominator = Add("Subtract"); Wire(offsetId, denominator, "a"); Wire(ageFactor, denominator, "b");
            var division = Add("Divide", ("a", "float", 1d)); Wire(denominator, division, "b");
            var initialLife = Add("Add", ("b", "float", 1d)); Wire(id, initialLife, "a");
            var lifeLoss = Add("Multiply", ("b", "float", 10d)); edges.Add(new(attrsIn.Id, lifeLoss.Id, "a", "age"));
            shortened = Add("Subtract"); Wire(initialLife, shortened, "a"); Wire(lifeLoss, shortened, "b");
        }
        if (lateError)
        {
            // 1 / (4 age - 8 - |id - 40|): particle 40 divides by zero first (age 2); the others later.
            var id = Add("CpuParticleId");
            var fromForty = Add("Subtract", ("b", "float", 40d)); Wire(id, fromForty, "a");
            var distance = Add("Abs"); Wire(fromForty, distance, "a");
            var ageTimesFour = Add("Multiply", ("b", "float", 4d)); edges.Add(new(attrsIn.Id, ageTimesFour.Id, "a", "age"));
            var shifted = Add("Subtract", ("b", "float", 8d)); Wire(ageTimesFour, shifted, "a");
            var denominator = Add("Subtract"); Wire(shifted, denominator, "a"); Wire(distance, denominator, "b");
            var division = Add("Divide", ("a", "float", 1d)); Wire(denominator, division, "b");
            var lifeLoss = Add("Multiply", ("b", "float", 0d)); Wire(division, lifeLoss, "a");
            var kept = Add("Add"); Wire(shortened, kept, "a"); Wire(lifeLoss, kept, "b");
            shortened = kept;
        }
        var previous = nodes.Single(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleAttributesOutput");
        foreach (var (kind, value) in new[] { ("CpuParticleSetPosition", moved), ("CpuParticleSetVelocity", accelerated),
                     ("CpuParticleSetSize", resized), ("CpuParticleSetLife", shortened), ("CpuParticleSetColor", color) })
        {
            var command = Add(kind);
            Wire(value, command, "value");
            edges.Add(new(previous.Id, command.Id, "signal", "then")); previous = command;
        }
        update = update with { ChildGraph = update.ChildGraph with { Nodes = nodes.ToArray(), Connections = edges.ToArray() } };
        system = system with { ChildGraph = system.ChildGraph with
            { Nodes = system.ChildGraph.Nodes.Select(node => node.Id == update.Id ? update : node).ToArray() } };
        return graph with { Nodes = graph.Nodes.Select(node => node.Id == system.Id ? system : node).ToArray() };
    }
}
