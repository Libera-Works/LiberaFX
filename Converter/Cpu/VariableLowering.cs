using LiberaFx.Models.Graph;
using Source = LiberaFx.Converter.Cpu.CameraLoweringBuilder.Source;

namespace LiberaFx.Converter.Cpu;

/// <summary>
/// #359 variables outside particle stages (docs/design/variables.md): the Effect Graph, Spawnable Groups, Emission graphs and the
/// groups in them. A variable has one value per running effect. It becomes a logical node that holds the value for a whole step,
/// and each Set one that changes what the next step reads (LbVariableNodes.h). Both carry a Vector 4, whatever the type.
/// The Update stage of a CPU particle keeps its variables in custom channels instead (CpuParticleCompilation.Variables.cs).
/// </summary>
public static class VariableLowering
{
    private const string Space = "Variable";

    public static GraphSnapshot Lower(GraphSnapshot graph)
    {
        VariableSchema.Require(graph);
        if (!Contains(graph)) return graph;
        return LowerScope(GroupExposedItems.Materialize(graph)); // a group's own values go to its cards while the cards are there
    }

    private static bool Contains(GraphSnapshot graph) => graph.Nodes.Any(node =>
        VariableSchema.Is(node.Kind) || !CpuParticleSchema.IsStage(node.Kind) && node.ChildGraph is { } child && Contains(child));

    private static GraphSnapshot LowerScope(GraphSnapshot graph)
    {
        if (!Contains(graph)) return graph;
        var nodes = graph.Nodes.Where(node => !VariableSchema.Is(node.Kind)).Select(node =>
            node.ChildGraph is { } child && !CpuParticleSchema.IsStage(node.Kind) ? node with { ChildGraph = LowerScope(child) } : node).ToList();
        var edges = graph.Connections.ToList();
        foreach (var variable in graph.Nodes.Where(node => VariableSchema.IsDeclaration(node.Kind)))
        {
            var name = VariableSchema.NameOf(variable.Parameters, variable.Kind);
            var type = VariableSchema.TypeOf(variable.Parameters);
            var initial = VariableSchema.Numbers(variable, VariableSchema.Initial);
            Source? state = null;
            if (VariableSchema.NeedsMemory(graph, name))
            {
                var b = new CameraLoweringBuilder(Space, variable, nodes, edges);
                state = b.Op("VariableRuntimeValue", "state", ("value", Constant(b, initial)));
            }
            foreach (var use in graph.Nodes.Where(node => VariableSchema.IsUse(node.Kind) && VariableSchema.NameOf(node.Parameters, node.Kind) == name))
            {
                var b = new CameraLoweringBuilder(Space, use, nodes, edges);
                if (VariableSchema.IsSet(use.Kind)) Write(b, use, type, state, edges);
                else if (edges.Any(edge => edge.SourceNodeId == use.Id))
                    CameraLoweringBuilder.Redirect(use, new Dictionary<string, Source>
                        { [VariableSchema.Value] = Typed(b, type, state ?? Constant(b, initial)) }, edges);
            }
        }
        return graph with { Nodes = nodes.ToArray(), Connections = edges.ToArray() };
    }

    private static Source Constant(CameraLoweringBuilder b, double[] numbers) =>
        b.Op("ComposeVector4", "constant", Enumerable.Range(0, 4)
            .Select(lane => ("rgba"[lane].ToString(), b.Float($"constant{lane}", lane < numbers.Length ? numbers[lane] : 0))).ToArray());

    /// <summary>A Vector 4 as a value of the variable's type.</summary>
    internal static Source Typed(CameraLoweringBuilder b, string type, Source vector)
    {
        Source First() => b.Op("BreakVector4", "number", ("a", vector)) with { Port = "x" };
        return type switch
        {
            "Float" => First(),
            "Bool" => b.Op("LogicRuntimeBool", "bool", ("a", First())),
            "FloatX4" => vector,
            "Color" => b.Op("Vector4ToColor", "value", ("a", vector)),
            _ => b.Op("Vector4ToVector" + VariableSchema.Width(type), "value", ("a", vector))
        };
    }

    private static Source Vector(CameraLoweringBuilder b, string type, Source value)
    {
        if (type == "FloatX4") return value;
        if (type == "Color") return b.Op("ColorToVector4", "vector", ("a", value));
        if (type == "Bool") value = b.Op("BoolToFloat", "number", ("a", value));
        var width = VariableSchema.Width(type);
        var split = width == 1 ? value : b.Op("BreakVector" + width, "split", ("a", value));
        return b.Op("ComposeVector4", "vector", Enumerable.Range(0, 4).Select(lane => ("rgba"[lane].ToString(),
            lane >= width ? b.Float("zero", 0) : width == 1 ? split : split with { Port = "xyzw"[lane].ToString() })).ToArray());
    }

    // Without a place for the value the signal passes by.
    private static void Write(CameraLoweringBuilder b, GraphNodeSnapshot set, string type, Source? state, List<GraphConnectionSnapshot> edges)
    {
        var signals = edges.Where(edge => edge.TargetNodeId == set.Id && edge.TargetPortId == "signal").ToArray();
        var wire = edges.SingleOrDefault(edge => edge.TargetNodeId == set.Id && edge.TargetPortId == VariableSchema.Value);
        var next = edges.Where(edge => edge.SourceNodeId == set.Id).ToArray();
        edges.RemoveAll(edge => edge.TargetNodeId == set.Id || edge.SourceNodeId == set.Id);
        if (state is not { } variable || signals.Length == 0)
        {
            edges.AddRange(signals.SelectMany(signal => next.Select(target => signal with { TargetNodeId = target.TargetNodeId, TargetPortId = target.TargetPortId })));
            return;
        }
        var value = wire is null ? Constant(b, VariableSchema.Numbers(set, VariableSchema.Value)) : Vector(b, type, new(wire.SourceNodeId, wire.SourcePortId));
        var write = b.Op("VariableRuntimeSet", "set", ("value", value), ("variable", variable)).Node;
        edges.AddRange(signals.Select(signal => signal with { TargetNodeId = write, TargetPortId = "signal" }));
        edges.AddRange(next.Select(target => target with { SourceNodeId = write, SourcePortId = "then" }));
    }
}
