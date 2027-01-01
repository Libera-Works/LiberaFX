using LiberaFx.Models.Graph;
using Source = LiberaFx.Converter.Cpu.CameraLoweringBuilder.Source;

namespace LiberaFx.Converter.Cpu;

/// <summary>
/// #347: two cards for "K particles for each event" (docs/design/event-points.md) become the nodes that an author would place by hand, before
/// anything compiles, so the CPU, the GPU and every engine need nothing new.
/// Burst per Event (Emission): Point Set Count (Events so far) × K.
/// Event of Particle (Spawn): Floor((Spawn Index + 0.5) ÷ K) is the number of the event, Point Set Sample (Vertex, Clamp) its place, and the rest of
/// Spawn Index the number in the burst. K is that of the Burst per Event in the same particle. The half keeps the quotient away from a whole
/// number: a graphics card may divide 140 × 7 by 140 to just below 7. It is right up to 1.6 million births in one step; a card has at most 1 million.
/// </summary>
public static class EventBurstLowering
{
    public const string BurstKind = "BurstPerEvent", ParticleKind = "EventOfParticle";
    public const string PointSet = "pointSet", PerEvent = "perEvent";
    public const string Location = "location", Number = "event", Place = "place", Part = "part";
    /// <summary>The same as on the GPU (GpuEventSpawnLowering.MaximumPerEvent).</summary>
    public const int MaximumPerEvent = 1024;

    public static bool IsNode(GraphNodeKind kind) => kind.Value is BurstKind or ParticleKind;

    public static GraphSnapshot Lower(GraphSnapshot graph)
    {
        if (!Contains(graph)) return graph;
        return graph with { Nodes = [.. graph.Nodes.Select(node => node.ChildGraph is not { } child ? node
            : node with { ChildGraph = ParticleEmission.IsContainer(node.Kind) ? LowerParticle(child, node.Name) : Lower(child) })] };
    }

    /// <summary>The graph inside a CPU or GPU Particle, with its Emission and its stages or groups.</summary>
    public static GraphSnapshot LowerParticle(GraphSnapshot particle, string name)
    {
        if (!Contains(particle)) return particle;
        var bursts = ParticleEmission.Stage(particle)?.ChildGraph is { } emission ? All(emission).Where(node => node.Kind.Value == BurstKind).ToArray() : [];
        foreach (var burst in bursts) _ = Count(burst);
        return Rewrite(particle, name, bursts);
    }

    private static IEnumerable<GraphNodeSnapshot> All(GraphSnapshot graph) =>
        graph.Nodes.SelectMany(node => node.ChildGraph is { } child ? All(child).Prepend(node) : [node]);

    private static bool Contains(GraphSnapshot graph) => All(graph).Any(node => IsNode(node.Kind));

    private static string Set(GraphNodeSnapshot node) => TopologyLayer.Text(node, PointSet).Trim() is { Length: > 0 } set ? set
        : throw new InvalidDataException($"'{node.Name}' has no Point Set. Choose one that holds Event Points.");

    private static double Count(GraphNodeSnapshot burst)
    {
        var count = CameraLoweringBuilder.Number(burst, PerEvent);
        return count >= 1 && count <= MaximumPerEvent && Math.Floor(count) == count ? count
            : throw new InvalidDataException($"'{burst.Name}': Particles per event must be a whole number from 1 to {MaximumPerEvent}.");
    }

    private static GraphSnapshot Rewrite(GraphSnapshot graph, string particle, GraphNodeSnapshot[] bursts)
    {
        if (!Contains(graph)) return graph;
        var nodes = graph.Nodes.Where(node => !IsNode(node.Kind))
            .Select(node => node.ChildGraph is { } child ? node with { ChildGraph = Rewrite(child, particle, bursts) } : node).ToList();
        var edges = graph.Connections.ToList();
        foreach (var node in graph.Nodes)
            if (node.Kind.Value == BurstKind) Burst(node, nodes, edges);
            else if (node.Kind.Value == ParticleKind) Particle(node, particle, bursts, nodes, edges);
        return graph with { Nodes = nodes, Connections = edges };
    }

    private static void Burst(GraphNodeSnapshot node, List<GraphNodeSnapshot> nodes, List<GraphConnectionSnapshot> edges)
    {
        var ids = new CameraLoweringBuilder("BurstPerEvent", node, nodes, edges);
        var events = ids.Named(PointSetCountBinding.Kind, "events", node.Name, (PointSet, "string", Set(node)), ("domain", "string", "events"));
        var total = ids.Named("Multiply", "total", node.Name, ("b", "float", Count(node)));
        ids.Wire(new(events, "value"), total, "a");
        CameraLoweringBuilder.Redirect(node, new Dictionary<string, Source> { ["value"] = new(total, CameraLoweringBuilder.OutputPort("Multiply")) }, edges);
    }

    private static void Particle(GraphNodeSnapshot node, string particle, GraphNodeSnapshot[] bursts, List<GraphNodeSnapshot> nodes, List<GraphConnectionSnapshot> edges)
    {
        var set = Set(node);
        // The births of a step are in one row. With two of these cards in an Emission nothing says where the events of the second begin.
        if (bursts.Length != 1 || Set(bursts[0]) != set)
            throw new InvalidDataException(bursts.Length > 1
                ? $"'{node.Name}': the Emission of '{particle}' has {bursts.Length} Burst per Event cards, so the event of a particle is not known. Use a Particle card for each."
                : $"'{node.Name}' reads the events of '{set}', but the Emission of '{particle}' has no Burst per Event for them. Add one, with the same Point Set.");
        var count = Count(bursts[0]);
        var ids = new CameraLoweringBuilder("EventOfParticle", node, nodes, edges);
        Source With(string kind, string role, Source a, double b)
        {
            var id = ids.Node(kind, role, ("b", "float", b));
            ids.Wire(a, id, "a");
            return new(id, CameraLoweringBuilder.OutputPort(kind));
        }
        var index = new Source(ids.Node("CpuParticleSpawnIndex", "index"), "value");
        var number = index;
        if (count > 1)
        {
            var floor = ids.Node("Floor", "event");
            ids.Wire(With("Divide", "quotient", With("Add", "half", index, .5), count), floor, "a");
            number = new(floor, CameraLoweringBuilder.OutputPort("Floor"));
        }
        var read = edges.Where(edge => edge.SourceNodeId == node.Id).Select(edge => edge.SourcePortId ?? Location).ToHashSet(StringComparer.Ordinal);
        var outputs = new Dictionary<string, Source> { [Location] = default, [Number] = number };
        if (read.Contains(Location))
        {
            var sample = ids.Named("PointSetSample", "sample", node.Name, (PointSet, "string", set), ("domain", "string", "vertex"), ("indexMode", "string", "clamp"));
            ids.Wire(number, sample, "index");
            outputs[Location] = new(sample, "location");
        }
        if (read.Contains(Place) || read.Contains(Part))
        {
            if (count > 1)
            {
                outputs[Place] = ids.Op("Subtract", "place", ("a", index), ("b", With("Multiply", "before", number, count)));
                outputs[Part] = With("Divide", "part", outputs[Place], count - 1);
            }
            else outputs[Place] = outputs[Part] = ids.Float("none", 0);
        }
        CameraLoweringBuilder.Redirect(node, outputs, edges);
    }
}
