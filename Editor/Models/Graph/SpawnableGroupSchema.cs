namespace LiberaFx.Models.Graph;

public static class SpawnableGroupSchema
{
    public const int MaxInputLanes = 256;
    public static int InputWidth(string portType) => portType switch
    {
        "Float" or "Bool" => 1,
        "FloatX2" => 2,
        "FloatX3" => 3,
        "FloatX4" or "Color" => 4,
        // Compiled as four Vector4 rows (SpawnInputMatrixLowering).
        "Matrix" => 16,
        _ => throw new InvalidDataException($"Spawn input type '{portType}' is not supported.")
    };
    public static bool IsInput(GraphNodeKind kind) => kind.Value is
        "SpawnInputFloat" or "SpawnInputBool" or "SpawnInputVector2" or "SpawnInputVector3" or "SpawnInputVector4" or "SpawnInputColor" or
        SpawnInputMatrixLowering.KindName;
    public static bool IsSignalInput(GraphNodeKind kind) => kind.Value == "SpawnInputSignal";
    public static bool IsSignalOutput(GraphNodeKind kind) => kind.Value == "SpawnOutputSignal";
    public static bool IsLive(GraphNodeSnapshot input)
    {
        var mode = input.Parameters?.SingleOrDefault(parameter => parameter.Id == "bindingMode")?.Value;
        if (mode is null) return false;
        if (mode.Value.ValueKind != System.Text.Json.JsonValueKind.Number ||
            !mode.Value.TryGetInt32(out var value) || value is not (0 or 1))
            throw new InvalidDataException("Spawn input binding mode must be CaptureAtSpawn or Live.");
        return value == 1;
    }
    public static string PortId(Guid id) => "p_" + id.ToString("N");
    public static bool IsOutput(GraphNodeKind kind) => kind.Value is
        "SpawnOutputFloat" or "SpawnOutputBool" or "SpawnOutputVector2" or "SpawnOutputVector3" or
        "SpawnOutputVector4" or "SpawnOutputColor" or SpawnInputMatrixLowering.OutputKindName;
    public static string OutputPortId(Guid id) => "o_" + id.ToString("N");

    public static string? RemapPort(GraphNodeSnapshot original, GraphSnapshot? clone, string? port)
    {
        if (port?.StartsWith("emission:", StringComparison.Ordinal) == true)
            return ParticleEmission.RemapPort(original, clone, port);
        if (ParticleEmission.IsStage(original.Kind)) return GroupBoundarySchema.RemapPort(original, clone, port);
        if ((CpuParticleSchema.IsContainer(original.Kind) || DirectDrawSchema.IsNode(original.Kind) || GraphLayers.IsParticle(original.Kind)) &&
            original.ChildGraph is { } originalChild && clone is not null)
        {
            var oldBoundaries = CpuParticleSchema.Boundaries(originalChild).ToArray();
            var newBoundaries = CpuParticleSchema.Boundaries(clone).ToArray();
            for (var index = 0; index < oldBoundaries.Length; index++)
            {
                if (CpuParticleSchema.PortId(oldBoundaries[index].Id) == port)
                {
                    return CpuParticleSchema.PortId(newBoundaries[index].Id);
                }
            }
            // A Direct Draw's Ribbon card pin is the card's own id, with the name of the value after it for Width, Tint or a material
            // parameter: the clone keeps the node order.
            if (originalChild.Nodes.Count == clone.Nodes.Count)
                for (var index = 0; index < originalChild.Nodes.Count; index++)
                {
                    var pin = CpuParticleSchema.PortId(originalChild.Nodes[index].Id);
                    if (port == pin || port?.StartsWith(pin + ":", StringComparison.Ordinal) == true)
                        return CpuParticleSchema.PortId(clone.Nodes[index].Id) + port[pin.Length..];
                }
            return port;
        }
        if (ProceduralGraph.IsOwner(original.Kind))
        {
            if (original.ChildGraph is not { } stages || clone is null ||
                !ProceduralResourceSchema.TryParseScalarPort(port, out var stage, out var value)) return port;
            if (stages.Nodes.Count != clone.Nodes.Count)
                throw new InvalidDataException("A cloned procedural graph must preserve its node order.");
            for (var index = 0; index < stages.Nodes.Count; index++)
                if (stages.Nodes[index].Id == stage) return ProceduralResourceSchema.ScalarPort(clone.Nodes[index].Id, value);
            return port;
        }
        if (original.Kind == GraphNodeKind.GraphGroup)
            return GroupBoundarySchema.RemapPort(original, clone, port);
        if (original.Kind != GraphNodeKind.SpawnableGroup || original.ChildGraph is null || clone is null || port is null)
            return port;
        if (original.ChildGraph.Nodes.Count != clone.Nodes.Count)
            throw new InvalidDataException("A cloned group must preserve its boundary node order.");
        for (var index = 0; index < original.ChildGraph.Nodes.Count; index++)
        {
            var oldNode = original.ChildGraph.Nodes[index];
            var newNode = clone.Nodes[index];
            if ((IsInput(oldNode.Kind) || IsSignalInput(oldNode.Kind)) && PortId(oldNode.Id) == port)
                return PortId(newNode.Id);
            if ((IsOutput(oldNode.Kind) || IsSignalOutput(oldNode.Kind)) && OutputPortId(oldNode.Id) == port)
                return OutputPortId(newNode.Id);
        }
        return port;
    }

