using System.Text;
using System.Text.Json;
using LiberaFx.Models.Graph;
using LiberaFx.Converter.Cpu;
using LiberaFx.Services.Gpu;
using LiberaFx.Converter.Gpu;

namespace LiberaFx.Tests;

// #437 (docs/design/spread-births.md): births spread along the way of a moving emitter. The Owner Matrix is the Emitter Matrix
// of all systems. Each particle is born at the owner's point (0, 1, 0) and moves with 2 m/s along the owner's Z, Rate a second:
//   cpu, gpu  the same particles on the CPU and on the GPU (the engines compare them: CPU id n is GPU slot n - 1);
//   mixed     CPU, the rate and a burst of Burst at BurstDelay;  short  CPU, a life of ShortLife;  off  CPU, the switch is off.
// Update writes what the Delta Matrix and the Delta Position make of the position into the Color: a particle's first Update
// has the delta since its own birth. The alpha has the Particle ID n as floor(n / 3) + 100 n (#562): the same number on both sides,
// and a quotient that is a whole number stays one on the graphics card.
//   follow  CPU, moves with the Delta Matrix alone: every particle stays at the owner's point.
// Engine checks: Tests/Engines/spread_births.py.
// Native: liberafx_spread_births_tests.
// --spread-births-fixtures DIR writes spread-births.lfxp, spread-births-fixed.lfxp (the same with a 60 Hz fixed step),
// spread-births-off.lfxp (the same with the switch off in every system, #502) and spread-births.txt ("<role> <node id>"),
// life-steps.lfxp and life-steps.txt (SpreadBirthsFixtures.LifeSteps.cs), standing-births.lfxp and .txt (SpreadBirthsFixtures.Standing.cs),
// stopped-births.lfxp and .txt (SpreadBirthsFixtures.Stopped.cs), paused-group.lfxp and .txt (SpreadBirthsFixtures.Paused.cs).
internal static partial class SpreadBirthsFixtures
{
    internal const double Rate = 600, BurstDelay = 0.5 + 1.0 / 240, ShortLife = 0.01;
    internal const int Burst = 5, Capacity = 1024, FixedRate = 60;
    private static readonly string[] Roles = ["cpu", "gpu", "mixed", "short", "off", "follow"];

