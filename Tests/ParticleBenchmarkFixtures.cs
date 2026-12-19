using System.Text.Json;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Samples;
using LiberaFx.Converter.Cpu;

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
            if (count == 10000)
                File.WriteAllBytes(Path.Combine(directory, "CpuBranch-" + count + ".lfxp"),
                    SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(BranchVariant(graph), options: referenceOptions)));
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
                // #151: Compare nodes whose Signals run for some particles of a block. The late error keeps long-lived ones.
                foreach (var mode in new[] { "signals", "move", "late-error" })
                    File.WriteAllBytes(Path.Combine(directory, "CpuCompare-" + mode + ".lfxp"),
                        SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(
                            CompareVariant(mode == "late-error" ? graph : shortLived, mode), options: referenceOptions)));
                // #270: steps every particle shares: constants, the effect's time and the host's quality tier.
                File.WriteAllBytes(Path.Combine(directory, "CpuBatch-shared.lfxp"),
                    SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(SharedVariant(shortLived), options: referenceOptions)));
                // #151: Enum Selects and the branches they choose, in both stages.
                File.WriteAllBytes(Path.Combine(directory, "CpuBranch-signals.lfxp"),
                    SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(BranchVariant(shortLived), options: referenceOptions)));
                // ... and with Emit Event, read by a second system's Event Points; the Constraint Solver's settings.
                foreach (var name in new[] { "CpuCollideRain", "CpuEventRainSplash", "CpuConstraintCloth" })
                    File.WriteAllBytes(Path.Combine(directory, name + ".lfxp"),
                        SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(ParticleSamples.Create(name))));
                // 12,000 drops from one height hit the ground in the same step: more events than a system keeps.
                var dense = ParticleSamples.Create("CpuEventRainSplash");
                GraphNodeSnapshot Dense(GraphNodeSnapshot node, bool source)
                {
                    var parameters = node.Parameters?.ToList() ?? [];
                    void Set<T>(string id, string type, T value)
                    {
                        parameters.RemoveAll(parameter => parameter.Id == id);
                        parameters.Add(new(id, type, JsonSerializer.SerializeToElement(value)));
                    }
                    var container = CpuParticleSchema.IsContainer(node.Kind);
                    if (container) source = node.Name != "Splash";
                    if (container && source) Set("capacity", "int", 12000);
                    if (CpuParticleSchema.Name(node.Kind) == "CpuParticleEmitterBox") Set("extent", "vector3", new double[] { 3, 0, 3 });
                    if (parameters.Any(parameter => parameter.Id == "events")) Set("events", "string", "all");
                    if (source && node.Kind.Value == "ParticleEmission")
                        return node with { ChildGraph = ParticleEmission.Create(Guid.NewGuid(), 60, 12000).ChildGraph };
                    return node with { Parameters = parameters.ToArray(), ChildGraph = node.ChildGraph is not { } child ? null :
                        child with { Nodes = child.Nodes.Select(item => Dense(item, source)).ToArray() } };
                }
                dense = dense with { Nodes = dense.Nodes.Select(node => Dense(node, false)).ToArray() };
                File.WriteAllBytes(Path.Combine(directory, "CpuEvents-dense.lfxp"),
                    SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(dense)));
                foreach (var mode in new[] { "divide", "mixed", "zero-life", "unsupported", "neighbor" })
                    File.WriteAllBytes(Path.Combine(directory, "CpuBirth-" + mode + ".lfxp"),
                        SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(BirthVariant(graph, mode), options: referenceOptions)));
            }
        }
        // The shipped CpuFountain sample (the engine comparison packages): the batch ctest compares it too (#144 stage 4).
        EngineComparisonFixtures.Write(Path.Combine(directory, "comparison"));
        WriteEmitPatterns(directory);
        LiberaFx.Tests.PhaseFixtures.Write(directory);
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
            // A Logical node whose state changes while Signals run (And) keeps Spawn on the interpreter; Update stays batched.
            if (spawn && mode == "unsupported") Add(GraphLogicalSchema.SignalAndKind);
            // #151 part 2: Nearby Particles runs on the batch path (one thread: its index builds lazily).
            if (spawn && mode == "neighbor") Add("CpuParticleNeighborScalar", ("radius", "float", .5));
            return stage with { ChildGraph = stage.ChildGraph with { Nodes = nodes.ToArray(), Connections = edges.ToArray() } };
        }
        system = system with { ChildGraph = system.ChildGraph! with
            { Nodes = system.ChildGraph.Nodes.Select(TransformStage).ToArray() } };
        return graph with { Nodes = graph.Nodes.Select(node => node.Id == system.Id ? system : node).ToArray() };
    }

    // #151: "signals": rising and level Compare nodes whose Signals write attributes, one of them through a command the
    // stage entry reaches too, in both stages, and a Compare read as a number. "move": commands that can fail on their
    // result (Particle Move) and Set Life from a Compare. "late-error": a Compare that fired at age 0.5 would set a negative
    // Life at age 1; particle 40 divides by zero there, so the replay of its block must remember what fired.
    private static GraphSnapshot CompareVariant(GraphSnapshot graph, string mode)
    {
        var system = graph.Nodes.Single(node => CpuParticleSchema.IsContainer(node.Kind));
        GraphNodeSnapshot TransformStage(GraphNodeSnapshot stage)
        {
            var stageName = CpuParticleSchema.Name(stage.Kind);
            if (stageName is not ("CpuParticleSpawn" or "CpuParticleUpdate")) return stage;
            var spawn = stageName == "CpuParticleSpawn";
            if (spawn && mode != "signals") return stage;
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
            void Wire(GraphNodeSnapshot source, GraphNodeSnapshot target, string input, string? output = null) =>
                edges.Add(new(source.Id, target.Id, input, output ?? GraphNodeDefinition.All.Single(item => item.Kind == source.Kind).OutputPorts?.FirstOrDefault()?.Id));
            GraphNodeSnapshot Compare(GraphNodeSnapshot source, int operation, int level, double limit)
            {
                var compare = Add(GraphLogicalSchema.CompareKind, ("operation", "enum:" + GraphLogicalSchema.CompareOperatorTypeId.ToString("D"), operation),
                    ("mode", "enum:" + GraphLogicalSchema.CompareModeTypeId.ToString("D"), level));
                Wire(source, compare, "a"); Wire(Add("Float", ("value", "float", limit)), compare, "b"); return compare;
            }
            void Send(GraphNodeSnapshot compare, GraphNodeSnapshot target) => Wire(compare, target, "signal", GraphLogicalSchema.EventOutput);
            void Then(GraphNodeSnapshot source, GraphNodeSnapshot target) => edges.Add(new(source.Id, target.Id, "signal", "then"));
            var last = nodes.Single(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleAttributesOutput");
            var id = Add("CpuParticleId");
            if (spawn)
            {
                var third = Compare(id, 0, 0, 30);
                var small = Add("CpuParticleSetSize", ("value", "vector2", new double[] { .2, .3 })); Send(third, small);
                return stage with { ChildGraph = stage.ChildGraph with { Nodes = nodes.ToArray(), Connections = edges.ToArray() } };
            }
            var age = Add("CpuParticleAge");
            if (mode == "signals")
            {
                var late = Compare(age, 5, 0, .2);
                var kick = Add("CpuParticleSetVelocity", ("value", "vector3", new double[] { 1, 2, -.5 })); Send(late, kick);
                var small = Add("CpuParticleSetSize", ("value", "vector2", new double[] { .5, .25 })); Then(kick, small);
                var young = Compare(age, 1, 1, .1);
                var size = Add("CpuParticleSize");
                var grown = Add("MultiplyVector2", ("b", "vector2", new double[] { 1.01, .99 })); Wire(size, grown, "a");
                var shared = Add("CpuParticleSetSize"); Wire(grown, shared, "value");
                Send(young, shared); Then(last, shared);
                var number = Compare(id, 4, 0, 50);
                var life = Add("CpuParticleLife");
                var scaled = Add("Multiply", ("b", "float", .001)); Wire(number, scaled, "a", GraphLogicalSchema.ConditionOutput);
                var shorter = Add("Subtract"); Wire(life, shorter, "a"); Wire(scaled, shorter, "b");
                var setLife = Add("CpuParticleSetLife"); Wire(shorter, setLife, "value"); Then(shared, setLife);
            }
            else if (mode == "move")
            {
                var late = Compare(age, 4, 0, .3);
                var move = Add("CpuParticleMove", ("acceleration", "vector3", new double[] { 30, 5, 0 })); Send(late, move);
                var end = Compare(age, 5, 1, .6);
                var life = Add("CpuParticleSetLife", ("value", "float", 0d)); Send(end, life);
            }
            else
            {
                var fired = Compare(age, 5, 0, .3);
                var loss = Add("Multiply", ("b", "float", -5000d)); Wire(age, loss, "a");
                var value = Add("Add", ("b", "float", 3000d)); Wire(loss, value, "a");
                var life = Add("CpuParticleSetLife"); Wire(value, life, "value"); Send(fired, life);
                // 1 / ((age - 1)² + |id - 40|)
                var fromOne = Add("Subtract", ("b", "float", 1d)); Wire(age, fromOne, "a");
                var square = Add("Multiply"); Wire(fromOne, square, "a"); Wire(fromOne, square, "b");
                var fromForty = Add("Subtract", ("b", "float", 40d)); Wire(id, fromForty, "a");
                var distance = Add("Abs"); Wire(fromForty, distance, "a");
                var denominator = Add("Add"); Wire(square, denominator, "a"); Wire(distance, denominator, "b");
                var division = Add("Divide", ("a", "float", 1d)); Wire(denominator, division, "b");
                var size = Add("ComposeVector2"); Wire(division, size, "x"); Wire(division, size, "y");
                var setSize = Add("CpuParticleSetSize"); Wire(size, setSize, "value"); Then(last, setSize);
            }
            return stage with { ChildGraph = stage.ChildGraph with { Nodes = nodes.ToArray(), Connections = edges.ToArray() } };
        }
        system = system with { ChildGraph = system.ChildGraph! with
            { Nodes = system.ChildGraph.Nodes.Select(TransformStage).ToArray() } };
        return graph with { Nodes = graph.Nodes.Select(node => node.Id == system.Id ? system : node).ToArray() };
    }

    // #270: both stages set the size from sin(0.7) (never changes), the quality tier (may change every step) and the
    // effect's age (changes every step), so a value kept too long shows.
    private static GraphSnapshot SharedVariant(GraphSnapshot graph)
    {
        GraphNodeSnapshot Transform(GraphNodeSnapshot stage)
        {
            if (CpuParticleSchema.IsContainer(stage.Kind))
                return stage with { ChildGraph = stage.ChildGraph! with { Nodes = stage.ChildGraph.Nodes.Select(Transform).ToArray() } };
            if (CpuParticleSchema.Name(stage.Kind) is not ("CpuParticleSpawn" or "CpuParticleUpdate")) return stage;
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
            var last = nodes.Single(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleAttributesOutput");
            var sine = Add("Sin", ("a", "float", .7));
            var tier = Add("Scalability", [.. new[] { "low", "medium", "high", "ultra", "cinematic" }.Select((id, index) =>
                (id, "float", (object)(1d + index)))]);
            var effect = Add("RuntimeEffectAge");
            var first = Add("Multiply"); Wire(sine, first, "a"); Wire(tier, first, "b");
            var sum = Add("Add"); Wire(first, sum, "a"); Wire(effect, sum, "b");
            var size = Add("ComposeVector2"); Wire(sum, size, "x"); Wire(first, size, "y");
            var setSize = Add("CpuParticleSetSize"); Wire(size, setSize, "value");
            edges.Add(new(last.Id, setSize.Id, "signal", "then"));
            return stage with { ChildGraph = stage.ChildGraph with { Nodes = nodes.ToArray(), Connections = edges.ToArray() } };
        }
        return graph with { Nodes = graph.Nodes.Select(Transform).ToArray() };
    }

    // #151: two Enum Selects. The first one's chosen branch also holds a Compare node with its Signal and an attribute
    // write in the stage's Signal chain. The branch the second does not choose divides by zero, sends a Signal and answers
    // one, so running any part of it shows. A third Select in between uses its own numbers.
    private static GraphSnapshot BranchVariant(GraphSnapshot graph)
    {
        GraphNodeSnapshot Transform(GraphNodeSnapshot stage)
        {
            if (CpuParticleSchema.IsContainer(stage.Kind))
                return stage with { ChildGraph = stage.ChildGraph! with { Nodes = stage.ChildGraph.Nodes.Select(Transform).ToArray() } };
            if (CpuParticleSchema.Name(stage.Kind) is not ("CpuParticleSpawn" or "CpuParticleUpdate")) return stage;
            var nodes = stage.ChildGraph!.Nodes.ToList();
            var edges = stage.ChildGraph.Connections.ToList();
            GraphNodeSnapshot AddNode(GraphNodeDefinition definition, params (string Id, string Type, object Value)[] parameters)
            {
                var node = new GraphNodeSnapshot(Guid.NewGuid(), definition.Kind, definition.Name, 0, 0,
                    definition.PortType, definition.PortCategory, Parameters: parameters.Select(parameter =>
                        new NodeParameterSnapshot(parameter.Id, parameter.Type, JsonSerializer.SerializeToElement(parameter.Value))).ToArray());
                nodes.Add(node); return node;
            }
            GraphNodeSnapshot Add(string kind, params (string Id, string Type, object Value)[] parameters) =>
                AddNode(GraphNodeDefinition.All.Single(item => item.TypeName == kind), parameters);
            void Wire(GraphNodeSnapshot source, GraphNodeSnapshot target, string input, string? output = null) =>
                edges.Add(new(source.Id, target.Id, input, output ?? GraphNodeDefinition.All.Single(item => item.Kind == source.Kind).OutputPorts?.FirstOrDefault()?.Id));
            void Then(GraphNodeSnapshot source, GraphNodeSnapshot target) => edges.Add(new(source.Id, target.Id, "signal", "then"));
            var tiers = Guid.Parse("4a94e882-39e8-4efb-92c7-180000000040");
            GraphNodeSnapshot Select() => AddNode(GraphEnumBranchSchema.NodeDefinitions.Single(item => item.PortType == "Float" &&
                GraphEnumBranchSchema.TryGetSelector(item.Kind, out var type, out _, out _) && type == tiers));
            var last = nodes.Single(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleAttributesOutput");
            GraphNodeSnapshot Literal(int value) => AddNode(GraphEnumBranchSchema.NodeDefinitions.Single(item =>
                item.Kind.Value == GraphEnumBranchSchema.ValueKind(tiers)), ("value", GraphEnumBranchSchema.EnumPortType(tiers), value));
            // Each case reads the particle by a node of its own: a node in two regions does not compile.
            GraphNodeSnapshot Scaled(string kind, double b)
            {
                var value = Add(kind, ("b", "float", b)); Wire(Add("CpuParticleId"), value, "a"); return value;
            }
            // A case value with a Compare node whose Signal sets the velocity, and a size write for the stage's chain.
            (GraphNodeSnapshot Value, GraphNodeSnapshot Write) Branch(string kind, double b, double speed)
            {
                var value = Scaled(kind, b);
                var compare = Add(GraphLogicalSchema.CompareKind, ("operation", "enum:" + GraphLogicalSchema.CompareOperatorTypeId.ToString("D"), 5),
                    ("mode", "enum:" + GraphLogicalSchema.CompareModeTypeId.ToString("D"), 0));
                Wire(value, compare, "a"); Wire(Add("Float", ("value", "float", .3)), compare, "b");
                var kick = Add("CpuParticleSetVelocity", ("value", "vector3", new double[] { speed, 2, -.5 }));
                Wire(compare, kick, "signal", GraphLogicalSchema.EventOutput);
                var size = Add("ComposeVector2"); Wire(value, size, "x"); Wire(value, size, "y");
                var write = Add("CpuParticleSetSize"); Wire(size, write, "value");
                return (value, write);
            }
            var first = Select(); Wire(Literal(0), first, "selector");
            var taken = Branch("Multiply", .01, 1); Wire(taken.Value, first, GraphEnumBranchSchema.CasePortId(0));
            Wire(Scaled("Multiply", .02), first, "default");
            var numbers = Select(); Wire(Literal(3), numbers, "selector");
            Wire(Scaled("Multiply", 3), numbers, GraphEnumBranchSchema.CasePortId(1));
            var second = Select(); Wire(Literal(2), second, "selector");
            var failing = Branch("Divide", 0, 9); Wire(failing.Value, second, GraphEnumBranchSchema.CasePortId(1));
            Wire(Scaled("Multiply", .5), second, "default");
            var position = Add("ComposeVector3"); Wire(first, position, "x"); Wire(second, position, "y"); Wire(numbers, position, "z");
            var setPosition = Add("CpuParticleSetPosition"); Wire(position, setPosition, "value");
            Then(last, setPosition); Then(setPosition, taken.Write);
            var always = Add(GraphLogicalSchema.CompareKind, ("operation", "enum:" + GraphLogicalSchema.CompareOperatorTypeId.ToString("D"), 4),
                ("mode", "enum:" + GraphLogicalSchema.CompareModeTypeId.ToString("D"), 1));
            Wire(Add("CpuParticleAge"), always, "a"); Wire(Add("Float", ("value", "float", 0d)), always, "b");
            Wire(always, failing.Write, "signal", GraphLogicalSchema.EventOutput);
            return stage with { ChildGraph = stage.ChildGraph with { Nodes = nodes.ToArray(), Connections = edges.ToArray() } };
        }
        return graph with { Nodes = graph.Nodes.Select(Transform).ToArray() };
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
