using System.Text.Json;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Gpu;

namespace LiberaFx.Models.Graph;

public static class GraphValidator
{
    public static void Validate(GraphSnapshot snapshot)
    {
        snapshot = UnknownNodes.WithoutUnread(snapshot);
        var nodeIds = new HashSet<Guid>();
        Validate(snapshot, nodeIds, 0);
        ValidateTopologyIdentities(snapshot, nodeIds);
        GraphLayers.Validate(snapshot);
    }

    public static void ValidateDocument(GraphSnapshot snapshot)
    {
        snapshot = UnknownNodes.WithoutUnread(snapshot);
        var nodeIds = new HashSet<Guid>();
        Validate(snapshot, nodeIds, 0, false, null, true);
        ValidateTopologyIdentities(snapshot, nodeIds);
        GraphLayers.Validate(snapshot);
        CpuParticleSchema.ValidateContext(snapshot);
        RenderGraphSchema.ValidateLocations(snapshot);
        ParticleEmission.Validate(snapshot);
        TemporalValueSchema.ValidateContext(snapshot);
    }

    private static void ValidateTopologyIdentities(GraphSnapshot snapshot, HashSet<Guid> nodeIds)
    {
        var topologyIds = new HashSet<Guid>();
        void CheckTopologyIds(GraphSnapshot scope)
        {
            foreach (var node in scope.Nodes)
            {
                var draftId = ParticleTopology.IsContainer(node.Kind) ? ParticleTopology.Read(node.Parameters)?.TopologyId : null;
                if (draftId is { } topologyId && topologyId != Guid.Empty &&
                        (nodeIds.Contains(topologyId) || !topologyIds.Add(topologyId)))
                        throw new InvalidDataException("Particle topology identities must be unique within the document.");
                if (node.ChildGraph is { } child) CheckTopologyIds(child);
            }
        }
        CheckTopologyIds(snapshot);
    }

    /// <summary>Checks a graph that is not in the document yet. <paramref name="parent"/>: the kind of node it will be
    /// inside; some nodes, like Owner Matrix, belong only inside certain kinds.</summary>
    public static void Validate(GraphSnapshot snapshot, HashSet<Guid> allIds, int depth, GraphNodeKind? parent = null) =>
        Validate(UnknownNodes.WithoutUnread(snapshot), allIds, depth, false, parent, false);

