using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using System.Text.Json.Serialization;
using System.Text.Json.Nodes;
using LiberaFx.Models.Graph;
using LiberaFx.Models.Resources;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.Sprite;

namespace LiberaFx.Converter.Cpu;

// Lowering of CPU particle attribute stage nodes.
public static partial class CpuParticleCompilation
{
    private static GraphSnapshot LowerAttributeStageNodes(GraphSnapshot graph)
    {
        var inputStageNodes = graph.Nodes
            .Where(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleAttributesInput")
            .ToDictionary(node => node.Id);
        var outputStageNodes = graph.Nodes
            .Where(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleAttributesOutput")
            .ToDictionary(node => node.Id);
        var readByIdNodes = graph.Nodes
            .Where(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleReadById")
            .ToDictionary(node => node.Id);
        var integrateNodes = graph.Nodes
            .Where(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleIntegrateMotion")
            .ToDictionary(node => node.Id);
        var neighborNodes = graph.Nodes
            .Where(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleNeighbors")
            .ToDictionary(node => node.Id);
        var pathNodes = graph.Nodes
            .Where(node => CpuParticleSchema.Name(node.Kind) == "CpuParticlePathPosition")
            .ToDictionary(node => node.Id);
        var normalEdges = graph.Connections
            .Where(edge => edge.SourcePortId == "normal" &&
                           graph.Nodes.Any(n => n.Id == edge.SourceNodeId &&
                                                CpuParticleSchema.Name(n.Kind) is "CpuParticleEmitterRuntimeSphere" or "CpuParticleEmitterRuntimeBox" or "CpuParticleEmitterRuntimeCircle"))
            .ToArray();
        if (inputStageNodes.Count == 0 && outputStageNodes.Count == 0 && readByIdNodes.Count == 0 &&
            integrateNodes.Count == 0 && neighborNodes.Count == 0 && pathNodes.Count == 0 && normalEdges.Length == 0)
        {
            return graph;
        }

        var nodes = graph.Nodes
            .Where(node => !inputStageNodes.ContainsKey(node.Id) && !outputStageNodes.ContainsKey(node.Id) &&
                !readByIdNodes.ContainsKey(node.Id) && !integrateNodes.ContainsKey(node.Id) &&
                !neighborNodes.ContainsKey(node.Id) && !pathNodes.ContainsKey(node.Id))
            .ToList();
        var connections = graph.Connections.ToList();

        foreach (var (nodeId, integrateNode) in integrateNodes)
        {
            static Guid SubId(Guid parent, string role) =>
                new(SHA256.HashData(Encoding.UTF8.GetBytes($"LiberaFx.Cpu.IntegrateMotion.v1:{parent:D}:{role}")).AsSpan(0, 16), true);

            JsonElement ParamDefault(string paramId, object fallback) =>
                integrateNode.Parameters?.FirstOrDefault(p => p.Id == paramId)?.Value
                ?? JsonSerializer.SerializeToElement(fallback);

            var posDefault = ParamDefault("position", new double[] { 0, 0, 0 });
            var velDefault = ParamDefault("velocity", new double[] { 0, 0, 0 });
            var accDefault = ParamDefault("acceleration", new double[] { 0, 0, 0 });
            var deltaDefault = ParamDefault("delta", 0d);

            var scalarToVecDef = GraphNodeDefinition.Find(new("ScalarToVector3"))!;
            var mulVecDef = GraphNodeDefinition.Find(new("MultiplyVector3"))!;
            var addVecDef = GraphNodeDefinition.Find(new("AddVector3"))!;

            var deltaVecId = SubId(nodeId, "deltaVec");
            var dvId = SubId(nodeId, "dv");
            var newVelId = SubId(nodeId, "newVel");
            var dpId = SubId(nodeId, "dp");
            var newPosId = SubId(nodeId, "newPos");

            nodes.Add(new GraphNodeSnapshot(deltaVecId, scalarToVecDef.Kind, scalarToVecDef.Name,
                integrateNode.X, integrateNode.Y, scalarToVecDef.PortType, scalarToVecDef.PortCategory,
                Parameters: [new NodeParameterSnapshot("a", "float", deltaDefault)]));
            nodes.Add(new GraphNodeSnapshot(dvId, mulVecDef.Kind, mulVecDef.Name,
                integrateNode.X, integrateNode.Y, mulVecDef.PortType, mulVecDef.PortCategory,
                Parameters: [new NodeParameterSnapshot("a", "vector3", accDefault)]));
            nodes.Add(new GraphNodeSnapshot(newVelId, addVecDef.Kind, addVecDef.Name,
                integrateNode.X, integrateNode.Y, addVecDef.PortType, addVecDef.PortCategory,
                Parameters: [new NodeParameterSnapshot("a", "vector3", velDefault)]));
            nodes.Add(new GraphNodeSnapshot(dpId, mulVecDef.Kind, mulVecDef.Name,
                integrateNode.X, integrateNode.Y, mulVecDef.PortType, mulVecDef.PortCategory));
            nodes.Add(new GraphNodeSnapshot(newPosId, addVecDef.Kind, addVecDef.Name,
                integrateNode.X, integrateNode.Y, addVecDef.PortType, addVecDef.PortCategory,
                Parameters: [new NodeParameterSnapshot("a", "vector3", posDefault)]));

            connections.Add(new GraphConnectionSnapshot(deltaVecId, dvId, "b", null));
            connections.Add(new GraphConnectionSnapshot(dvId, newVelId, "b", null));
            connections.Add(new GraphConnectionSnapshot(newVelId, dpId, "a", null));
            connections.Add(new GraphConnectionSnapshot(deltaVecId, dpId, "b", null));
            connections.Add(new GraphConnectionSnapshot(dpId, newPosId, "b", null));

            for (var index = connections.Count - 1; index >= 0; index--)
            {
                var edge = connections[index];
                if (edge.TargetNodeId == nodeId)
                {
                    connections[index] = edge.TargetPortId switch
                    {
                        "delta" => edge with { TargetNodeId = deltaVecId, TargetPortId = "a" },
                        "acceleration" => edge with { TargetNodeId = dvId, TargetPortId = "a" },
                        "velocity" => edge with { TargetNodeId = newVelId, TargetPortId = "a" },
                        "position" => edge with { TargetNodeId = newPosId, TargetPortId = "a" },
                        _ => edge
                    };
                }
                else if (edge.SourceNodeId == nodeId)
                {
                    var targetId = edge.SourcePortId == "velocity" ? newVelId : newPosId;
                    connections[index] = edge with { SourceNodeId = targetId, SourcePortId = null };
                }
            }
        }

        foreach (var shape in nodes.Where(n => CpuParticleSchema.Name(n.Kind) is
                     "CpuParticleEmitterRuntimeSphere" or "CpuParticleEmitterRuntimeBox" or "CpuParticleEmitterRuntimeCircle").ToArray())
        {
            var shapeNormalEdges = connections.Where(e => e.SourceNodeId == shape.Id && e.SourcePortId == "normal").ToArray();
            if (shapeNormalEdges.Length == 0) continue;
            var centerEdge = connections.SingleOrDefault(e => e.TargetNodeId == shape.Id && e.TargetPortId == "center");
            var centerDefault = shape.Parameters?.FirstOrDefault(p => p.Id == "center")?.Value
                ?? JsonSerializer.SerializeToElement(new double[] { 0, 0, 0 });
            var subDef = GraphNodeDefinition.Find(new("SubtractVector3"))!;
            var normDef = GraphNodeDefinition.Find(new("NormalizeVector3"))!;
            var subId = new Guid(SHA256.HashData(Encoding.UTF8.GetBytes($"LiberaFx.Cpu.ShapeNormal.Sub.v1:{shape.Id:D}")).AsSpan(0, 16), true);
            var normId = new Guid(SHA256.HashData(Encoding.UTF8.GetBytes($"LiberaFx.Cpu.ShapeNormal.Norm.v1:{shape.Id:D}")).AsSpan(0, 16), true);
            nodes.Add(new GraphNodeSnapshot(subId, subDef.Kind, subDef.Name, shape.X, shape.Y, subDef.PortType, subDef.PortCategory,
                Parameters: [new NodeParameterSnapshot("b", "vector3", centerDefault)]));
            nodes.Add(new GraphNodeSnapshot(normId, normDef.Kind, normDef.Name, shape.X, shape.Y, normDef.PortType, normDef.PortCategory));
            connections.Add(new GraphConnectionSnapshot(shape.Id, subId, "a", "value"));
            if (centerEdge is not null)
            {
                connections.Add(centerEdge with { TargetNodeId = subId, TargetPortId = "b" });
            }
            connections.Add(new GraphConnectionSnapshot(subId, normId, "a", null));
            foreach (var edge in shapeNormalEdges)
            {
                connections[connections.IndexOf(edge)] = edge with { SourceNodeId = normId, SourcePortId = "value" };
            }
        }

        foreach (var (nodeId, readNode) in readByIdNodes)
        {
            var idEdge = connections.SingleOrDefault(edge => edge.TargetNodeId == nodeId && edge.TargetPortId == "id");
            if (idEdge is not null) connections.Remove(idEdge);
            var idDefault = readNode.Parameters?.FirstOrDefault(p => p.Id == "id")?.Value ?? JsonSerializer.SerializeToElement(1d);
            var outgoing = connections.Where(edge => edge.SourceNodeId == nodeId).ToArray();
            var portMap = new Dictionary<string, Guid>(StringComparer.Ordinal);
            foreach (var edge in outgoing)
            {
                var portId = edge.SourcePortId ?? "position";
                if (!portMap.TryGetValue(portId, out var readerId))
                {
                    readerId = new Guid(SHA256.HashData(Encoding.UTF8.GetBytes($"LiberaFx.Cpu.ReadById.v1:{nodeId:D}:{portId}")).AsSpan(0, 16), true);
                    portMap[portId] = readerId;
                    var (kindName, attrKind, customSlot) = portId switch
                    {
                        // Found keeps its authored Bool type (op 0x6A). The Float 0x1A
                        // attr 0 path stays valid for older packages.
                        "found" => ("CpuParticleReadByIdBool", 0, 0),
                        "position" => ("CpuParticleReadByIdVec3", 1, 0),
                        "velocity" => ("CpuParticleReadByIdVec3", 2, 0),
                        "color" => ("CpuParticleReadByIdColor", 3, 0),
                        "size" => ("CpuParticleReadByIdVec2", 4, 0),
                        "life" => ("CpuParticleReadByIdScalar", 5, 0),
                        "age" => ("CpuParticleReadByIdScalar", 6, 0),
                        _ when portId.StartsWith("custom", StringComparison.Ordinal) &&
                               int.TryParse(portId.AsSpan(6), out var customSlotIndex) &&
                               customSlotIndex >= 0
                            => ("CpuParticleReadByIdScalar", 7, customSlotIndex),
                        _ => throw new InvalidDataException($"Unknown CPU particle ReadById output attribute '{portId}'.")
                    };
                    var def = GraphNodeDefinition.Find(new(kindName))!;
                    var parameters = new[]
                    {
                        new NodeParameterSnapshot("id", "float", idDefault),
                        new NodeParameterSnapshot("attr", "int", JsonSerializer.SerializeToElement(attrKind)),
                        new NodeParameterSnapshot("slot", "int", JsonSerializer.SerializeToElement(customSlot))
                    };
                    nodes.Add(new GraphNodeSnapshot(readerId, def.Kind, def.Name, readNode.X, readNode.Y,
                        def.PortType, def.PortCategory, Parameters: parameters));
                    if (idEdge is not null)
                    {
                        connections.Add(idEdge with { TargetNodeId = readerId, TargetPortId = "id" });
                    }
                }
                connections[connections.IndexOf(edge)] = edge with { SourceNodeId = readerId, SourcePortId = "value" };
            }
        }

        // Nearby Particles reads the start-of-step snapshot. Each connected
        // result becomes one hidden runtime query; identical queries of one
        // particle are answered from the runtime's exact per-step cache.
        foreach (var (nodeId, neighborNode) in neighborNodes)
        {
            var radiusEdge = connections.SingleOrDefault(edge => edge.TargetNodeId == nodeId && edge.TargetPortId == "radius");
            if (radiusEdge is not null) connections.Remove(radiusEdge);
            var radiusDefault = neighborNode.Parameters?.FirstOrDefault(p => p.Id == "radius")?.Value ?? JsonSerializer.SerializeToElement(1d);
            if (radiusEdge is null)
            {
                var radius = radiusDefault.GetDouble();
                if (!double.IsFinite(radius) || radius <= 0 || radius > 1e15)
                {
                    throw new InvalidDataException("Nearby Particles radius must be greater than 0 and at most 1e15.");
                }
            }
            var searchLimit = neighborNode.Parameters?.Any(p => p.Id == "searchLimit") == true
                ? Integer(neighborNode, "searchLimit", 1, 65536)
                : 256;
            var outgoing = connections.Where(edge => edge.SourceNodeId == nodeId).ToArray();
            var portMap = new Dictionary<string, Guid>(StringComparer.Ordinal);
            foreach (var edge in outgoing)
            {
                var portId = edge.SourcePortId ?? "count";
                if (!portMap.TryGetValue(portId, out var queryId))
                {
                    queryId = new Guid(SHA256.HashData(Encoding.UTF8.GetBytes($"LiberaFx.Cpu.Neighbors.v1:{nodeId:D}:{portId}")).AsSpan(0, 16), true);
                    portMap[portId] = queryId;
                    var (kindName, resultKind) = portId switch
                    {
                        "count" => ("CpuParticleNeighborScalar", 0),
                        "found" => ("CpuParticleNeighborBool", 1),
                        "nearestId" => ("CpuParticleNeighborScalar", 2),
                        "nearestDistance" => ("CpuParticleNeighborScalar", 3),
                        "complete" => ("CpuParticleNeighborBool", 4),
                        "center" => ("CpuParticleNeighborVec3", 5),
                        _ => throw new InvalidDataException($"Unknown Nearby Particles output '{portId}'.")
                    };
                    var def = GraphNodeDefinition.Find(new(kindName))!;
                    var parameters = new[]
                    {
                        new NodeParameterSnapshot("radius", "float", radiusDefault),
                        new NodeParameterSnapshot("limit", "int", JsonSerializer.SerializeToElement(searchLimit)),
                        new NodeParameterSnapshot("kind", "int", JsonSerializer.SerializeToElement(resultKind))
                    };
                    nodes.Add(new GraphNodeSnapshot(queryId, def.Kind, def.Name, neighborNode.X, neighborNode.Y,
                        def.PortType, def.PortCategory, Parameters: parameters));
                    if (radiusEdge is not null)
                    {
                        connections.Add(radiusEdge with { TargetNodeId = queryId, TargetPortId = "radius" });
                    }
                }
                connections[connections.IndexOf(edge)] = edge with { SourceNodeId = queryId, SourcePortId = "value" };
            }
        }

        // Particle Path Position reads the runtime's start-of-step birth-order
        // Break segments (Update only). Each connected result becomes one
        // hidden runtime read whose type matches the authored pin (On Path
        // stays Bool).
        foreach (var (nodeId, pathNode) in pathNodes)
        {
            var outgoing = connections.Where(edge => edge.SourceNodeId == nodeId).ToArray();
            var portMap = new Dictionary<string, Guid>(StringComparer.Ordinal);
            foreach (var edge in outgoing)
            {
                var portId = edge.SourcePortId ?? "found";
                if (!portMap.TryGetValue(portId, out var readerId))
                {
                    readerId = new Guid(SHA256.HashData(Encoding.UTF8.GetBytes($"LiberaFx.Cpu.Path.v1:{nodeId:D}:{portId}")).AsSpan(0, 16), true);
                    portMap[portId] = readerId;
                    var (kindName, resultKind) = portId switch
                    {
                        "found" => ("CpuParticlePathBool", 0),
                        "index" => ("CpuParticlePathScalar", 1),
                        "count" => ("CpuParticlePathScalar", 2),
                        "normalized" => ("CpuParticlePathScalar", 3),
                        "distance" => ("CpuParticlePathScalar", 4),
                        "length" => ("CpuParticlePathScalar", 5),
                        "previousId" => ("CpuParticlePathScalar", 6),
                        "nextId" => ("CpuParticlePathScalar", 7),
                        "segmentId" => ("CpuParticlePathScalar", 8),
                        _ => throw new InvalidDataException($"Unknown Particle Path Position output '{portId}'.")
                    };
                    var def = GraphNodeDefinition.Find(new(kindName))!;
                    var parameters = new[]
                    {
                        new NodeParameterSnapshot("kind", "int", JsonSerializer.SerializeToElement(resultKind))
                    };
                    nodes.Add(new GraphNodeSnapshot(readerId, def.Kind, def.Name, pathNode.X, pathNode.Y,
                        def.PortType, def.PortCategory, Parameters: parameters));
                }
                connections[connections.IndexOf(edge)] = edge with { SourceNodeId = readerId, SourcePortId = "value" };
            }
        }

        foreach (var (nodeId, inputNode) in inputStageNodes)
        {
            var outgoing = connections.Where(edge => edge.SourceNodeId == nodeId).ToArray();
            var portMap = new Dictionary<string, Guid>(StringComparer.Ordinal);
            foreach (var edge in outgoing)
            {
                var portId = edge.SourcePortId ?? "position";
                if (!portMap.TryGetValue(portId, out var readerId))
                {
                    readerId = new Guid(SHA256.HashData(Encoding.UTF8.GetBytes($"LiberaFx.Cpu.StageInput.v1:{nodeId:D}:{portId}")).AsSpan(0, 16), true);
                    portMap[portId] = readerId;
                    // Particle Goal: Target, Target Color and Home read custom channels placed after the Location (AssignGoalSlots).
                    // Constraint Solver: InvMass, RestScale and Tension read custom channels placed after the goals (AssignConstraintSlots).
                    if (portId is "invMass" or "restScale" or "tension")
                    {
                        nodes.Add(portId switch
                        {
                            "tension" => TensionPlaceholder(readerId, inputNode),
                            "restScale" => RestScalePlaceholder(false, readerId, inputNode),
                            _ => InvMassPlaceholder(false, readerId, inputNode)
                        });
                        connections[connections.IndexOf(edge)] = edge with { SourceNodeId = readerId, SourcePortId = "value" };
                        continue;
                    }
                    if (GoalIndex(portId) is var goal and >= 0)
                    {
                        nodes.Add(GoalPlaceholder(false, readerId, inputNode, goal));
                        connections[connections.IndexOf(edge)] = edge with { SourceNodeId = readerId, SourcePortId = "value" };
                        continue;
                    }
                    // #127: Rotation and Orientation read custom channels placed after the goals (AssignRenderAttributeSlots).
                    if (RenderAttributeIndex(portId) is var renderAttribute and >= 0)
                    {
                        nodes.Add(RenderAttributePlaceholder(false, readerId, inputNode, renderAttribute));
                        connections[connections.IndexOf(edge)] = edge with { SourceNodeId = readerId, SourcePortId = "value" };
                        continue;
                    }
                    var (kindName, customSlot) = portId switch
                    {
                        "position" => ("CpuParticlePosition", -1),
                        "velocity" => ("CpuParticleVelocity", -1),
                        "color" => ("CpuParticleColor", -1),
                        "size" => ("CpuParticleSize", -1),
                        "life" => ("CpuParticleLife", -1),
                        "age" => ("CpuParticleAge", -1),
                        "stepDelta" => ("CpuParticleStepDelta", -1),
                        "id" => ("CpuParticleId", -1),
                        "seed" => ("CpuParticleSeed", -1),
                        // Point Set Location: four custom channels, placed after the user's (LocationSlotPending).
                        "location" => ("CpuParticleLocationRuntimeRead", LocationSlotPending),
                        _ when portId.StartsWith("custom", StringComparison.Ordinal) &&
                               int.TryParse(portId.AsSpan(6), out var customSlotIndex) &&
                               customSlotIndex >= 0
                            => ("CpuParticleCustomRead", customSlotIndex),
                        _ => throw new InvalidDataException($"Unknown CPU particle input attribute '{portId}'.")
                    };
                    var def = GraphNodeDefinition.Find(new(kindName))!;
                    var parameters = customSlot >= 0 || customSlot == LocationSlotPending
                        ? new[] { new NodeParameterSnapshot("slot", "int", JsonSerializer.SerializeToElement(customSlot)) }
                        : null;
                    nodes.Add(new GraphNodeSnapshot(readerId, def.Kind, def.Name, inputNode.X, inputNode.Y,
                        def.PortType, def.PortCategory, Parameters: parameters));
                }
                connections[connections.IndexOf(edge)] = edge with { SourceNodeId = readerId, SourcePortId = "value" };
            }
        }

        var fixedOutputPins = new (string PortId, string KindName, int CustomSlot)[]
        {
            ("position", "CpuParticleSetPosition", -1),
            ("velocity", "CpuParticleSetVelocity", -1),
            ("color", "CpuParticleSetColor", -1),
            ("size", "CpuParticleSetSize", -1),
            ("life", "CpuParticleSetLife", -1),
            ("age", "CpuParticleSetAge", -1),
            ("location", "CpuParticleLocationRuntimeWrite", LocationSlotPending),
            ("target", GoalWriteKind, GoalTarget),
            ("targetColor", GoalWriteKind, GoalTargetColor),
            ("home", GoalWriteKind, GoalHome),
            ("sourceColor", GoalWriteKind, GoalSourceColor),
            ("rotation", RenderAttributeWriteKind, RenderRotation),
            ("orientation", RenderAttributeWriteKind, RenderOrientation),
            ("invMass", InvMassWriteKind, -1),
            ("restScale", RestScaleWriteKind, -1)
        };

        foreach (var (nodeId, outputNode) in outputStageNodes)
        {
            var customOutputPins = connections
                .Where(edge => edge.TargetNodeId == nodeId &&
                               edge.TargetPortId is { } pid &&
                               pid.StartsWith("custom", StringComparison.Ordinal) &&
                               int.TryParse(pid.AsSpan(6), out var slotIdx) &&
                               slotIdx >= 0)
                .Select(edge => (
                    PortId: edge.TargetPortId!,
                    KindName: "CpuParticleCustomWrite",
                    CustomSlot: int.Parse(edge.TargetPortId!.AsSpan(6), System.Globalization.CultureInfo.InvariantCulture)))
                .OrderBy(item => item.CustomSlot)
                .DistinctBy(item => item.CustomSlot);
            var outputPins = fixedOutputPins.Concat(customOutputPins).ToArray();
            var incomingSignals = connections
                .Where(edge => edge.TargetNodeId == nodeId && edge.TargetPortId == "signal")
                .ToArray();
            var outgoingSignals = connections
                .Where(edge => edge.SourceNodeId == nodeId && edge.SourcePortId == "then")
                .ToArray();
            connections.RemoveAll(edge =>
                edge.TargetNodeId == nodeId && edge.TargetPortId == "signal" ||
                edge.SourceNodeId == nodeId && edge.SourcePortId == "then");

            var chainIds = new List<Guid>();
            foreach (var (portId, kindName, customSlot) in outputPins)
            {
                var paramEdge = connections.SingleOrDefault(edge =>
                    edge.TargetNodeId == nodeId && edge.TargetPortId == portId);
                if (paramEdge is null) continue;
                var setterId = new Guid(SHA256.HashData(Encoding.UTF8.GetBytes($"LiberaFx.Cpu.StageOutput.v1:{nodeId:D}:{portId}")).AsSpan(0, 16), true);
                if (kindName is InvMassWriteKind or RestScaleWriteKind)
                {
                    nodes.Add(kindName == RestScaleWriteKind ? RestScalePlaceholder(true, setterId, outputNode) : InvMassPlaceholder(true, setterId, outputNode));
                    connections[connections.IndexOf(paramEdge)] = paramEdge with { TargetNodeId = setterId, TargetPortId = "value" };
                    chainIds.Add(setterId);
                    continue;
                }
                if (kindName == RenderAttributeWriteKind)
                {
                    // customSlot carries the attribute; the channels are placed later (AssignRenderAttributeSlots).
                    nodes.Add(RenderAttributePlaceholder(true, setterId, outputNode, customSlot));
                    connections[connections.IndexOf(paramEdge)] = paramEdge with { TargetNodeId = setterId, TargetPortId = "value" };
                    chainIds.Add(setterId);
                    continue;
                }
                if (kindName == GoalWriteKind)
                {
                    // customSlot carries the goal; the channels are placed later (AssignGoalSlots).
                    nodes.Add(GoalPlaceholder(true, setterId, outputNode, customSlot));
                    connections[connections.IndexOf(paramEdge)] = paramEdge with { TargetNodeId = setterId, TargetPortId = "value" };
                    chainIds.Add(setterId);
                    continue;
                }
                var def = GraphNodeDefinition.Find(new(kindName))!;
                var parameters = customSlot >= 0 || customSlot == LocationSlotPending
                    ? new[] { new NodeParameterSnapshot("slot", "int", JsonSerializer.SerializeToElement(customSlot)) }
                    : null;
                nodes.Add(new GraphNodeSnapshot(setterId, def.Kind, def.Name, outputNode.X, outputNode.Y,
                    def.PortType, def.PortCategory, Parameters: parameters));
                connections[connections.IndexOf(paramEdge)] = paramEdge with
                {
                    TargetNodeId = setterId,
                    TargetPortId = "value"
                };
                chainIds.Add(setterId);
            }

            if (chainIds.Count == 0)
            {
                foreach (var inSig in incomingSignals)
                {
                    foreach (var outSig in outgoingSignals)
                    {
                        connections.Add(new GraphConnectionSnapshot(
                            inSig.SourceNodeId, outSig.TargetNodeId, outSig.TargetPortId, inSig.SourcePortId));
                    }
                }
            }
            else
            {
                foreach (var inSig in incomingSignals)
                {
                    connections.Add(inSig with { TargetNodeId = chainIds[0], TargetPortId = "signal" });
                }
                for (var i = 0; i < chainIds.Count - 1; i++)
                {
                    connections.Add(new GraphConnectionSnapshot(chainIds[i], chainIds[i + 1], "signal", "then"));
                }
                foreach (var outSig in outgoingSignals)
                {
                    connections.Add(outSig with { SourceNodeId = chainIds[^1], SourcePortId = "then" });
                }
            }
        }

        return graph with { Nodes = nodes.ToArray(), Connections = connections.ToArray() };
    }
}
