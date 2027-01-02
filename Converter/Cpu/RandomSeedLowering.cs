using System.Text.Json;
using LiberaFx.Models.Graph;
using Source = LiberaFx.Converter.Cpu.CameraLoweringBuilder.Source;

namespace LiberaFx.Converter.Cpu;

/// <summary>
/// #416 (docs/design/game-seed.md §6): "Random from" of a Random node in the Spawn or Update of a CPU or GPU Particle. The particle's Seed
/// stays in the mix, so every particle has a value of its own:
/// <list type="bullet">
/// <item>Shared and Truly Random: a Random Integer beside the card makes one number of the play, which goes into the stage like a wire of the
/// author. There a second Random Integer makes the node's Seed: its Seed is the particle's (or the wire on the node), its Sample Index the number.</item>
/// <item>Always the same: the Seed comes from the Seed typed on the card and the particle's ID, so nothing of the play reaches it. With a wire
/// on Seed the wire alone decides.</item>
/// </list>
/// These are ordinary nodes, the same on the CPU and the GPU, and only for a node that chose so. Those of the Effect Graph, a Spawnable
/// Group and an Emission: <see cref="SystemSeedLowering"/>. Runs while a card on the GPU still has its stages.
/// </summary>
public static class RandomSeedLowering
{
    private const string kSpace = "RandomSeed";
    private const double kLargestSeed = (1 << 24) - 1; // exact in a 32-bit float

    public static GraphSnapshot Lower(GraphSnapshot graph)
    {
        if (!Contains(graph, false)) return graph;
        var nodes = new List<GraphNodeSnapshot>();
        var edges = graph.Connections.ToList();
        foreach (var node in graph.Nodes)
            nodes.Add(node.ChildGraph is not { } child ? node
                : CpuParticleSchema.IsContainer(node.Kind) ? Card(node, nodes, edges) : node with { ChildGraph = Lower(child) });
        return graph with { Nodes = nodes.ToArray(), Connections = edges.ToArray() };
    }

    private static bool Chose(GraphNodeSnapshot node) => ParticleRandomLowering.IsRandom(node.Kind) && SystemSeedSetting.OfRandom(node) != SystemSeedSource.Effect;

    private static bool Contains(GraphSnapshot graph, bool inStage) => graph.Nodes.Any(node =>
        inStage && Chose(node) || node.ChildGraph is { } child && Contains(child, inStage || CpuParticleSchema.IsStage(node.Kind)));

    private static GraphNodeSnapshot Card(GraphNodeSnapshot card, List<GraphNodeSnapshot> beside, List<GraphConnectionSnapshot> wires) => card with
    {
        ChildGraph = card.ChildGraph! with
        {
            Nodes = card.ChildGraph.Nodes.Select(stage => CpuParticleSchema.IsStage(stage.Kind) && stage.ChildGraph is { } graph && Contains(graph, true)
                ? stage with { ChildGraph = Stage(card, stage, graph, beside, wires) } : stage).ToArray()
        }
    };

    private static GraphSnapshot Stage(GraphNodeSnapshot card, GraphNodeSnapshot stage, GraphSnapshot graph, List<GraphNodeSnapshot> beside, List<GraphConnectionSnapshot> wires)
    {
        // A number of the play gets into a stage, not into a group in it.
        if (!graph.Nodes.Any(Chose) || graph.Nodes.Any(node => node.Kind == GraphNodeKind.GraphGroup && Contains(node.ChildGraph!, true)))
            graph = GroupBoundaryLowering.Lower(CpuParticleCompilation.ScopeVariables(RerouteLowering.Lower(graph)));
        var nodes = graph.Nodes.ToList();
        var edges = graph.Connections.ToList();
        var shared = new CameraLoweringBuilder(kSpace, stage, nodes, edges);
        Source Particle(string port) => new(shared.Node("CpuParticleAttributesInput", "particle"), port);
        foreach (var random in graph.Nodes.Where(Chose))
        {
            var source = SystemSeedSetting.OfRandom(random);
            var wire = edges.FindIndex(edge => edge.TargetNodeId == random.Id && edge.TargetPortId == "seed");
            var changed = SystemSeedLowering.Unset(random);
            // The Seed gets a wire now, and only without one does a node take its Sample Index from its id.
            if (ParticleRandomLowering.HasAutomaticSampleIndex(graph, random))
                changed = ParticleRandomLowering.WithSampleIndex(changed, ParticleRandomLowering.AutomaticSampleIndex(random.Id));
            nodes[nodes.FindIndex(node => node.Id == random.Id)] = changed;
            if (source == SystemSeedSource.Fixed)
            {
                if (wire < 0)
                    shared.Wire(Mix(shared, "always", shared.Float("system", CameraLoweringBuilder.Number(card, "seed")), Particle("id")), random.Id, "seed");
                continue;
            }
            var number = Number(card, stage, source, shared, beside, wires);
            var mixed = wire < 0 ? Mix(shared, "mixed" + source, Particle("seed"), number)
                : Mix(new CameraLoweringBuilder(kSpace, random, nodes, edges), "mixed", new(edges[wire].SourceNodeId, edges[wire].SourcePortId), number);
            if (wire >= 0) edges.RemoveAt(edges.FindIndex(edge => edge.TargetNodeId == random.Id && edge.TargetPortId == "seed"));
            shared.Wire(mixed, random.Id, "seed");
        }
        return graph with { Nodes = nodes.ToArray(), Connections = edges.ToArray() };
    }

    private static Source Mix(CameraLoweringBuilder b, string role, Source seed, Source sample)
    {
        var id = b.Node("RandomInt", role, ("min", "float", 0d), ("max", "float", kLargestSeed));
        return b.Wired(id, "RandomInt", ("seed", seed), ("sampleIndex", sample));
    }

    /// <summary>The input of the stage that carries the number of the play, wired to the node beside the card that makes it.</summary>
    private static Source Number(GraphNodeSnapshot card, GraphNodeSnapshot stage, SystemSeedSource source, CameraLoweringBuilder inside,
        List<GraphNodeSnapshot> beside, List<GraphConnectionSnapshot> wires)
    {
        var outside = new CameraLoweringBuilder(kSpace, card, beside, wires);
        var made = outside.Node("RandomInt", "number" + source, ("sampleIndex", "float", 1d), ("min", "float", 0d), ("max", "float", kLargestSeed),
            ("nodeSeed", "float", SystemSeedLowering.Mark(source)));
        var input = inside.Named("CpuParticleInputFloat", "input" + source, "Random from");
        var port = CpuParticleSchema.PortId(input);
        if (!wires.Any(edge => edge.TargetNodeId == card.Id && edge.TargetPortId == port))
            outside.Wire(new(made, CameraLoweringBuilder.OutputPort("RandomInt")), card.Id, port);
        return new(input, CameraLoweringBuilder.OutputPort("CpuParticleInputFloat"));
    }
}
