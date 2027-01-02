using System.Text.Json;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Gpu;

namespace LiberaFx.Converter.Cpu;

public sealed partial class VfxProgram
{
    private static void ValidateCurveBudget(IReadOnlyCollection<VfxCurveInstruction> curves)
    {
        if (curves.Sum(curve => curve.Keys.Length) > MaxCurveKeysTotal)
            throw new InvalidDataException("The graph contains too many F-Curve keyframes.");
    }

    private static VfxCurveInstruction CurveOf(GraphNodeSnapshot node)
    {
        if (node.Curve is null) throw new InvalidDataException($"Node '{node.Name}' has no F-Curve data.");
        var lut = CurveLutSettings.Current.For(node);
        return lut.Enabled ? new(node.Id, [], FCurveLut.Bake(node.Curve, lut.Samples, lut.Bits)) : new(node.Id, [.. FCurve.ExpandWeightedCurves(node.Curve.Keys)]);
    }

    private static IEnumerable<GraphNodeSnapshot> Flatten(GraphSnapshot graph)
    {
        foreach (var node in graph.Nodes)
        {
            yield return node;
            if (node.ChildGraph is not null && !GpuParticleEditorService.IsGpu(node.Kind) &&
                !CpuParticleSchema.HasChild(node.Kind) &&
                node.Kind != GraphNodeKind.SpawnableGroup)
                foreach (var child in Flatten(node.ChildGraph))
                    yield return child;
        }
    }

    internal static void ValidateForCompilation(GraphSnapshot graph)
    {
        // Validate shape before any schema/pin lookup can enumerate a malformed
        // Spawnable child. Do not turn null/missing collections into an empty,
        // successfully compiled effect.
        static void Shape(GraphSnapshot? current, int depth)
        {
            if (current is null || current.Nodes is null || current.Connections is null)
                throw new InvalidDataException("A graph requires non-null nodes and connections collections.");
            if (depth > 12) throw new InvalidDataException("The graph hierarchy is too deep.");
            foreach (var node in current.Nodes)
            {
                if (node is null) throw new InvalidDataException("The graph contains a null node.");
                if (node.ChildGraph is { } child) Shape(child, depth + 1);
            }
        }
        Shape(graph, 0);
        UnknownNodes.RequireNone(graph);
        TemporalValueSchema.ValidateContext(graph);
        GraphValidator.Validate(graph);
    }

    private static GraphSnapshot LowerLifecycle(GraphSnapshot graph, bool hasLife)
    {
        var starts = graph.Nodes.Where(node => node.Kind.Value is "OnStart" or "OwnerDestroy" or "OnDestroy").Select(node => node.Id).ToHashSet();
        var lives = graph.Nodes.Where(node => node.Kind.Value == "LifeTime").Select(node => node.Id).ToHashSet();
        var outputs = graph.Nodes.Where(node => SpawnableGroupSchema.IsOutput(node.Kind)).Select(node => node.Id).ToHashSet();
        var signalBoundaries = graph.Nodes.Where(node =>
            SpawnableGroupSchema.IsSignalInput(node.Kind) || SpawnableGroupSchema.IsSignalOutput(node.Kind))
            .Select(node => node.Id).ToHashSet();
        var lifetimeReads = graph.Nodes.Where(node => node.Kind.Value is "InstanceRemaining" or "InstanceNormalizedAge")
            .Select(node => node.Id).ToHashSet();
        if (!hasLife && graph.Nodes.Any(node => node.Kind.Value == "InstanceRemaining"))
            throw new InvalidDataException("Instance Remaining requires a finite Life Time; infinite remaining cannot be represented by runtime numeric nodes.");
        return graph with
        {
            Nodes = graph.Nodes.Select(node => node.Kind.Value switch
            {
                "OnStart" => node with { Kind = GraphNodeKind.Signal },
                "OwnerDestroy" => node with { Kind = GraphNodeKind.Signal },
                "OnDestroy" => node with { Kind = GraphNodeKind.Signal },
                "InstanceAge" => node with { Kind = GraphNodeKind.Time },
                "InstanceRemaining" => node with { Kind = new GraphNodeKind("LifecycleRuntimeRemaining") },
                "InstanceNormalizedAge" when hasLife => node with { Kind = new GraphNodeKind("LifecycleRuntimeNormalizedAge") },
                "InstanceNormalizedAge" => node with { Kind = GraphNodeKind.Float, Parameters =
                    [new NodeParameterSnapshot("value", "float", JsonSerializer.SerializeToElement(0d))] },
                "LifeTime" => node with { Kind = GraphNodeKind.Float, Parameters =
                    [new NodeParameterSnapshot("value", "float", node.Parameters?.SingleOrDefault(p => p.Id == "seconds")?.Value
                        ?? JsonSerializer.SerializeToElement(2d))] },
                "SpawnOutputFloat" => node with { Kind = GraphNodeKind.Float },
                "SpawnOutputBool" => node with { Kind = new GraphNodeKind("Bool") },
                "SpawnOutputVector2" => node with { Kind = GraphNodeKind.FloatX2 },
                "SpawnOutputVector3" => node with { Kind = GraphNodeKind.FloatX3 },
                "SpawnOutputVector4" => node with { Kind = GraphNodeKind.FloatX4 },
                "SpawnOutputColor" => node with { Kind = new GraphNodeKind("Color") },
                "SpawnInputSignal" or "SpawnOutputSignal" => node with { Kind = GraphNodeKind.Signal },
                _ => node.ChildGraph is { } child && node.Kind != GraphNodeKind.SpawnableGroup &&
                    !GpuParticleEditorService.IsGpu(node.Kind) ? node with { ChildGraph = LowerLifecycle(child, hasLife) } : node
            }).ToArray(),
            Connections = graph.Connections.Select(edge => edge with
            {
                SourcePortId = starts.Contains(edge.SourceNodeId) || signalBoundaries.Contains(edge.SourceNodeId) ? null :
                    hasLife && lifetimeReads.Contains(edge.SourceNodeId) ? "value" : edge.SourcePortId,
                TargetPortId = lives.Contains(edge.TargetNodeId) || outputs.Contains(edge.TargetNodeId) ? null : edge.TargetPortId
            }).ToArray()
        };
    }