    internal static void Write(string directory)
    {
        Directory.CreateDirectory(directory);
        var graph = Graph();
        GraphValidator.ValidateDocument(graph);
        File.WriteAllBytes(Path.Combine(directory, "spread-births.lfxp"), SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph)));
        File.WriteAllBytes(Path.Combine(directory, "spread-births-fixed.lfxp"),
            SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph with { FixedStepRate = FixedRate })));
        File.WriteAllBytes(Path.Combine(directory, "spread-births-off.lfxp"), SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(
            graph with { Nodes = graph.Nodes.Select(node => Roles.Contains(node.Name) ? Off(node) : node).ToArray() })));
        File.WriteAllLines(Path.Combine(directory, "spread-births.txt"),
            Roles.Select(role => $"{role} {graph.Nodes.Single(node => node.Name == role).Id:D}"));
        WriteLifeSteps(directory);
        WriteStanding(directory);
        WriteStopped(directory);
        WritePaused(directory);
        Console.WriteLine($"Spread births fixtures written to {directory}.");
    }

    /// <summary>The setting, and which births the compiler hands to the runtime as a rate's.</summary>
    internal static void Run()
    {
        var graph = Graph();
        GraphValidator.ValidateDocument(graph);
        foreach (var kind in new[] { "CpuParticle", "GpuParticle" })
        {
            var parameter = Definition(kind).Parameters.Single(item => item.Id == BirthSpreadSetting.ParameterId);
            Require(parameter.DefaultValue.ValueKind == JsonValueKind.True, $"{kind} spreads births by default.");
        }
        var gpu = graph.Nodes.Single(node => node.Name == "gpu");
        Require(BirthSpreadSetting.Of(gpu) && !BirthSpreadSetting.Of(graph.Nodes.Single(node => node.Name == "off")), "The switch is read.");
        var entry = GpuEntry(graph);
        Require(entry is not null && entry["node"]!.GetValue<Guid>() == gpu.Id && entry["rows"]!.AsArray().Count == 4 && entry["rates"]!.AsArray().Count == 1,
            "The render configuration names the GPU Particle's matrix rows and its one Emitter Rate.");
        Require(GpuEntry(With(graph, gpu.Id, Off(gpu))) is null, "A GPU Particle with the switch off is not listed.");
        var bursts = gpu with { ChildGraph = new GraphSnapshot([Emission(gpu.Id, 0, Burst, false)], []) };
        Require(GpuEntry(With(graph, gpu.Id, bursts)) is { } still && still["rates"]!.AsArray().Count == 1, "A rate of 0 is still a rate.");
        var unwired = graph with { Connections = graph.Connections.Where(edge => edge.TargetNodeId != gpu.Id).ToArray() };
        Require(GpuEntry(unwired) is { } standing && standing["rows"] is null && standing["rates"]!.AsArray().Count == 1,
            "Without an Emitter Matrix the emitter stands still, and its births have their times.");

        // Sums, reroutes and group boundaries hand a rate on; anything else makes a total of one moment.
        GraphNodeSnapshot rateA = Node("EmitterRate"), rateB = Node("EmitterRate"), burst = Node("EmissionBurst"),
            sum = Node("Add"), all = Node("Add"), half = Node("Multiply");
        var nodes = new[] { rateA, rateB, burst, sum, all, half };
        GraphConnectionSnapshot[] edges = [new(rateA.Id, sum.Id, "a"), new(burst.Id, sum.Id, "b"), new(sum.Id, all.Id, "a"), new(rateB.Id, all.Id, "b"),
            new(rateA.Id, half.Id, "a")];
        Require(BirthSpreadLowering.Rates(new GraphSnapshot(nodes, edges), all.Id).ToHashSet().SetEquals([rateA.Id, rateB.Id]), "Both rates behind the sums are found.");
        Require(BirthSpreadLowering.Rates(new GraphSnapshot(nodes, edges), half.Id).Count == 0, "A scaled total is not a rate.");
        Console.WriteLine("PASS births along the way of the emitter (#437: setting, rates and render configuration)");
    }

    private static System.Text.Json.Nodes.JsonObject? GpuEntry(GraphSnapshot graph) =>
        (System.Text.Json.Nodes.JsonNode.Parse(Encoding.UTF8.GetString(SpawnableGroupPackage.Compile(graph).RootRenderConfiguration))!["gpuBirthSpread"]
            as System.Text.Json.Nodes.JsonArray)?.Single()!.AsObject();

    private static GraphSnapshot With(GraphSnapshot graph, Guid id, GraphNodeSnapshot node) =>
        graph with { Nodes = graph.Nodes.Select(item => item.Id == id ? node : item).ToArray() };

    internal static GraphNodeSnapshot Off(GraphNodeSnapshot system) => system with
    {
        Parameters = [.. (system.Parameters ?? []).Where(parameter => parameter.Id != BirthSpreadSetting.ParameterId),
            Parameter(BirthSpreadSetting.ParameterId, "bool", false)]
    };

    internal static GraphSnapshot Graph()
    {
        var owner = Node("OwnerMatrix");
        GraphNodeSnapshot[] systems = [Cpu("cpu", 1000, false), Gpu(), Cpu("mixed", 1000, true), Cpu("short", ShortLife, false), Off(Cpu("off", 1000, false)), Cpu("follow", 1000, false, true)];
        return RibbonTestGraphs.Direct(new GraphSnapshot([owner, .. systems],
            systems.Select(system => new GraphConnectionSnapshot(owner.Id, system.Id, "emitterMatrix", "value")).ToArray()));
    }

    private static GraphNodeSnapshot Emission(Guid owner, double rate, int first, bool later)
    {
        var stage = ParticleEmission.Create(owner, rate, first);
        if (!later) return stage;
        var contents = stage.ChildGraph!;
        var start = contents.Nodes.Single(node => node.Name == "Initial Burst");
        var output = contents.Nodes.Single(node => GroupBoundarySchema.IsOutput(node.Kind));
        var total = contents.Connections.Single(edge => edge.TargetNodeId == output.Id);
        var delay = ParticleEmission.Node("Delay", Guid.NewGuid(), 40, 900, ("seconds", BurstDelay));
        var burst = ParticleEmission.Node("EmissionBurst", Guid.NewGuid(), 520, 900, ("value", Burst));
        var add = ParticleEmission.Node("Add", Guid.NewGuid(), 1300, 600);
        return stage with
        {
            ChildGraph = contents with
            {
                Nodes = [.. contents.Nodes, delay, burst, add],
                Connections = [.. contents.Connections.Where(edge => edge != total), new(start.Id, delay.Id, "signal", "signal"),
                    new(delay.Id, burst.Id, "signal", "then"), new(total.SourceNodeId, add.Id, "a", total.SourcePortId),
                    new(burst.Id, add.Id, "b", "value"), new(add.Id, output.Id)]
            }
        };
    }

    private static GraphNodeSnapshot Gpu(string name = "gpu", string velocity = "transformDirection(emitterMatrix, float3(0, 0, 2))",
        uint capacity = Capacity)
    {
        // The Emitter Matrix moves the Position that a Spawn writes by itself; the Velocity it does not turn.
        var spawn = GpuDsl.Compile($"""
            @Position = emitterPosition + float3(0, 1, 0);
            @Velocity = {velocity};
            @Lifetime = 1000;
            @Size = float2(0.1, 0.1);
            @Color = float4(1, 1, 1, 1);
            """, "spawn", KernelStage.Spawn);
        var update = GpuDsl.Compile("""
            @Color.rgb = transformPoint(emitterDeltaMatrix, @Position) + emitterDeltaPosition;
            @Color.a = floor(birthNumber / 3) + 100 * birthNumber;
            @Position += @Velocity * dt;
            """, "update", KernelStage.Update);
        var state = new GpuEditorState();
        state = state with
        {
            Program = state.Program with { Capacity = capacity, InitialBurst = 0, SpawnRate = (float)Rate, Kernels = [spawn, update] },
            ResourceAssetPaths = state.Program.Resources.ToDictionary(r => r.Id, _ => "builtin:white")
        };
        var definition = Definition("GpuParticle");
        var id = Guid.NewGuid();
        return RenderGraphSchema.WithDefault(new GraphNodeSnapshot(id, definition.Kind, name, 0, 0, definition.PortType, definition.PortCategory,
            Parameters: [new(GpuParticleEditorService.ParameterId, "gpuState", JsonSerializer.SerializeToElement(state, GpuParticleEditorService.Json))],
            ChildGraph: new GraphSnapshot([Emission(id, Rate, 0, false)], [])));
    }

    private static GraphNodeSnapshot Cpu(string name, double life, bool burst, bool follow = false)
    {
        var system = SpawnTimingFixtures.Cpu();
        return system with
        {
            Name = name,
            Parameters = system.Parameters!.Select(parameter => parameter.Id switch
            {
                "burst" => parameter with { Value = JsonSerializer.SerializeToElement(0) },
                "capacity" => parameter with { Value = JsonSerializer.SerializeToElement(Capacity) },
                _ => parameter
            }).ToArray(),
            ChildGraph = system.ChildGraph! with
            {
                Nodes = [Emission(system.Id, Rate, 0, burst), .. system.ChildGraph.Nodes.Select(node =>
                    CpuParticleSchema.Name(node.Kind) switch
                    {
                        "CpuParticleSpawn" => node with { ChildGraph = Spawn(node.ChildGraph!, life) },
                        "CpuParticleUpdate" => node with { ChildGraph = Update(node.ChildGraph!, follow) },
                        _ => node
                    })]
            }
        };
    }

    private static GraphSnapshot Spawn(GraphSnapshot stage, double life)
    {
        var output = stage.Nodes.Single(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleAttributesOutput");
        GraphNodeSnapshot emitter = Node("CpuParticleEmitterInput"), place = Node("TransformPoint"), direction = Node("TransformDirection"),
            point = Node("FloatX3", Parameter("value", "vector3", new[] { 0d, 1, 0 })), ahead = Node("FloatX3", Parameter("value", "vector3", new[] { 0d, 0, 2 })),
            seconds = Node("Float", Parameter("value", "float", life));
        return stage with
        {
            Nodes = [.. stage.Nodes, emitter, place, direction, point, ahead, seconds],
            Connections = [.. stage.Connections.Where(edge => !(edge.TargetNodeId == output.Id && edge.TargetPortId is "position" or "velocity" or "life")),
                new(emitter.Id, place.Id, "matrix", "matrix"), new(emitter.Id, direction.Id, "matrix", "matrix"),
                new(point.Id, place.Id, "point"), new(ahead.Id, direction.Id, "direction"),
                new(place.Id, output.Id, "position", "value"), new(direction.Id, output.Id, "velocity", "value"), new(seconds.Id, output.Id, "life")]
        };
    }

    private static GraphSnapshot Update(GraphSnapshot stage, bool follow)
    {
        var input = stage.Nodes.Single(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleAttributesInput");
        var output = stage.Nodes.Single(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleAttributesOutput");
        GraphNodeSnapshot emitter = Node("CpuParticleEmitterInput"), moved = Node("TransformPoint"), sum = Node("AddVector3"), parts = Node("BreakVector3"), four = Node("ComposeVector4"), color = Node("Vector4ToColor");
        var edges = new List<GraphConnectionSnapshot>(stage.Connections)
        {
            new(emitter.Id, moved.Id, "matrix", "deltaMatrix"), new(input.Id, moved.Id, "point", "position")
        };
        if (follow)
        {
            edges.RemoveAll(edge => edge.TargetNodeId == output.Id && edge.TargetPortId == "position");
            edges.Add(new(moved.Id, output.Id, "position", "value"));
            return stage with { Nodes = [.. stage.Nodes, emitter, moved], Connections = edges };
        }
        var place = Node("CpuParticleDeltaPosition");
        edges.AddRange([new(moved.Id, sum.Id, "a", "value"), new(place.Id, sum.Id, "b", "value"), new(sum.Id, parts.Id, "a"),
            new(parts.Id, four.Id, "r", "x"), new(parts.Id, four.Id, "g", "y"), new(parts.Id, four.Id, "b", "z"),
            new(four.Id, color.Id, "a", "value"), new(color.Id, output.Id, "color")]);
        GraphNodeSnapshot number = Node("CpuParticleId"), third = Node("Divide", Parameter("b", "float", 3d)), whole = Node("Floor"),
            hundred = Node("Multiply", Parameter("b", "float", 100d)), alpha = Node("Add");
        edges.AddRange([new(number.Id, third.Id, "a", "value"), new(third.Id, whole.Id, "a"), new(whole.Id, alpha.Id, "a", "value"),
            new(number.Id, hundred.Id, "a", "value"), new(hundred.Id, alpha.Id, "b"), new(alpha.Id, four.Id, "a")]);
        return stage with { Nodes = [.. stage.Nodes, emitter, moved, place, sum, parts, four, color, number, third, whole, hundred, alpha], Connections = edges };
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