    private static void Validate(GraphSnapshot snapshot, HashSet<Guid> allIds, int depth, bool insideSpawnable,
        GraphNodeKind? parentKind, bool isDocumentRoot)
    {
        if (depth > 12) throw new InvalidDataException("The graph hierarchy is too deep.");
        ArgumentNullException.ThrowIfNull(snapshot);
        ArgumentNullException.ThrowIfNull(snapshot.Nodes);
        ArgumentNullException.ThrowIfNull(snapshot.Connections);
        GroupExposedItems.Validate(snapshot.ExposedItems);
        GroupPlaces.Validate(snapshot);
        if (isDocumentRoot && snapshot.ExposedItems is { Count: > 0 })
            throw new InvalidDataException("Exposed items must belong to a group.");
        var definitions = GraphNodeDefinition.ByKind;
        var nodes = new Dictionary<Guid, GraphNodeSnapshot>();
        var effectiveDefinitions = new Dictionary<Guid, GraphNodeDefinition>();
        foreach (var node in snapshot.Nodes)
        {
            // Game I/O, Current Camera and Owner Matrix may sit in any Graph Group or Spawnable Group; compilation gives them
            // their root ports (InnerGameIoLowering, OwnerMatrixLowering). Owner Matrix also beside what it places (GraphLayers.TakesOwnerMatrix).
            if (node is not null && GameIoSchema.IsNode(node.Kind) && !GameIoSchema.IsInstanceNode(node.Kind) && depth != 0 &&
                !InnerGameIoLowering.IsPlace(parentKind) && !(OwnerMatrixLowering.IsNode(node.Kind) && GraphLayers.TakesOwnerMatrix(parentKind)))
                throw new InvalidDataException($"'{node.Name}' must be directly in the effect graph, a Graph Group or a Spawnable Group. Place it there and wire its value in.");
            if (node is not null && GameIoSchema.IsInstanceNode(node.Kind) &&
                (isDocumentRoot || depth != 0 && parentKind != GraphNodeKind.SpawnableGroup))
                throw new InvalidDataException("Instance Game I/O nodes must be directly inside a Spawnable Group.");
            if (node is not null && (isDocumentRoot || parentKind is not null && parentKind != GraphNodeKind.GraphGroup && !ParticleEmission.IsStage(parentKind.Value)) &&
                (GroupBoundarySchema.IsInput(node.Kind) || GroupBoundarySchema.IsOutput(node.Kind)))
                throw new InvalidDataException("Group boundary nodes must be directly inside a Graph Group.");
            if (node is not null && node.PortType == "Signal" && CpuParticleSchema.IsConstraintCard(node.Kind))
                throw new InvalidDataException($"'{node.Name}' was saved in a particle's Update stage. It cannot be read any more: " +
                    "delete it there, and make the constraint again in a Constraint card of the particle's Connect.");
            if (node is null || node.Id == Guid.Empty || !allIds.Add(node.Id) ||
                string.IsNullOrWhiteSpace(node.Name) || !double.IsFinite(node.X) || !double.IsFinite(node.Y) ||
                !definitions.TryGetValue(node.Kind, out var definition) ||
                (node.IsPolymorphic && !GraphPolymorphism.TryFamily(node.Kind, out _)) ||
                // An unknown node's definition is a guess from its wires; inside a group it keeps the type it was saved with.
                (node.PortType != definition.PortType || node.PortCategory != definition.PortCategory) && !UnknownNodes.IsUnknown(definition) ||
                (node.Kind == GraphNodeKind.FloatFCurve) != (node.Curve is not null) ||
                ((node.Kind == GraphNodeKind.GraphGroup || node.Kind == GraphNodeKind.SpawnableGroup ||
                 CpuParticleSchema.HasChild(node.Kind) || GraphLayers.IsHidden(node.Kind)) != (node.ChildGraph is not null) &&
                    !(GpuParticleEditorService.IsGpu(node.Kind) && node.ChildGraph is not null) &&
                    // #117: an unknown node keeps whatever child graph it was saved with.
                    !UnknownNodes.IsUnknown(definition)) ||
                (node.GroupAsset is not null &&
                 (node.Kind != GraphNodeKind.GraphGroup && node.Kind != GraphNodeKind.SpawnableGroup || node.GroupAsset.Id == Guid.Empty || node.GroupAsset.Revision < 1)) ||
                !nodes.TryAdd(node.Id, node))
                throw new InvalidDataException(node is null ? "The project contains an invalid graph node." :
                    $"The project contains an invalid graph node ({node.Kind.Value} \"{node.Name}\").");
            if (node.Curve is not null) FCurve.Validate(node.Curve);
            SignalTimeline.Validate(node.Kind, node.SignalKeys);
            if (node.GroupOverrides is not null && node.ChildGraph is null)
                throw new InvalidDataException("Only a group can have instance values.");
            GroupExposedItems.ValidateOverrides(node.GroupOverrides);
            if (node.KindDomain == "GpuParticle" && node.Parameters?.Any(p =>
                    p is not null && p.Id == Services.Gpu.GpuParticleEditorService.ParameterId &&
                    (p.Type != "gpuState" || !Services.Gpu.GpuParticleEditorService.IsStateValue(p.Value))) == true)
                throw new InvalidDataException(node.Parameters
                    .Where(p => p?.Id == Services.Gpu.GpuParticleEditorService.ParameterId)
                    .Select(p => Services.Gpu.GpuParticleEditorService.OperatorProblem(p.Value)).FirstOrDefault(p => p is not null) is { } problem
                        ? $"{GpuParticleEditorService.Title(node.Kind, node.Name, node.Id)}: {problem}"
                        : "The GPU workspace parameter has an invalid type or authoring shape.");
            if (node.Parameters is { } parameters)
            {
                if (ParameterProblem(definition, parameters) is { } wrong)
                    throw new InvalidDataException($"The project contains invalid node parameters: '{node.Name}' ({node.Kind.Value}, {node.Id:D}) {wrong}.");
                if (parameters.Any(parameter =>
                        parameter.Type == ParticleTopology.ParameterType &&
                            (!ParticleTopology.IsContainer(node.Kind) || parameter.Id != ParticleTopology.ParameterId) ||
                        ParticleTopology.IsContainer(node.Kind) && parameter.Id == ParticleTopology.ParameterId &&
                            parameter.Type != ParticleTopology.ParameterType))
                    throw new InvalidDataException("Particle topology belongs only to a CPU or GPU Particle container.");
                if (parameters.Any(parameter =>
                        parameter.Type == ParticleTopologyGraph.ParameterType &&
                            (!ParticleTopology.IsContainer(node.Kind) || parameter.Id != ParticleTopologyGraph.ParameterId) ||
                        ParticleTopology.IsContainer(node.Kind) && parameter.Id == ParticleTopologyGraph.ParameterId &&
                            parameter.Type != ParticleTopologyGraph.ParameterType))
                    throw new InvalidDataException("Particle topology graph belongs only to a CPU or GPU Particle container.");
                if (parameters.Any(parameter =>
                        parameter.Type == CpuSpriteTopology.ParameterType &&
                            (!CpuParticleSchema.IsContainer(node.Kind) || parameter.Id != CpuSpriteTopology.ParameterId) ||
                        CpuParticleSchema.IsContainer(node.Kind) && parameter.Id == CpuSpriteTopology.ParameterId &&
                            parameter.Type != CpuSpriteTopology.ParameterType))
                    throw new InvalidDataException("CPU Sprite topology belongs only to a CPU Particle container.");
                if (ParticleTopology.IsContainer(node.Kind) &&
                    ParticleTopology.Read(parameters) is { Kind: ParticleTopologySettingsKind.Diagnostic or ParticleTopologySettingsKind.CrossDiagnostic or ParticleTopologySettingsKind.WidthProfile or ParticleTopologySettingsKind.WidthWave or ParticleTopologySettingsKind.Trail } &&
                    !CpuParticleSchema.IsContainer(node.Kind))
                    throw new InvalidDataException("The sequential diagnostic is limited to CPU particles.");
                if (GpuParticleEditorService.IsGpu(node.Kind) &&
                    ParticleTopology.Read(parameters)?.SuspendedRibbon is not null)
                    throw new InvalidDataException("Suspended CPU Ribbon settings belong only to a CPU particle system.");
            }
            RenderNodeSchema.ValidateNodeParameters(definition, node.Parameters);
            GameIoSchema.ValidateNodeParameters(definition, node.Parameters);
            GraphLogicalSchema.ValidateNodeParameters(definition, node.Parameters);
            if (SequenceSchema.IsSequence(node.Kind)) _ = SequenceSchema.OutputCount(node.Parameters);
            if (node.ChildGraph is not null)
                Validate(node.ChildGraph, allIds, depth + 1,
                    insideSpawnable || node.Kind == GraphNodeKind.SpawnableGroup, node.Kind, false);
            if (node.Kind == GraphNodeKind.SpawnableGroup &&
                node.ChildGraph!.Nodes.Where(child => SpawnableGroupSchema.IsInput(child.Kind))
                    .Sum(child => SpawnableGroupSchema.InputWidth(child.PortType)) > SpawnableGroupSchema.MaxInputLanes)
                throw new InvalidDataException($"A Spawnable Group supports at most {SpawnableGroupSchema.MaxInputLanes} input value lanes.");
            effectiveDefinitions.Add(node.Id, GroupBoundarySchema.Effective(SpawnableGroupSchema.Effective(
                DynamicPinSchema.Effective(SequenceSchema.Effective(GameIoSchema.Effective(
                    RenderNodeSchema.Effective(definition, node.Parameters), node.Parameters), node.Parameters),
                    node.Parameters),
                node.ChildGraph), node.ChildGraph));
        }

        if (snapshot.Connections.Any(connection => connection is null ||
            !nodes.ContainsKey(connection.SourceNodeId) || !nodes.ContainsKey(connection.TargetNodeId)))
        {
            throw new InvalidDataException("The project contains an invalid graph connection.");
        }
        effectiveDefinitions = GraphPolymorphism.Resolve(snapshot).ToDictionary(pair => pair.Key, pair => pair.Value);

        var connections = new HashSet<(Guid SourceId, string? SourcePortId, Guid TargetId, string? TargetPortId)>();
        var occupiedInputs = new HashSet<(Guid TargetId, string PortId)>();
        // #369: values of several Spawnable Groups may meet at one output (the youngest running instance gives it). The value of
        // an Output Signal travels with its Signal, so one other wire may join them.
        bool SharesOutput(GraphNodeSnapshot target, string port) =>
            (target.Kind.Value is "OutputProperty" or "OutputSignal" || SpawnableGroupSchema.IsOutput(target.Kind)) &&
            snapshot.Connections.Where(edge => edge.TargetNodeId == target.Id && edge.TargetPortId == port).Count(edge => !InnerGameIoLowering.ComesFromSpawnable(snapshot, edge)) <= (InnerGameIoLowering.IsSignalValue(target) ? 1 : 0);
        var occupiedSignalOutputs = new HashSet<(Guid SourceId, string? PortId)>();
        var unread = snapshot.Nodes.Where(node => UnknownNodes.IsUnreadLine(node.Kind)).Select(node => node.Id).ToHashSet();
        foreach (var connection in snapshot.Connections)
        {
            // Nobody knows the pins of a line that could not be read (#395). Its wires are kept, and it stops the export.
            if (unread.Count > 0 && connection is not null && connection.SourceNodeId != connection.TargetNodeId && (unread.Contains(connection.SourceNodeId) || unread.Contains(connection.TargetNodeId)) &&
                nodes.TryGetValue(connection.SourceNodeId, out var one) && nodes.TryGetValue(connection.TargetNodeId, out var other) && one.Kind != GraphNodeKind.Comment && other.Kind != GraphNodeKind.Comment)
                continue;
            if (connection is null ||
                !nodes.TryGetValue(connection.SourceNodeId, out var source) ||
                !nodes.TryGetValue(connection.TargetNodeId, out var target) ||
                source.Id == target.Id ||
                source.Kind == GraphNodeKind.Comment || target.Kind == GraphNodeKind.Comment ||
                effectiveDefinitions[source.Id].GetOutputPortType(connection.SourcePortId) is null ||
                effectiveDefinitions[target.Id].GetInputPortType(connection.TargetPortId) is null ||
                effectiveDefinitions[source.Id].GetOutputPortCategory(connection.SourcePortId) !=
                effectiveDefinitions[target.Id].GetInputPortCategory(connection.TargetPortId) ||
                (effectiveDefinitions[target.Id].InputPorts is null
                    ? connection.TargetPortId is not null
                    : connection.TargetPortId is not { } port ||
                      !effectiveDefinitions[target.Id].InputPorts!.Any(item => item.Id == port) ||
                      (target.Kind.Value is "Reroute" or "NamedRerouteDeclaration" ||
                       effectiveDefinitions[target.Id].GetInputPortCategory(port) != GraphPortCategory.Signal) &&
                      !occupiedInputs.Add((target.Id, port)) && !SharesOutput(target, port)) ||
                !connections.Add((source.Id, connection.SourcePortId, target.Id, connection.TargetPortId)))
                throw new InvalidDataException($"The project contains an invalid graph connection: {connection?.SourceNodeId}/{connection?.SourcePortId} -> {connection?.TargetNodeId}/{connection?.TargetPortId}.");
            if (effectiveDefinitions[source.Id].GetOutputPortCategory(connection.SourcePortId) == GraphPortCategory.Signal &&
                !occupiedSignalOutputs.Add((source.Id, connection.SourcePortId)))
                throw new InvalidDataException("A Signal output can have only one destination. Use a Sequence node to branch.");
        }

        foreach (var node in snapshot.Nodes)
        {
            if (node.ExpressionOwner is not { } exprOwner) continue;
            if (exprOwner.NodeId == Guid.Empty || exprOwner.NodeId == node.Id ||
                !nodes.TryGetValue(exprOwner.NodeId, out _) ||
                !HasExpressionInput(effectiveDefinitions[exprOwner.NodeId], exprOwner.PortId))
                throw new InvalidDataException($"The project contains an invalid expression owner on '{node.Name}'.");
        }

        static string GetRerouteName(GraphNodeSnapshot node) =>
            node.Parameters?.FirstOrDefault(parameter => parameter.Id == "name")?.Value is
                { ValueKind: System.Text.Json.JsonValueKind.String } value
                ? value.GetString()?.Trim() ?? string.Empty
                : string.Empty;
        var namedDeclarations = new HashSet<string>(StringComparer.Ordinal);
        foreach (var node in snapshot.Nodes)
        {
            if (node.Kind.Value != "NamedRerouteDeclaration")
            {
                continue;
            }
            var name = GetRerouteName(node);
            if (!string.IsNullOrWhiteSpace(name) && !namedDeclarations.Add(name))
            {
                throw new InvalidDataException($"Duplicate named reroute declaration '{name}'.");
            }
        }
        foreach (var node in snapshot.Nodes)
        {
            if (node.Kind.Value != "NamedRerouteUsage")
            {
                continue;
            }
            var name = GetRerouteName(node);
            if (!string.IsNullOrWhiteSpace(name))
            {
                if (!namedDeclarations.Contains(name) && unread.Count == 0)
                {
                    throw new InvalidDataException($"Named reroute declaration '{name}' was not found.");
                }
            }
            else if (snapshot.Connections.Any(connection => connection.SourceNodeId == node.Id))
            {
                throw new InvalidDataException("Connected named reroute usage must specify a name.");
            }
        }
    }