    private static bool ContainsSpawnable(GraphSnapshot graph) => graph.Nodes.Any(node =>
        node.Kind == GraphNodeKind.SpawnableGroup ||
        node.ChildGraph is { } child && !GpuParticleEditorService.IsGpu(node.Kind) && ContainsSpawnable(child));

    private static IEnumerable<GraphConnectionSnapshot> graphConnections(GraphSnapshot graph, IReadOnlyList<GraphNodeSnapshot> nodes)
    {
        var ids = nodes.Select(node => node.Id).ToHashSet();
        return graph.Connections.Concat(graph.Nodes.Where(node => node.ChildGraph is not null && node.Kind != GraphNodeKind.SpawnableGroup)
            .SelectMany(node => graphConnections(node.ChildGraph!, nodes)))
            .Where(connection => ids.Contains(connection.SourceNodeId) && ids.Contains(connection.TargetNodeId));
    }

    private static int Width(string portType) => portType switch
    {
        "Float" or "Int32" or "Bool" => 1, "FloatX2" => 2, "FloatX3" => 3, "FloatX4" or "Color" or "Location" => 4,
        "Matrix3x3" => 9, "Matrix3x4" or "Matrix" => 12, "Matrix4x4" => 16,
        _ when GraphEnumBranchSchema.IsEnumPort(portType) => 1,
        _ => throw new InvalidDataException($"Port type '{portType}' is not supported by the runtime.")
    };

    private static VfxNodeValueTypes CreateValueTypes(
        VmOp op, GraphNodeSnapshot node, GraphNodeDefinition definition)
    {
        GraphValueType PortType(string? type, string description)
        {
            if (!GraphValueTypeSchema.TryGetValueType(type, out var valueType))
                throw new InvalidDataException($"Node '{node.Name}' has unsupported {description} type '{type}'.");
            return valueType;
        }

        var parameterInputs = (definition.InputPorts ?? [])
            .Where(port => definition.GetInputPortCategory(port.Id) == GraphPortCategory.Parameter)
            .ToArray();
        var parameterOutputs = (definition.OutputPorts ?? [])
            .Where(port => definition.GetOutputPortCategory(port.Id) == GraphPortCategory.Parameter)
            .ToArray();
        var outputType = definition.Runtime?.Execution == "signal" ||
            parameterOutputs.Length == 0 && definition.OutputPorts is not null
                ? GraphValueType.None
                : PortType(parameterOutputs.FirstOrDefault()?.PortType ?? node.PortType, "output");
        // Only a call has a record of its types in the package.
        var inputPortIds = op is VmOp.CallParameter or VmOp.CallSignal or VmOp.Logical ? parameterInputs.Select(port => port.Id) : [];
        var inputTypes = inputPortIds.Select(portId => PortType(definition.GetInputPortType(portId), "input")).ToArray();
        // #109: Scalability's tier values travel as two constant inputs (VfxProgram.CustomNodeCompilation); the
        // value-type record must list the same inputs as the instruction, or the native loader rejects the program.
        if (op == VmOp.CallParameter && definition.Kind.Value == "Scalability")
            inputTypes = [GraphValueType.Vector4, GraphValueType.Float];
        // #347: the number of an Emit Event's name, one constant input.
        if (CpuParticleSchema.Name(definition.Kind) == EventNames.EmitKind) // a signal node
            inputTypes = [GraphValueType.Float];
        // Ease's easing type travels as one more constant input (VfxProgram.CustomNodeCompilation), likewise.
        // #101 Point Set Count: its set index and domain travel as one constant Vector4 input.
        if (op == VmOp.CallParameter && definition.Kind.Value == "PointSetCount")
            inputTypes = [GraphValueType.Vector4];
        if (op == VmOp.CallParameter && EaseSchema.Is(definition.Kind) && !EaseSchema.HasSpeeds(node.Parameters))
            inputTypes = [.. inputTypes, GraphValueType.Float];
        if (inputTypes.Length > 16)
            throw new InvalidDataException($"Node '{node.Name}' has too many numeric inputs.");
        return new(outputType, inputTypes);
    }
}
