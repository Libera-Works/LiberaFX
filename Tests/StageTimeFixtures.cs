using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;
using static LiberaFx.Tests.FinishFixtures;

namespace LiberaFx.Tests;

// #389: Time in a CPU particle stage is the time of the effect or Spawnable instance, not the particle's age.
// CpuStageTime.lfxp (liberafx_cpu_particle_stage_time_tests) has the same systems at the root and in a Spawnable Group that
// the game Signal "start" starts. Each stage writes what its own nodes read; a Particle Input gives what the owner's nodes read:
//   "time"      size = (Time, F-Curve without a wire), color = (Instance Age, its real output, Effect Age); position = the owner's
//               (Time, F-Curve, Instance Age real); Spawn sets the life to 1000 + Time.
//   "rate"      size.x = Emitter Rate 60 in the particle's graph, which counts its own seconds.
// CpuStageTime.ids: the root's time and rate system, the group, its time and rate system.
internal static class StageTimeFixtures
{
    internal static void Write(string directory)
    {
        var (graph, ids) = Create();
        File.WriteAllBytes(Path.Combine(directory, "CpuStageTime.lfxp"), SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph)));
        File.WriteAllBytes(Path.Combine(directory, "CpuStageTime.ids"), ids.SelectMany(id => id.ToByteArray(bigEndian: true)).ToArray());
    }

    internal static (GraphSnapshot Graph, Guid[] Ids) Create()
    {
        var (child, childIds) = Scope();
        var group = Node("SpawnableGroup") with { Name = "child", ChildGraph = child };
        var start = Node("InputSignal", Parameter("name", "string", "start"));
        var (root, ids) = Scope();
        return (root with
        {
            AutoDestroyWhenIdle = false,
            Nodes = [.. root.Nodes, group, start],
            Connections = [.. root.Connections, new(start.Id, group.Id, "spawn", "then")]
        }, [.. ids, group.Id, .. childIds]);
    }

    private static (GraphSnapshot Graph, Guid[] Ids) Scope()
    {
        var nodes = new List<GraphNodeSnapshot>();
        var edges = new List<GraphConnectionSnapshot>();
        var ids = new List<Guid>();
        foreach (var name in new[] { "time", "rate" })
        {
            var (system, input) = System(name);
            var value = Node("ComposeVector3");
            nodes.AddRange([system, value]);
            ids.Add(system.Id);
            Read(nodes, edges, "Time", null, value.Id, "x");
            Read(nodes, edges, "FloatFCurve", null, value.Id, "y");
            Read(nodes, edges, "InstanceAge", "real", value.Id, "z");
            edges.Add(new(value.Id, system.Id, CpuParticleSchema.PortId(input), "value"));
        }
        return (new GraphSnapshot(nodes, edges), ids.ToArray());
    }

    private static void Read(List<GraphNodeSnapshot> nodes, List<GraphConnectionSnapshot> edges, string kind, string? output, Guid target, string port)
    {
        var node = kind == "FloatFCurve" ? Curve() : Node(kind);
        nodes.Add(node);
        edges.Add(new(node.Id, target, port, output ?? node.OutputPortId()));
    }

    private static string? OutputPortId(this GraphNodeSnapshot node) => GraphNodeDefinition.Find(node.Kind)!.OutputPorts?.FirstOrDefault()?.Id;

    // 10 + the time, to 4 s.
    private static GraphNodeSnapshot Curve() => Node("FloatFCurve") with
    {
        Curve = new FCurveSnapshot([new(Guid.NewGuid(), 0, 10, 0, 0, CurveInterpolation.Linear), new(Guid.NewGuid(), 4, 14, 0, 0, CurveInterpolation.Linear)])
    };

    private static (GraphNodeSnapshot System, Guid Input) System(string name)
    {
        var input = Node("CpuParticleInputVector3");
        GraphSnapshot Stage(GraphSnapshot stage, bool update)
        {
            var output = stage.Nodes.Single(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleAttributesOutput");
            string[] written = update ? ["position", "size", "color"] : ["life"];
            var nodes = stage.Nodes.ToList();
            var edges = stage.Connections.Where(edge => edge.TargetNodeId != output.Id || !written.Contains(edge.TargetPortId)).ToList();
            if (!update)
            {
                var life = Node("Add", Parameter("b", "float", 1000d));
                nodes.Add(life);
                if (name == "time") Read(nodes, edges, "Time", null, life.Id, "a");
                edges.Add(new(life.Id, output.Id, "life", life.OutputPortId()));
                return stage with { Nodes = nodes.ToArray(), Connections = edges.ToArray() };
            }
            var size = Node("ComposeVector2");
            nodes.AddRange([input, size]);
            edges.AddRange([new(input.Id, output.Id, "position", input.OutputPortId()), new(size.Id, output.Id, "size", "value")]);
            if (name == "rate")
            {
                var rate = Node("EmitterRate", Parameter("rate", "float", 60d));
                nodes.Add(rate);
                edges.Add(new(rate.Id, size.Id, "x", rate.OutputPortId()));
            }
            else
            {
                var color = Node("ComposeVector4");
                var toColor = Node("Vector4ToColor");
                nodes.AddRange([color, toColor]);
                edges.AddRange([new(color.Id, toColor.Id, "a", "value"), new(toColor.Id, output.Id, "color", toColor.OutputPortId())]);
                Read(nodes, edges, "Time", null, size.Id, "x");
                Read(nodes, edges, "FloatFCurve", null, size.Id, "y");
                Read(nodes, edges, "InstanceAge", null, color.Id, "r");
                Read(nodes, edges, "InstanceAge", "real", color.Id, "g");
                Read(nodes, edges, "EffectAge", null, color.Id, "b");
            }
            return stage with { Nodes = nodes.ToArray(), Connections = edges.ToArray() };
        }
        var system = Cpu();
        return (system with
        {
            Name = name,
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
