using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;
using static LiberaFx.Tests.FinishFixtures;

namespace LiberaFx.Tests;

// #316: Current Phase and Phase Time in a CPU particle stage are the owner's. CpuPhase.lfxp (liberafx_cpu_particle_phase_tests)
// has two CPU systems at the root and the same two in a Spawnable Group ("start"). The game signals "loop" and "end" enter the
// root's phases, "groupLoop" and "groupEnd" the instance's. Each Update writes what its own nodes read into the size, and what the
// owner's nodes give through a Particle Input into the position: x = the phase (1, 2, 3), y = Phase Time. Spawn sets
// the life: 1000 x phase + Phase Time. The "time" systems use Phase Time only (x = 1); in the "select" systems Current
// Phase drives an Enum Select.
// CpuPhase.ids: the root's select and time system, the group, its select and time system.
internal static class PhaseFixtures
{
    private static readonly Guid PhaseType = Guid.Parse("4a94e882-39e8-4efb-92c7-180000000030");

    internal static void Write(string directory)
    {
        var (graph, ids) = Create();
        File.WriteAllBytes(Path.Combine(directory, "CpuPhase.lfxp"), SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph)));
        File.WriteAllBytes(Path.Combine(directory, "CpuPhase.ids"), ids.SelectMany(id => id.ToByteArray(bigEndian: true)).ToArray());
    }

    /// <summary>#562: the root's "select" and "time" system as they are, "cpu", and on the GPU, "gpu": phases-cpu.lfxp and phases-gpu.lfxp of --effect-node-fixtures.</summary>
    internal static void WriteBoth(string directory)
    {
        var (graph, ids) = Create();
        File.WriteAllBytes(Path.Combine(directory, "phases-cpu.lfxp"), SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph)));
        File.WriteAllText(Path.Combine(directory, "phases-cpu.txt"), $"select {ids[0]:D}\ntime {ids[1]:D}\n");
        for (var number = 0; number < 2; number++)
        {
            graph = graph with { Nodes = [.. graph.Nodes.Select(node => node.Id != ids[number] ? node : node with { Parameters = [.. node.Parameters!.Where(value => value.Id != "capacity"), Parameter("capacity", "int", 21 + number)] })] };
            _ = RunsOnTests.Switch(graph, ids[number], out graph);
        }
        File.WriteAllBytes(Path.Combine(directory, "phases-gpu.lfxp"), SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph)));
    }

    internal static (GraphSnapshot Graph, Guid[] Ids) Create()
    {
        var loop = Node("SpawnInputSignal") with { Name = "Loop" };
        var end = Node("SpawnInputSignal") with { Name = "End" };
        var (child, childSelect, childTime) = Scope(loop, end);
        var group = Node("SpawnableGroup") with { Name = "child", ChildGraph = child };
        static GraphNodeSnapshot Game(string name) => Node("InputSignal", Parameter("name", "string", name));
        var rootLoop = Game("loop");
        var rootEnd = Game("end");
        var start = Game("start");
        var groupLoop = Game("groupLoop");
        var groupEnd = Game("groupEnd");
        var (root, select, time) = Scope(rootLoop, rootEnd);
        root = root with
        {
            AutoDestroyWhenIdle = false,
            Nodes = [.. root.Nodes, group, start, groupLoop, groupEnd],
            Connections = [.. root.Connections, new(start.Id, group.Id, "spawn", "then"),
                new(groupLoop.Id, group.Id, SpawnableGroupSchema.PortId(loop.Id), "then"),
                new(groupEnd.Id, group.Id, SpawnableGroupSchema.PortId(end.Id), "then")]
        };
        return (root, [select, time, group.Id, childSelect, childTime]);
    }

    private static (GraphSnapshot Graph, Guid Select, Guid Time) Scope(GraphNodeSnapshot loop, GraphNodeSnapshot end)
    {
        var enterLoop = Node("EnterLoop");
        var enterEnd = Node("EnterEnd");
        var nodes = new List<GraphNodeSnapshot> { loop, end, enterLoop, enterEnd };
        var edges = new List<GraphConnectionSnapshot> { new(loop.Id, enterLoop.Id, "signal", "then"), new(end.Id, enterEnd.Id, "signal", "then") };
        var (select, selectInput) = System(select: true);
        var (time, timeInput) = System(select: false);
        nodes.AddRange([select, time]);
        foreach (var (system, input, number) in new[] { (select, selectInput, Phase(nodes, edges, 1)), (time, timeInput, One(nodes)) })
        {
            var seconds = Node("PhaseTime");
            var value = Node("ComposeVector3");
            nodes.AddRange([seconds, value]);
            edges.AddRange([new(number.Id, value.Id, "x", null), new(seconds.Id, value.Id, "y", null),
                new(value.Id, system.Id, CpuParticleSchema.PortId(input), "value")]);
        }
        return (new GraphSnapshot(nodes, edges), select.Id, time.Id);
    }

    private static GraphNodeSnapshot One(List<GraphNodeSnapshot> nodes)
    {
        var one = Node("Float", Parameter("value", "float", 1d));
        nodes.Add(one);
        return one;
    }

    // Current Phase as scale x 1, 2 or 3.
    private static GraphNodeSnapshot Phase(List<GraphNodeSnapshot> nodes, List<GraphConnectionSnapshot> edges, double scale)
    {
        var definition = GraphEnumBranchSchema.NodeDefinitions.Single(item => item.PortType == "Float" &&
            GraphEnumBranchSchema.TryGetSelector(item.Kind, out var type, out _, out _) && type == PhaseType);
        var select = new GraphNodeSnapshot(Guid.NewGuid(), definition.Kind, definition.Name, 0, 0, definition.PortType, definition.PortCategory);
        var phase = Node("CurrentPhase");
        nodes.AddRange([select, phase]);
        edges.Add(new(phase.Id, select.Id, "selector", "phase"));
        for (var index = 0; index < 3; ++index)
        {
            var number = Node("Float", Parameter("value", "float", scale * (index + 1)));
            nodes.Add(number);
            edges.Add(new(number.Id, select.Id, GraphEnumBranchSchema.CasePortId(index), null));
        }
        return select;
    }

    private static (GraphNodeSnapshot System, Guid Input) System(bool select)
    {
        var input = Node("CpuParticleInputVector3");
        GraphSnapshot Stage(GraphSnapshot stage, bool update)
        {
            var output = stage.Nodes.Single(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleAttributesOutput");
            string[] written = update ? ["position", "size", "velocity"] : ["life"];
            var nodes = stage.Nodes.ToList();
            var edges = stage.Connections.Where(edge => edge.TargetNodeId != output.Id || !written.Contains(edge.TargetPortId)).ToList();
            var number = select ? Phase(nodes, edges, update ? 1 : 1000) : Node("Float", Parameter("value", "float", update ? 1d : 1000d));
            if (!select) nodes.Add(number);
            var seconds = Node("PhaseTime");
            var value = Node(update ? "ComposeVector2" : "Add");
            nodes.AddRange([seconds, value]);
            edges.AddRange([new(number.Id, value.Id, update ? "x" : "a", null), new(seconds.Id, value.Id, update ? "y" : "b", null),
                new(value.Id, output.Id, update ? "size" : "life", update ? "value" : null)]);
            if (update)
            {
                nodes.Add(input);
                edges.Add(new(input.Id, output.Id, "position", null));
            }
            return stage with { Nodes = nodes.ToArray(), Connections = edges.ToArray() };
        }
        var system = Cpu();
        return (system with
        {
            Name = select ? "select" : "time",
            ChildGraph = system.ChildGraph! with
            {
                Nodes = system.ChildGraph.Nodes.Select(node => CpuParticleSchema.Name(node.Kind) switch
                {
                    "CpuParticleSpawn" => node with { ChildGraph = Stage(node.ChildGraph!, false) },
                    "CpuParticleUpdate" => node with { ChildGraph = Stage(node.ChildGraph!, true) },
                    _ => node
                }).ToArray()
            }
        }, input.Id);
    }
}
