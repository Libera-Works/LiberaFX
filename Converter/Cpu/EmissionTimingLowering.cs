using LiberaFx.Models.Graph;

namespace LiberaFx.Converter.Cpu;

/// <summary>
/// #346: the times on the cards Burst (Delay, Interval, Repeats) and Emitter Rate (Duration) of an Emission become the nodes that an author would
/// place by hand, so the CPU, the GPU and every engine need nothing new.
/// Burst: its Signal goes through Delays. A train of Signals is made twice as long by one Delay, so 1000 bursts take 10 to 18 Delays and not 999.
/// Emitter Rate: the rate counts while the age of the scope is not above Duration. One more Delay ends with the Duration, and a Delay that ends
/// within a frame cuts it (#562): so no step lies on both sides of the end, and the number of births is the same with any length of step.
/// </summary>
public static class EmissionTimingLowering
{
    /// <summary>The next number above 1. A rate of 30 for 2 s gives 60 births, also when the sum of its steps is 59.99999999999999.</summary>
    private const double JustAboveOne = 1.00000011920928955078125;

    public static GraphSnapshot Lower(GraphSnapshot emission)
    {
        foreach (var node in emission.Nodes) BurstTiming.Validate(node);
        if (!Contains(emission)) return emission;
        var nodes = emission.Nodes.Select(node => node.Kind == GraphNodeKind.GraphGroup && node.ChildGraph is { } child ? node with { ChildGraph = Lower(child) } : node).ToList();
        var edges = emission.Connections.ToList();
        foreach (var node in emission.Nodes)
            if (BurstTiming.Of(node) is { IsPlain: false } timing) Repeat(node, timing, nodes, edges);
            else if (BurstTiming.DurationOf(node) is > 0 and var duration) End(node, duration, nodes, edges);
        return emission with { Nodes = nodes, Connections = edges };
    }

    private static bool Contains(GraphSnapshot graph) => graph.Nodes.Any(node => BurstTiming.Of(node) is { IsPlain: false } || BurstTiming.DurationOf(node) > 0 ||
        node.Kind == GraphNodeKind.GraphGroup && node.ChildGraph is { } child && Contains(child));

    private static GraphNodeSnapshot Without(GraphNodeSnapshot node, params string[] parameters) =>
        node with { Parameters = node.Parameters?.Where(parameter => !parameters.Contains(parameter.Id)).ToArray() };

    private static void Repeat(GraphNodeSnapshot burst, BurstTiming timing, List<GraphNodeSnapshot> nodes, List<GraphConnectionSnapshot> edges)
    {
        nodes[nodes.FindIndex(node => node.Id == burst.Id)] = Without(burst, BurstTiming.Delay, BurstTiming.Interval, BurstTiming.Repeats);
        var coming = edges.Where(edge => edge.TargetNodeId == burst.Id && edge.TargetPortId == "signal").ToArray();
        if (coming.Length == 0) return;
        edges.RemoveAll(coming.Contains);
        var ids = new CameraLoweringBuilder("BurstTiming", burst, nodes, edges);
        // Where the Signals of a train come from.
        var train = coming.Select(edge => new CameraLoweringBuilder.Source(edge.SourceNodeId, edge.SourcePortId)).ToList();
        CameraLoweringBuilder.Source Later(string role, double seconds, IEnumerable<CameraLoweringBuilder.Source> signals)
        {
            var delay = ids.Node("Delay", role, ("seconds", "float", seconds));
            foreach (var signal in signals) ids.Wire(signal, delay, "signal");
            return new(delay, "then");
        }
        // One Signal goes to several places through a Sequence.
        Func<CameraLoweringBuilder.Source> Share(string role, int count, IEnumerable<CameraLoweringBuilder.Source> signals)
        {
            var sequence = ids.Node("Sequence", role, (SequenceSchema.OutputCountParameter, "int", count));
            foreach (var signal in signals) ids.Wire(signal, sequence, "signal");
            var next = 0;
            return () => new(sequence, SequenceSchema.OutputId(next++));
        }

        if (timing.DelaySeconds > 0) train = [Later("delay", timing.DelaySeconds, train)];
        var bits = Convert.ToString(timing.Count, 2);
        if (bits.Length > 1)
        {
            // From the first digit of the number on: each further one doubles the train, and a 1 adds the first Signal once more behind it.
            var first = Share("first", 1 + bits.Skip(1).Count(bit => bit == '1'), train);
            train = [first()];
            var length = 1;
            for (var index = 1; index < bits.Length; index++)
            {
                var both = Share($"train{index}", 2, train);
                train = [both(), Later($"again{index}", timing.IntervalSeconds * length, [both()])];
                length *= 2;
                if (bits[index] != '1') continue;
                train.Add(Later($"one{index}", timing.IntervalSeconds * length, [first()]));
                length++;
            }
        }
        foreach (var signal in train) ids.Wire(signal, burst.Id, "signal");
    }

    private static void End(GraphNodeSnapshot rate, double duration, List<GraphNodeSnapshot> nodes, List<GraphConnectionSnapshot> edges)
    {
        nodes[nodes.FindIndex(node => node.Id == rate.Id)] = Without(rate, BurstTiming.Duration);
        var ids = new CameraLoweringBuilder("RateDuration", rate, nodes, edges);
        ids.Wire(new(ids.Node("EmissionStart", "start"), "then"), ids.Node("Delay", "cut", ("seconds", "float", duration)), "signal");
        var goes = ids.Node("Compare", "goes", (GraphLogicalSchema.OperationParameterId, $"enum:{GraphLogicalSchema.CompareOperatorTypeId:D}", 1), ("b", "float", duration)); // less or equal
        ids.Wire(new(ids.Node("InstanceAge", "age"), "value"), goes, "a");
        var factor = ids.Op("BoolToFloat", "one", ("a", new(goes, GraphLogicalSchema.ConditionOutput)));
        var above = ids.Node("Multiply", "above", ("b", "float", JustAboveOne));
        ids.Wire(factor, above, "a");
        var now = ids.Node("Multiply", "now", ("b", "float", CameraLoweringBuilder.Number(rate, "rate")));
        ids.Wire(new(above, CameraLoweringBuilder.OutputPort("Multiply")), now, "a");
        foreach (var edge in edges.Where(edge => edge.TargetNodeId == rate.Id && edge.TargetPortId == "rate").ToArray())
        {
            edges.Remove(edge);
            edges.Add(edge with { TargetNodeId = now, TargetPortId = "b" });
        }
        ids.Wire(new(now, CameraLoweringBuilder.OutputPort("Multiply")), rate.Id, "rate");
    }
}
