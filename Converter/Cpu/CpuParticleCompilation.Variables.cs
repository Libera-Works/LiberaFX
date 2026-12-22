using System.Text.Json;
using LiberaFx.Models.Graph;
using Source = LiberaFx.Converter.Cpu.CameraLoweringBuilder.Source;

namespace LiberaFx.Converter.Cpu;

// #359 variables in the Update stage of CPU particles (docs/design/variables.md). A variable that is set and read has hidden
// custom channels, placed after the user's, the Location's, the goals' and the render attributes', so the particle format is
// unchanged. A variable that nothing sets is its initial value, and one that nothing reads is nothing.
public static partial class CpuParticleCompilation
{
    /// <summary>
    /// Gives every variable of a stage's graph, and of the groups in it, a name of its own (its card's id), so that groups can
    /// be opened into the stage without two variables of the same name meeting. VariableSchema.Require has checked the names.
    /// </summary>
    private static GraphSnapshot ScopeVariables(GraphSnapshot graph)
    {
        var ids = graph.Nodes.Where(node => VariableSchema.IsDeclaration(node.Kind))
            .ToDictionary(node => VariableSchema.NameOf(node.Parameters, node.Kind), node => node.Id.ToString("D"), StringComparer.Ordinal);
        return graph with
        {
            Nodes = graph.Nodes.Select(node => VariableSchema.Is(node.Kind)
                ? node with { Parameters = VariableSchema.With(node.Parameters, ids[VariableSchema.NameOf(node.Parameters, node.Kind)], VariableSchema.TypeOf(node.Parameters)) }
                : node.Kind == GraphNodeKind.GraphGroup ? node with { ChildGraph = ScopeVariables(node.ChildGraph!) } : node).ToArray()
        };
    }

    /// <summary>Places the variables after <paramref name="customCount"/> and replaces their cards. Stages: Spawn, Update.</summary>
    private static GraphSnapshot[] AssignVariableSlots(GraphSnapshot[] stages, ref int customCount)
    {
        if (stages[0].Nodes.Any(node => VariableSchema.Is(node.Kind)))
            throw new InvalidDataException("A Variable belongs in the Update stage of a CPU particle: Spawn runs once, so there is no later step to remember for. " +
                "To pass a value from Spawn to another place, use an attribute.");
        var update = stages[1];
        var variables = update.Nodes.Where(node => VariableSchema.IsDeclaration(node.Kind)).ToArray();
        if (variables.Length == 0) return stages;
        var nodes = update.Nodes.Where(node => !VariableSchema.Is(node.Kind)).ToList();
        var edges = update.Connections.ToList();
        var starts = new List<(GraphNodeSnapshot Variable, int Slot, double Number)>();
        foreach (var variable in variables)
        {
            var name = variable.Id.ToString("D");
            var type = VariableSchema.TypeOf(variable.Parameters);
            var initial = VariableSchema.Numbers(variable, VariableSchema.Initial);
            int? slot = VariableSchema.NeedsMemory(update, name) ? customCount : null;
            if (slot is { } first)
            {
                customCount += initial.Length;
                // A new particle's channels are 0 already.
                starts.AddRange(initial.Select((number, lane) => (variable, first + lane, number)).Where(start => start.number != 0));
            }
            foreach (var use in update.Nodes.Where(node => VariableSchema.IsUse(node.Kind) && VariableSchema.NameOf(node.Parameters, node.Kind) == name))
            {
                var b = new CameraLoweringBuilder("Variable", use, nodes, edges);
                if (VariableSchema.IsSet(use.Kind)) WriteVariable(b, use, type, slot, edges);
                else if (edges.Any(edge => edge.SourceNodeId == use.Id))
                    CameraLoweringBuilder.Redirect(use, new Dictionary<string, Source> { [VariableSchema.Value] = ReadVariable(b, type, slot, initial) }, edges);
            }
        }
        var spawn = starts.Count == 0 ? stages[0] : StartVariables(stages[0], starts);
        return [spawn, update with { Nodes = nodes.ToArray(), Connections = edges.ToArray() }];
    }

