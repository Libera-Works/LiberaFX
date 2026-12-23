using LiberaFx.Models.Graph;
using Source = LiberaFx.Converter.Cpu.CameraLoweringBuilder.Source;

namespace LiberaFx.Converter.Cpu;

/// <summary>
/// #359: a typed value over the custom channels of a CPU particle, one Float each (a Bool is 0 or 1). Used for variables and custom
/// attributes; the types are <see cref="VariableSchema.Types"/>. <c>role</c> makes the ids of one card's nodes different.
/// </summary>
internal static class ParticleChannels
{
    /// <summary>The value of a type from its channels.</summary>
    public static Source Join(CameraLoweringBuilder b, string role, string type, IReadOnlyList<Source> lanes)
    {
        if (type == "Float") return lanes[0];
        if (type == "Bool") return b.Op("LogicRuntimeBool", role + "bool", ("a", lanes[0]));
        var vector = b.Op("ComposeVector4", role + "vector", lanes.Select((lane, index) => ("rgba"[index].ToString(), lane)).ToArray());
        return type == "FloatX4" ? vector : b.Op(type == "Color" ? "Vector4ToColor" : "Vector4ToVector" + lanes.Count, role + "value", ("a", vector));
    }

    /// <summary>The channels of a value.</summary>
    public static Source[] Split(CameraLoweringBuilder b, string role, string type, Source value)
    {
        if (type == "Color") value = b.Op("ColorToVector4", role + "vector", ("a", value));
        if (type == "Bool") value = b.Op("BoolToFloat", role + "number", ("a", value));
        var width = VariableSchema.Width(type);
        if (width == 1) return [value];
        var split = b.Node("BreakVector" + width, role + "split");
        b.Wire(value, split, "a");
        return [.. Enumerable.Range(0, width).Select(lane => new Source(split, "xyzw"[lane].ToString()))];
    }

    /// <summary>A Set card becomes a chain of channel writes on its signal; without a first channel the signal passes by.</summary>
    public static void Write(CameraLoweringBuilder b, GraphNodeSnapshot set, string type, int? slot, List<GraphConnectionSnapshot> edges)
    {
        var signals = edges.Where(edge => edge.TargetNodeId == set.Id && edge.TargetPortId == "signal").ToArray();
        var wire = edges.SingleOrDefault(edge => edge.TargetNodeId == set.Id && edge.TargetPortId == VariableSchema.Value);
        var next = edges.Where(edge => edge.SourceNodeId == set.Id).ToArray();
        edges.RemoveAll(edge => edge.TargetNodeId == set.Id || edge.SourceNodeId == set.Id);
        if (slot is not { } first || signals.Length == 0)
        {
            edges.AddRange(next.SelectMany(edge => signals.Select(signal => signal with { TargetNodeId = edge.TargetNodeId, TargetPortId = edge.TargetPortId })));
            return;
        }
        var numbers = VariableSchema.Numbers(set, VariableSchema.Value);
        var writes = numbers.Select((number, lane) => b.Node("CpuParticleCustomWrite", $"write{lane}", ("slot", "int", first + lane), ("value", "float", number))).ToArray();
        if (wire is not null)
        {
            var lanes = Split(b, "", type, new(wire.SourceNodeId, wire.SourcePortId));
            for (var lane = 0; lane < writes.Length; ++lane) b.Wire(lanes[lane], writes[lane], "value");
        }
        edges.AddRange(signals.Select(signal => signal with { TargetNodeId = writes[0], TargetPortId = "signal" }));
        for (var lane = 1; lane < writes.Length; ++lane) edges.Add(new(writes[lane - 1], writes[lane], "signal", "then"));
        edges.AddRange(next.Select(edge => edge with { SourceNodeId = writes[^1], SourcePortId = "then" }));
    }
}