    /// <summary>#515 (docs/design/effect-node.md): while the Bool on this pin is true, the instances of the group stand still.</summary>
    public const string PausedPortId = "paused";

    /// <param name="parameters">Those of the node. Only a model that the converter gave inputs of its own needs them (GeometryRules).</param>
    public static GraphNodeDefinition Effective(GraphNodeDefinition definition, GraphSnapshot? child, IReadOnlyList<NodeParameterSnapshot>? parameters = null)
    {
        if (CpuParticleSchema.IsContainer(definition.Kind) || DirectDrawSchema.IsNode(definition.Kind) || GraphLayers.IsParticle(definition.Kind))
        {
            return CpuParticleSchema.Effective(definition, child);
        }
        if (ProceduralGraph.IsOwner(definition.Kind)) return ProceduralResourceSchema.Effective(definition, parameters, child);
        if (LiberaFx.Services.Gpu.GpuParticleEditorService.IsGpu(definition.Kind)) return ParticleEmission.Effective(definition, child);
        if (definition.Kind != GraphNodeKind.SpawnableGroup || child is null) return definition;
        // #262: an Effect node's copy keeps its own Matrix pin as its instance matrix, so it has no Instance Matrix pin.
        var inputs = new List<GraphInputPortDefinition>((definition.InputPorts ?? []).Where(port =>
            port.Id != InstanceMatrixLowering.PortId || EffectNodeSchema.MatrixInput(child) is null));
        foreach (var node in child.Nodes.Where(node => IsInput(node.Kind)))
        {
            var inputDefinition = GraphNodeDefinition.Find(node.Kind)!;
            // A Matrix input has no default value: unconnected, it is identity.
            var value = node.Parameters?.FirstOrDefault(item => item.Id == "value")?.Value
                ?? inputDefinition.Parameters.SingleOrDefault(item => item.Id == "value")?.DefaultValue;
            inputs.Add(new GraphInputPortDefinition(PortId(node.Id), node.Name, node.PortType,
                GraphPortCategory.Parameter, value));
        }
        foreach (var node in child.Nodes.Where(node => IsSignalInput(node.Kind)))
            inputs.Add(new GraphInputPortDefinition(PortId(node.Id), node.Name, "Signal", GraphPortCategory.Signal));
        var outputs = new List<GraphOutputPortDefinition>(definition.OutputPorts ?? []);
        foreach (var node in child.Nodes.Where(node => IsOutput(node.Kind)))
            outputs.Add(new GraphOutputPortDefinition(OutputPortId(node.Id), node.Name,
                node.PortType, GraphPortCategory.Parameter));
        foreach (var node in child.Nodes.Where(node => IsSignalOutput(node.Kind)))
            outputs.Add(new GraphOutputPortDefinition(OutputPortId(node.Id), node.Name, "Signal", GraphPortCategory.Signal));
        return definition with { InputPorts = inputs.AsReadOnly(), OutputPorts = outputs.AsReadOnly() };
    }
}