    // The only place that says which value a Read Variable gives.
    private static Source ReadVariable(CameraLoweringBuilder b, string type, int? slot, double[] initial)
    {
        var lanes = initial.Select((number, lane) => slot is { } first
            ? new Source(b.Node("CpuParticleCustomRead", $"read{lane}", ("slot", "int", first + lane)), "value")
            : b.Float($"initial{lane}", number)).ToArray();
        if (type == "Float") return lanes[0];
        if (type == "Bool") return b.Op("LogicRuntimeBool", "bool", ("a", lanes[0]));
        var vector = b.Op("ComposeVector4", "vector", lanes.Select((lane, index) => ("rgba"[index].ToString(), lane)).ToArray());
        return type == "FloatX4" ? vector : b.Op(type == "Color" ? "Vector4ToColor" : "Vector4ToVector" + lanes.Length, "value", ("a", vector));
    }

    // A chain of channel writes on the signal; without a place the signal passes by.
    private static void WriteVariable(CameraLoweringBuilder b, GraphNodeSnapshot set, string type, int? slot, List<GraphConnectionSnapshot> edges)
    {
        var signals = edges.Where(edge => edge.TargetNodeId == set.Id && edge.TargetPortId == "signal").ToArray();
        var wire = edges.SingleOrDefault(edge => edge.TargetNodeId == set.Id && edge.TargetPortId == VariableSchema.Value);
        var next = edges.SingleOrDefault(edge => edge.SourceNodeId == set.Id);
        edges.RemoveAll(edge => edge.TargetNodeId == set.Id || edge.SourceNodeId == set.Id);
        if (slot is not { } first || signals.Length == 0)
        {
            if (next is not null) edges.AddRange(signals.Select(signal => signal with { TargetNodeId = next.TargetNodeId, TargetPortId = next.TargetPortId }));
            return;
        }
        var numbers = VariableSchema.Numbers(set, VariableSchema.Value);
        var writes = numbers.Select((number, lane) => b.Node("CpuParticleCustomWrite", $"write{lane}", ("slot", "int", first + lane), ("value", "float", number))).ToArray();
        if (wire is not null)
        {
            var value = new Source(wire.SourceNodeId, wire.SourcePortId);
            if (type == "Color") value = b.Op("ColorToVector4", "vector", ("a", value));
            if (type == "Bool") value = b.Op("BoolToFloat", "number", ("a", value));
            var split = writes.Length == 1 ? Guid.Empty : b.Node("BreakVector" + writes.Length, "split");
            if (writes.Length > 1) b.Wire(value, split, "a");
            for (var lane = 0; lane < writes.Length; ++lane) b.Wire(writes.Length == 1 ? value : new(split, "xyzw"[lane].ToString()), writes[lane], "value");
        }
        edges.AddRange(signals.Select(signal => signal with { TargetNodeId = writes[0], TargetPortId = "signal" }));
        for (var lane = 1; lane < writes.Length; ++lane) edges.Add(new(writes[lane - 1], writes[lane], "signal", "then"));
        if (next is not null) edges.Add(next with { SourceNodeId = writes[^1], SourcePortId = "then" });
    }

    /// <summary>The initial values are written first at birth, before what the author wired to Spawn's Stage Event.</summary>
    private static GraphSnapshot StartVariables(GraphSnapshot spawn, IReadOnlyList<(GraphNodeSnapshot Variable, int Slot, double Number)> starts)
    {
        var entry = spawn.Nodes.SingleOrDefault(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleStageEvent") ??
            throw new InvalidDataException("A Variable gets its initial value when a particle is born; the Spawn stage needs its Stage Event for that.");
        var definition = GraphNodeDefinition.Find(new GraphNodeKind("CpuParticleCustomWrite"))!;
        var writes = starts.Select(start => new GraphNodeSnapshot(
            new CameraLoweringBuilder("Variable", start.Variable, [], []).Id("start" + start.Slot), definition.Kind, definition.Name, entry.X, entry.Y,
            definition.PortType, definition.PortCategory, Parameters: [new("slot", "int", JsonSerializer.SerializeToElement(start.Slot)),
                new("value", "float", JsonSerializer.SerializeToElement(start.Number))])).ToArray();
        var edges = spawn.Connections.Select(edge => edge.SourceNodeId == entry.Id ? edge with { SourceNodeId = writes[^1].Id, SourcePortId = "then" } : edge).ToList();
        edges.Add(new(entry.Id, writes[0].Id, "signal", "then"));
        for (var index = 1; index < writes.Length; ++index) edges.Add(new(writes[index - 1].Id, writes[index].Id, "signal", "then"));
        return spawn with { Nodes = [.. spawn.Nodes, .. writes], Connections = edges.ToArray() };
    }
}
