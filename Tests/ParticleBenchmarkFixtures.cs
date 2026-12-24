using System.Text.Json;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Samples;
using LiberaFx.Converter.Cpu;
using LiberaFx.Tests;

internal static class ParticleBenchmarkFixtures
{
    public static void Write(string directory)
    {
        if (!Path.IsPathFullyQualified(directory) || Directory.Exists(directory))
            throw new ArgumentException("Use an absolute new isolated benchmark fixture directory.");
        Directory.CreateDirectory(directory);
        var meshGraph = LiberaFx.Tests.MeshSurfaceFixture.Create();
        File.WriteAllBytes(Path.Combine(directory, "CpuMesh-static.lfxp"),
            SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(meshGraph)));
        var animatedMesh = meshGraph with { Nodes = meshGraph.Nodes.Select(node =>
        {
            if (ProceduralResourceSchema.Name(node.Kind) == "ProceduralModel")
            {
                var recipe = new ProceduralRecipe { Shape = 11, Size = [2, 2, 2], SegmentsU = 24, SegmentsV = 12,
                    Modifiers = [new() { Kind = 3, Values = [.4f, 2f, 0f, 1f, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0] }] };
                return ProceduralGraph.WithRecipe(node with { ChildGraph = null }, recipe, ownStages: false);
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
                // #395: particle 40 has Smoothstep edges that are too far apart, all others do not.
                File.WriteAllBytes(Path.Combine(directory, "CpuBatch-far-edges.lfxp"),
                    SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(MathVariant(graph, farEdges: true), options: referenceOptions)));
                // #151: Compare nodes whose Signals run for some particles of a block. The late error keeps long-lived ones.
                foreach (var mode in new[] { "signals", "move", "late-error", "select", "select-error", "variables", "variables-swap" })
                    File.WriteAllBytes(Path.Combine(directory, "CpuCompare-" + mode + ".lfxp"),
                        SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(
                            CompareVariant(mode is "late-error" or "select-error" ? graph : shortLived, mode), options: referenceOptions)));
                // #359: a Select between Point Sets, a mesh and a curve, read every step.
                File.WriteAllBytes(Path.Combine(directory, "CpuCompare-point-sets.lfxp"),
                    SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(PointSetCompilationTests.ChosenShapes(), options: referenceOptions)));
                // #151: And, Or, Signal to Number and Quality Branch. The first two also from the default compile.
                foreach (var mode in new[] { "gates", "numbers", "late-error" })
                {
                    var logical = LogicalVariant(mode == "late-error" ? graph : shortLived, mode);
                    File.WriteAllBytes(Path.Combine(directory, "CpuLogical-" + mode + ".lfxp"),
                        SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(logical, options: referenceOptions)));
                    if (mode != "late-error")
                        File.WriteAllBytes(Path.Combine(directory, "CpuLogical-aot-" + mode + ".lfxp"),
                            SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(logical)));
                }
                // #151: Game I/O of the stages, branches that Current Phase chooses.
                ParticleStageFixtures.Write(directory, graph, shortLived, CompareVariant(graph, "late-error"), referenceOptions);
                // #500: attributes of the particles' own, read and written.
                LiberaFx.Tests.OwnAttributeBatchFixtures.Write(directory, graph, shortLived, referenceOptions);
                // #270: steps every particle shares: constants, the effect's time and the host's quality tier.
                File.WriteAllBytes(Path.Combine(directory, "CpuBatch-shared.lfxp"),
                    SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(SharedVariant(shortLived), options: referenceOptions)));
                // #151: Enum Selects and the branches they choose, in both stages.
                File.WriteAllBytes(Path.Combine(directory, "CpuBranch-signals.lfxp"),
                    SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(BranchVariant(shortLived), options: referenceOptions)));
                // ... and with Emit Event, read by a second system's Event Points; the Constraint Solver's settings.
                foreach (var (name, events) in new[] { ("CpuCollideRain", CollideFixtures.Rain()), ("CpuEventRainSplash", ParticleSamples.CpuEventRain()),
                    ("CpuConstraintCloth", ParticleSamples.Create("CpuConstraintCloth")) })
                    File.WriteAllBytes(Path.Combine(directory, name + ".lfxp"),
                        SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(events)));
                // 12,000 drops from one height hit the ground in the same step: more events than a system keeps.
                var dense = ParticleSamples.CpuEventRain();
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
                    if (ShapeCards.Name(node) == "Rain area")
                        return node with { ChildGraph = ProceduralGeometryGraph.FromRecipe(ProceduralResourceSchema.ReadEffective(node) with { Size = [6, 0, 6] }, node.Id) };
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
        LiberaFx.Tests.StageTimeFixtures.Write(directory);
    }

    // #257 (docs/site/emit-without-new-effects.md): the two launchers for liberafx_emit_patterns_fixture_tests and
    // the engines' emit-pattern timings. ElementHits.ids = the Fire hit group, then its sparks system (16 bytes each,
    // big-endian GUIDs); BulletHell.id = its Bullets system.
    private static void WriteEmitPatterns(string directory)
    {
        static byte[] Id(Guid id) { var bytes = new byte[16]; id.TryWriteBytes(bytes, true, out _); return bytes; }
        var hits = LiberaFx.Tests.ElementHitsFixture.Create();
        File.WriteAllBytes(Path.Combine(directory, "ElementHits.lfxp"),
            SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(hits)));
        var fire = hits.Nodes.Single(node => node.Kind == GraphNodeKind.SpawnableGroup && node.Name == "Fire hit");
        var sparks = fire.ChildGraph!.Nodes.Single(node => CpuParticleSchema.IsContainer(node.Kind));
        File.WriteAllBytes(Path.Combine(directory, "ElementHits.ids"), [.. Id(fire.Id), .. Id(sparks.Id)]);
        var bullets = ParticleSamples.Create(ParticleSamples.BulletHellName);
        File.WriteAllBytes(Path.Combine(directory, "BulletHell.lfxp"),
            SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(bullets)));
        // #165: the same, whose slot is filled with bones by a list of its own.
        File.WriteAllBytes(Path.Combine(directory, "BulletHellBones.lfxp"),
            SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(PointSetCompilationTests.WithBones(bullets, PointSetCompilationTests.BoneList))));
        foreach (var (file, absolute) in new[] { ("BulletHellTurns.lfxp", false), ("BulletHellAxes.lfxp", true) })
            File.WriteAllBytes(Path.Combine(directory, file),
                SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(PointSetCompilationTests.WithBoneTurns(bullets, PointSetCompilationTests.BoneList, absolute))));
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
            // Loop Clock keeps Spawn on the interpreter; Update stays batched.
            if (spawn && mode == "unsupported") Add("LoopClock");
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
    // "select" (#359): every particle divides by zero behind inputs that it does not choose, beside the chosen one, in Selects
    // of 16 inputs for a number, a vector and a matrix, one of Bools, and one inside another; nothing fails.
    // "select-error": the same, and particle 40 chooses a wrong input.
    // "variables" (#359): a Bool, a number and a vector that some particles set, at different ages, and all read.
    // "variables-swap" (#359): every step, from an age that grows with the ID, a Vector 4 turns its lanes and a Vector 2 swaps
    // them, each with one Set, and two numbers take each other's value with two Sets in one chain.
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
                var flag = Add("BoolToFloat"); Wire(number, flag, "a", GraphLogicalSchema.ConditionOutput);
                var scaled = Add("Multiply", ("b", "float", .001)); Wire(flag, scaled, "a");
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
            else if (mode == "variables")
            {
                GraphNodeSnapshot Variable(string kind, string name, string type, params (string, string, object)[] value) =>
                    Add(kind, [("name", "string", name), ("type", "string", type), .. value]);
                Variable("Variable", "hit", "Bool"); Variable("Variable", "since", "Float", ("initial", "float", -1d));
                Variable("Variable", "push", "FloatX3", ("initial", "vector3", new double[] { 0, 1, 0 }));
                // The delay grows with the ID, and particles that die first never set anything.
                var delay = Add("Multiply", ("b", "float", .01)); Wire(id, delay, "a");
                var left = Add("Subtract"); Wire(age, left, "a"); Wire(delay, left, "b");
                var late = Compare(left, 5, 0, .1);
                var hit = Variable("SetVariable", "hit", "Bool", ("value", "bool", true)); Send(late, hit);
                var since = Variable("SetVariable", "since", "Float"); Wire(age, since, "value"); Then(hit, since);
                var position = Add("CpuParticlePosition");
                var push = Variable("SetVariable", "push", "FloatX3"); Wire(position, push, "value"); Then(since, push);
                var flag = Add("BoolToFloat"); Wire(Variable("ReadVariable", "hit", "Bool"), flag, "a");
                var kick = Add("CpuParticleSetVelocity"); Wire(Variable("ReadVariable", "push", "FloatX3"), kick, "value"); Then(last, kick);
                var positive = Add("Abs"); Wire(Variable("ReadVariable", "since", "Float"), positive, "a"); // a size is never negative
                var size = Add("ComposeVector2"); Wire(flag, size, "x"); Wire(positive, size, "y");
                var setSize = Add("CpuParticleSetSize"); Wire(size, setSize, "value"); Then(kick, setSize);
            }
            else if (mode == "variables-swap")
            {
                GraphNodeSnapshot Variable(string kind, string name, string type, params (string, string, object)[] value) =>
                    Add(kind, [("name", "string", name), ("type", "string", type), .. value]);
                Variable("Variable", "turn", "FloatX4", ("initial", "vector4", new double[] { 1, 2, 3, 4 }));
                Variable("Variable", "pair", "FloatX2", ("initial", "vector2", new double[] { 1, 2 }));
                Variable("Variable", "a", "Float", ("initial", "float", 1d)); Variable("Variable", "b", "Float", ("initial", "float", 2d));
                var delay = Add("Multiply", ("b", "float", .01)); Wire(id, delay, "a");
                var left = Add("Subtract"); Wire(age, left, "a"); Wire(delay, left, "b");
                var always = Compare(left, 5, 1, .1);
                GraphNodeSnapshot Mixed(string name, string type, int width, GraphNodeSnapshot split)
                {
                    Wire(Variable("ReadVariable", name, type), split, "a");
                    var mixed = Add("ComposeVector" + width);
                    for (var lane = 0; lane < width; lane++) Wire(split, mixed, (width == 4 ? "rgba" : "xyzw")[lane].ToString(), "xyzw"[(lane + 1) % width].ToString());
                    var set = Variable("SetVariable", name, type); Wire(mixed, set, "value"); return set;
                }
                var (turned, swapped) = (Add("BreakVector4"), Add("BreakVector2"));
                var setTurn = Mixed("turn", "FloatX4", 4, turned); Send(always, setTurn);
                var setPair = Mixed("pair", "FloatX2", 2, swapped); Then(setTurn, setPair);
                var (readA, readB) = (Variable("ReadVariable", "a", "Float"), Variable("ReadVariable", "b", "Float"));
                var setA = Variable("SetVariable", "a", "Float"); Wire(readB, setA, "value"); Then(setPair, setA);
                var setB = Variable("SetVariable", "b", "Float"); Wire(readA, setB, "value"); Then(setA, setB);
                GraphNodeSnapshot Both(GraphNodeSnapshot high, string? highPort, GraphNodeSnapshot low, string? lowPort)
                {
                    var tens = Add("Multiply", ("b", "float", 10d)); Wire(high, tens, "a", highPort);
                    var sum = Add("Add"); Wire(tens, sum, "a"); Wire(low, sum, "b", lowPort); return sum;
                }
                var speed = Add("ComposeVector3"); Wire(Both(turned, "x", turned, "y"), speed, "x"); Wire(turned, speed, "y", "z"); Wire(turned, speed, "z", "w");
                var kick = Add("CpuParticleSetVelocity"); Wire(speed, kick, "value"); Then(last, kick);
                var size = Add("ComposeVector2"); Wire(Both(swapped, "x", readA, null), size, "x"); Wire(Both(swapped, "y", readB, null), size, "y");
                var setSize = Add("CpuParticleSetSize"); Wire(size, setSize, "value"); Then(kick, setSize);
            }
            else if (mode is "select" or "select-error")
            {
                const int inputs = 16;
                // Not the node Modulo: it keeps an Update on one thread.
                GraphNodeSnapshot Rest(double divisor)
                {
                    var turns = Add("Floor", ("b", "float", divisor)); Wire(id, turns, "a");
                    var rest = Add("Subtract"); Wire(id, rest, "a"); Wire(turns, rest, "b"); return rest;
                }
                var number = Rest(inputs);
                GraphNodeSnapshot Select(int count = inputs) => Add("Select", ("inputCount", "int", count));
                var (numbers, vectors, matrices, truths) = (Select(), Select(), Select(), Select());
                foreach (var select in new[] { numbers, vectors, matrices, truths }) Wire(number, select, "index");
                for (var input = 0; input < inputs; input++)
                {
                    // 1 / (|number - input| - 1): the inputs on both sides of the chosen one divide by zero.
                    var from = Add("Subtract", ("b", "float", (double)input)); Wire(number, from, "a");
                    var distance = Add("Abs"); Wire(from, distance, "a");
                    var side = Add("Subtract", ("b", "float", 1d)); Wire(distance, side, "a");
                    var division = Add("Divide", ("a", "float", 1d)); Wire(side, division, "b");
                    var more = Add("Add", ("b", "float", 1.5 + input)); Wire(division, more, "a");
                    Wire(more, numbers, $"in{input}");
                    var vector = Add("ScalarToVector3"); Wire(more, vector, "a"); Wire(vector, vectors, $"in{input}");
                    var transform = Add("Transform"); Wire(vector, transform, "scale"); Wire(transform, matrices, $"in{input}");
                    // A Bool that is wrong where the division is: the division chooses it.
                    var truth = Select(2); Wire(more, truth, "index");
                    Wire(Add("Bool", ("value", "bool", input % 3 == 0)), truth, "in0"); Wire(Add("Bool", ("value", "bool", input % 2 == 0)), truth, "in1");
                    Wire(truth, truths, $"in{input}");
                }
                // A Select in a Select of three inputs; the outer number is on the inner one for every third particle.
                var third = Rest(3);
                var outer = Select(3); Wire(third, outer, "index"); Wire(numbers, outer, "in1");
                var flag = Add("BoolToFloat"); Wire(truths, flag, "a");
                var width = Add("Add"); Wire(outer, width, "a"); Wire(flag, width, "b");
                if (mode == "select-error")
                {
                    var fromForty = Add("Subtract", ("b", "float", 40d)); Wire(id, fromForty, "a");
                    var wrong = Add("Divide", ("a", "float", 1d)); Wire(fromForty, wrong, "b");
                    var last4 = Select(4); var away = Add("Abs"); Wire(fromForty, away, "a"); Wire(away, last4, "index"); Wire(wrong, last4, "in0");
                    var total = Add("Add"); Wire(width, total, "a"); Wire(last4, total, "b"); width = total;
                }
                var point = Add("TransformPoint", ("point", "vector3", new double[] { 1, 2, 3 })); Wire(matrices, point, "matrix");
                var both = Add("AddVector3"); Wire(point, both, "a"); Wire(vectors, both, "b");
                var kick = Add("CpuParticleSetVelocity"); Wire(both, kick, "value"); Then(last, kick);
                var size = Add("ComposeVector2"); Wire(width, size, "x"); Wire(width, size, "y");
                var setSize = Add("CpuParticleSetSize"); Wire(size, setSize, "value"); Then(kick, setSize);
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

    // #151: the Logical nodes whose state changes while Signals run. "gates": And in both modes with a Reset, Or and
    // Quality Branch, sent to by Compare nodes and by the stage's own flow, nodes that several Signals reach in one step,
    // gates behind gates; Spawn has an And too. "numbers": the number outputs, read after and before a Signal of the same
    // step, with calculations behind them, and the kept latch and count. "late-error": a division fails only once the count
    // of particle 40 is 3, so the replay of its block must know the count.
    private static GraphSnapshot LogicalVariant(GraphSnapshot graph, string mode)
    {
        GraphNodeSnapshot Transform(GraphNodeSnapshot stage)
        {
            if (CpuParticleSchema.IsContainer(stage.Kind))
                return stage with { ChildGraph = stage.ChildGraph! with { Nodes = stage.ChildGraph.Nodes.Select(Transform).ToArray() } };
            var stageName = CpuParticleSchema.Name(stage.Kind);
            if (stageName != "CpuParticleUpdate" && (stageName != "CpuParticleSpawn" || mode != "gates")) return stage;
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
            GraphNodeSnapshot Enum(string kind, Guid type, int value) => Add(kind, ("mode", $"enum:{type:D}", value));
            GraphNodeSnapshot And(int value) => Enum(GraphLogicalSchema.SignalAndKind, GraphLogicalSchema.SignalAndModeTypeId, value);
            GraphNodeSnapshot Number(int value) => Enum(GraphLogicalSchema.SignalToNumberKind, GraphLogicalSchema.SignalToNumberModeTypeId, value);
            void Wire(GraphNodeSnapshot source, GraphNodeSnapshot target, string input, string? output = null) =>
                edges.Add(new(source.Id, target.Id, input, output ?? GraphNodeDefinition.All.Single(item => item.Kind == source.Kind).OutputPorts?.FirstOrDefault()?.Id));
            GraphNodeSnapshot Compare(GraphNodeSnapshot source, int operation, int level, double limit)
            {
                var compare = Add(GraphLogicalSchema.CompareKind, ("operation", "enum:" + GraphLogicalSchema.CompareOperatorTypeId.ToString("D"), operation),
                    ("mode", "enum:" + GraphLogicalSchema.CompareModeTypeId.ToString("D"), level));
                Wire(source, compare, "a"); Wire(Add("Float", ("value", "float", limit)), compare, "b"); return compare;
            }
            void Event(GraphNodeSnapshot compare, GraphNodeSnapshot target, string input = "signal") => Wire(compare, target, input, GraphLogicalSchema.EventOutput);
            void Then(GraphNodeSnapshot source, GraphNodeSnapshot target, string input = "signal") => Wire(source, target, input, "then");
            void Send(GraphNodeSnapshot gate, GraphNodeSnapshot target, string input = "signal") => Wire(gate, target, input, GraphLogicalSchema.SignalOutput);
            GraphNodeSnapshot Velocity(double x, double y, double z) => Add("CpuParticleSetVelocity", ("value", "vector3", new[] { x, y, z }));
            GraphNodeSnapshot Size(double x, double y) => Add("CpuParticleSetSize", ("value", "vector2", new[] { x, y }));
            var last = nodes.Single(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleAttributesOutput");
            var id = Add("CpuParticleId");
            var age = Add("CpuParticleAge");
            if (stageName == "CpuParticleSpawn")
            {
                var chosen = And(0);
                Event(Compare(id, 4, 1, 20), chosen, "a"); Then(last, chosen, "b");
                Send(chosen, Size(.4, .7));
            }
            else if (mode == "gates")
            {
                var early = Compare(age, 5, 0, .1);
                var late = Compare(age, 5, 0, .3);
                var young = Compare(age, 1, 1, .2);
                var high = Compare(id, 4, 0, 60);
                // The same step: a from a Compare, b from the stage's flow.
                var both = And(0);
                Event(young, both, "a"); Then(last, both, "b");
                var kick = Velocity(1, 2, -.5); Send(both, kick);
                // Two steps. The Reset between them lets only the particles above 60 through (theirs meet before it); the
                // life shows who was.
                var kept = And(1);
                Event(early, kept, "a"); Event(late, kept, "b"); Event(Compare(age, 5, 0, .2), kept, "reset");
                Event(high, kept, "b");
                Send(kept, Add("CpuParticleSetLife", ("value", "float", .75)));
                // A Reset between both inputs of one step: never through.
                var never = And(1);
                Event(late, never, "b"); Event(late, never, "reset"); Event(late, never, "a");
                Send(never, Add("CpuParticleSetLife", ("value", "float", .5)));
                // a, forgotten in the same step and sent again by the stage's flow.
                var again = And(1);
                Event(early, again, "a"); Event(early, again, "reset"); Event(late, again, "b"); Then(kick, again, "a");
                var small = Size(.5, .25); Send(again, small);
                // Or of gates and Compares: once per step, however many arrive.
                var any = Add(GraphLogicalSchema.SignalOrKind);
                Send(both, any, "a"); Send(kept, any, "b"); Event(late, any, "a"); Then(small, any, "b");
                var tier = Add("QualityBranch"); Send(any, tier);
                Wire(tier, Velocity(0, 4, 0), "signal", "whenTrue");
                var low = Size(.125, 2); Wire(tier, low, "signal", "whenFalse");
                // The size again from what the particle has now, for each Signal that comes through.
                var grown = Add("MultiplyVector2", ("b", "vector2", new[] { 1.01, .99 })); Wire(Add("CpuParticleSize"), grown, "a");
                var write = Add("CpuParticleSetSize"); Wire(grown, write, "value"); Then(low, write); Then(last, write);
            }
            else if (mode == "numbers")
            {
                var early = Compare(age, 5, 0, .1);
                var late = Compare(age, 5, 0, .3);
                var pulse = Number(0); Event(early, pulse); Then(last, pulse);
                var latch = Number(1); Event(early, latch); Event(late, latch, "reset");
                var count = Number(2); Then(last, count); Event(early, count); Event(late, count); Event(late, count, "reset");
                var any = Add(GraphLogicalSchema.SignalOrKind); Event(late, any, "a"); Then(last, any, "b"); Event(early, any, "reset");
                var tier = Add("QualityBranch"); Event(early, tier);
                GraphNodeSnapshot Scaled(GraphNodeSnapshot source, string output, double scale)
                {
                    var value = Add("Multiply", ("b", "float", scale)); Wire(source, value, "a", output); return value;
                }
                var steps = Scaled(count, "value", .001);
                var sine = Add("Sin"); Wire(steps, sine, "a");
                var sum = Add("Add"); Wire(sine, sum, "a"); Wire(Scaled(latch, "value", .3), sum, "b");
                var total = Add("Add"); Wire(sum, total, "a"); Wire(Scaled(tier, "condition", .07), total, "b");
                var velocity = Add("ComposeVector3"); Wire(total, velocity, "x"); Wire(steps, velocity, "y"); Wire(Scaled(pulse, "value", .5), velocity, "z");
                // Before the count of this step (a Compare's Signal), then after it.
                var before = Add("CpuParticleSetVelocity"); Wire(velocity, before, "value"); Event(early, before);
                var after = Add("CpuParticleSetVelocity"); Wire(velocity, after, "value"); Then(last, after);
                var size = Add("ComposeVector2"); Wire(Scaled(any, "pulse", .25), size, "x"); Wire(total, size, "y");
                var write = Add("CpuParticleSetSize"); Wire(size, write, "value"); Then(after, write);
                var mark = Size(3, 3); Then(last, mark); Then(mark, count); // a second Signal of the step: only Set Life reads it
                var life = Add("CpuParticleLife");
                var shorter = Add("Subtract"); Wire(life, shorter, "a"); Wire(Scaled(count, "value", .00001), shorter, "b");
                var setLife = Add("CpuParticleSetLife"); Wire(shorter, setLife, "value"); Then(write, setLife);
            }
            else
            {
                var count = Number(2); Then(last, count);
                // 1 / ((count - 3)² + |id - 40|)
                var fromThree = Add("Subtract", ("b", "float", 3d)); Wire(count, fromThree, "a");
                var square = Add("Multiply"); Wire(fromThree, square, "a"); Wire(fromThree, square, "b");
                var fromForty = Add("Subtract", ("b", "float", 40d)); Wire(id, fromForty, "a");
                var distance = Add("Abs"); Wire(fromForty, distance, "a");
                var denominator = Add("Add"); Wire(square, denominator, "a"); Wire(distance, denominator, "b");
                var division = Add("Divide", ("a", "float", 1d)); Wire(denominator, division, "b");
                var size = Add("ComposeVector2"); Wire(division, size, "x"); Wire(count, size, "y");
                var setSize = Add("CpuParticleSetSize"); Wire(size, setSize, "value"); Then(last, setSize);
            }
            // A Signal output has one destination: a Sequence for those that were given several.
            foreach (var several in edges.GroupBy(edge => (edge.SourceNodeId, edge.SourcePortId)).Where(group => group.Count() > 1 &&
                (group.Key.SourcePortId is "then" or GraphLogicalSchema.EventOutput or GraphLogicalSchema.SignalOutput)).ToArray())
            {
                var sequence = Add("Sequence", (SequenceSchema.OutputCountParameter, "int", several.Count()));
                foreach (var edge in several) edges.Remove(edge);
                edges.Add(new(several.Key.SourceNodeId, sequence.Id, "signal", several.Key.SourcePortId));
                edges.AddRange(several.Select((edge, index) => edge with { SourceNodeId = sequence.Id, SourcePortId = SequenceSchema.OutputId(index) }));
            }
            return stage with { ChildGraph = stage.ChildGraph with { Nodes = nodes.ToArray(), Connections = edges.ToArray() } };
        }
        return graph with { Nodes = graph.Nodes.Select(Transform).ToArray() };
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
        bool lateError = false, bool farEdges = false)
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
        if (farEdges)
        {
            // The edges are 0 and 1 + 1e38 * Saturate(1 - |id - 40| / 4): 1.0e38 apart for particle 40, at most 7.5e37 for the others.
            var id = Add("CpuParticleId");
            var fromForty = Add("Subtract", ("b", "float", 40d)); Wire(id, fromForty, "a");
            var distance = Add("Abs"); Wire(fromForty, distance, "a");
            var quarter = Add("Multiply", ("b", "float", .25)); Wire(distance, quarter, "a");
            var closeness = Add("Subtract", ("a", "float", 1d)); Wire(quarter, closeness, "b");
            var limited = Add("Saturate"); Wire(closeness, limited, "a");
            var far = Add("Multiply", ("b", "float", 1e38)); Wire(limited, far, "a");
            var edge = Add("Add", ("b", "float", 1d)); Wire(far, edge, "a");
            var step = Add("Smoothstep", ("b", "float", 0d)); edges.Add(new(attrsIn.Id, step.Id, "a", "age")); Wire(edge, step, "c");
            var kept = Add("Add"); Wire(shortened, kept, "a"); Wire(step, kept, "b");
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