    internal static bool HasExpressionInput(GraphNodeDefinition definition, string? portId) =>
        definition.InputPorts is null
            ? portId is null && definition.GetInputPortType(null) is not null
            : portId is not null && definition.InputPorts.Any(port => port.Id == portId);

    // #445: which parameter the node's saved list has wrong, and its value; null when none is.
    private static string? ParameterProblem(GraphNodeDefinition definition, IReadOnlyList<NodeParameterSnapshot> parameters)
    {
        if (parameters.Count > 256) return $"has {parameters.Count} parameters; at most 256 are allowed";
        var ids = new HashSet<string>(StringComparer.Ordinal);
        foreach (var parameter in parameters)
        {
            if (parameter is null) return "has an empty parameter";
            if (string.IsNullOrWhiteSpace(parameter.Id) || parameter.Id.Length > 128) return $"has a parameter whose id is empty or too long ('{Short(parameter.Id)}')";
            if (!ids.Add(parameter.Id)) return $"has the parameter '{parameter.Id}' twice";
            if (string.IsNullOrWhiteSpace(parameter.Type) || parameter.Type.Length > 128) return $"has the parameter '{parameter.Id}' with a type that is empty or too long ('{Short(parameter.Type)}')";
            if (!RenderNodeSchema.IsValidParameterValue(definition, parameter))
                return $"has the value {(parameter.Value.ValueKind == JsonValueKind.Undefined ? "(none)" : Short(parameter.Value.GetRawText()))} for '{parameter.Id}' ({parameter.Type}), which it does not take";
        }
        return null;

        static string Short(string? text) => text is null ? "" : text.Length <= 80 ? text : text[..80] + "…";
    }
}
