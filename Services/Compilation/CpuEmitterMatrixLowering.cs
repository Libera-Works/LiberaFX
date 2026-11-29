using System.Security.Cryptography;
using System.Text;
using LiberaFx.Models.Graph;

namespace LiberaFx.Services.Compilation;

internal static class CpuEmitterMatrixLowering
{
    internal sealed record Binding(GraphSnapshot Graph, Guid[] Rows);
    private static Guid Id(Guid owner, string role) => new(SHA256.HashData(
        Encoding.UTF8.GetBytes($"LiberaFx.cpu-emitter.v1:{owner:D}:{role}")).AsSpan(0, 16), true);
    private static GraphNodeSnapshot Node(string kind, Guid id, params (string Id, string Type, object Value)[] values)
    {
        var definition = GraphNodeDefinition.All.Single(d => d.Kind.Value == kind);
        return new(id, definition.Kind, definition.Name, 0, 0, definition.PortType, definition.PortCategory,
            Parameters: values.Length == 0 ? null : values.Select(v =>
                new NodeParameterSnapshot(v.Id, v.Type, System.Text.Json.JsonSerializer.SerializeToElement(v.Value))).ToArray());
    }
    internal static Guid[] RowIds(Guid system, string role)
    {
        if (role != "emitter") return Enumerable.Range(0, 4).Select(i => Id(system, role + "-row" + i)).ToArray();
        return Enumerable.Range(0, 4).Select(i =>
        {
            var bytes = system.ToByteArray(bigEndian: true);
            bytes[0] ^= 0x45; bytes[1] ^= 0x4d; bytes[2] ^= 0x54; bytes[3] ^= (byte)(0x30 + i);
            return new Guid(bytes, bigEndian: true);
        }).ToArray();
    }
    internal static Binding Bind(GraphSnapshot graph, GraphNodeSnapshot system, string role = "emitter")
    {
        var source = graph.Connections.SingleOrDefault(e => e.TargetNodeId == system.Id && e.TargetPortId == role + "Matrix");
        if (source is null) return new(graph, []);
        var split = Node("MatrixBreak", Id(system.Id, role + "-matrix"));
        var rows = RowIds(system.Id, role);
        var nodes = graph.Nodes.Append(split).Concat(rows.Select(id => Node("FloatX4", id))).ToArray();
        if (nodes.Select(n => n.Id).Distinct().Count() != nodes.Length) throw new InvalidDataException("Emitter Matrix ID collision.");
        var edges = graph.Connections.Where(e => e != source).Append(source with { TargetNodeId = split.Id, TargetPortId = "matrix" })
            .Concat(rows.Select((id, i) => new GraphConnectionSnapshot(split.Id, id, SourcePortId: "row" + i))).ToArray();
        return new(graph with { Nodes = nodes, Connections = edges }, rows);
    }
    internal static GraphSnapshot TransformShapes(GraphSnapshot graph, Guid stage, Guid[] rows,
        out IReadOnlyList<(Guid Inner, Guid Outer)> bindings, GraphNodeSnapshot? system = null)
    {
        static bool HasEmitterOrMeshNodes(GraphSnapshot g) => g.Nodes.Any(n =>
            CpuParticleSchema.Name(n.Kind) is "CpuParticleEmitterInput" or "CpuParticleInputMesh" or "CpuParticleGetMeshInfo" ||
            n.ChildGraph is { } cg && HasEmitterOrMeshNodes(cg));
        var hasEmitterInputs = HasEmitterOrMeshNodes(graph);
        if (rows.Length == 0 && !hasEmitterInputs) { bindings = []; return graph; }
        var compose = Node("MatrixCompose", Id(stage, "matrix"));
        var innerRows = rows.Length > 0 ? Enumerable.Range(0, 4).Select(i => Id(stage, "row" + i)).ToArray() : [];
        var usedCompose = false;
        GraphSnapshot Rewrite(GraphSnapshot current, bool root)
        {
            var nodes = current.Nodes.Select(n => n with { ChildGraph = n.ChildGraph is { } child ? Rewrite(child, false) : null }).ToList();
            var edges = current.Connections.ToList();
            foreach (var emitterInput in current.Nodes.Where(n => CpuParticleSchema.Name(n.Kind) == "CpuParticleEmitterInput").ToArray())
            {
                nodes.RemoveAll(n => n.Id == emitterInput.Id);
                var outgoing = edges.Where(e => e.SourceNodeId == emitterInput.Id).ToArray();
                var map = new Dictionary<string, Guid>(StringComparer.Ordinal);
                foreach (var edge in outgoing)
                {
                    var port = edge.SourcePortId ?? "position";
                    if (!map.TryGetValue(port, out var replacementId))
                    {
                        replacementId = Id(emitterInput.Id, "emitter-in-" + port);
                        map[port] = replacementId;
                        switch (port)
                        {
                            case "position":
                                if (rows.Length > 0)
                                {
                                    usedCompose = true;
                                    nodes.Add(Node("TransformPoint", replacementId, ("point", "vector3", new double[] { 0, 0, 0 })));
                                    edges.Add(new(compose.Id, replacementId, "matrix", "value"));
                                }
                                else
                                {
                                    nodes.Add(Node("FloatX3", replacementId, ("value", "vector3", new double[] { 0, 0, 0 })));
                                }
                                break;
                            case "matrix":
                                if (rows.Length > 0)
                                {
                                    usedCompose = true;
                                    replacementId = compose.Id;
                                    map[port] = replacementId;
                                }
                                else
                                {
                                    nodes.Add(Node("MatrixCompose", replacementId));
                                }
                                break;
                            case "trMatrix":
                                if (rows.Length > 0)
                                {
                                    usedCompose = true;
                                    nodes.Add(Node("ExtractTRMatrix", replacementId));
                                    edges.Add(new(compose.Id, replacementId, "matrix", "value"));
                                }
                                else
                                {
                                    nodes.Add(Node("MatrixCompose", replacementId));
                                }
                                break;
                            case "scale":
                                if (rows.Length > 0)
                                {
                                    usedCompose = true;
                                    nodes.Add(Node("DecomposeTransform", replacementId));
                                    edges.Add(new(compose.Id, replacementId, "matrix", "value"));
                                }
                                else
                                {
                                    nodes.Add(Node("FloatX3", replacementId, ("value", "vector3", new double[] { 1, 1, 1 })));
                                }
                                break;
                            case "deltaMatrix":
                                nodes.Add(Node("MatrixCompose", replacementId));
                                for (var row = 0; row < 4; row++)
                                {
                                    var rowNodeId = Id(emitterInput.Id, $"emitter-in-delta-row{row}");
                                    nodes.Add(Node($"CpuParticleDeltaRow{row}", rowNodeId));
                                    edges.Add(new(rowNodeId, replacementId, $"row{row}", "value"));
                                }
                                break;
                            case "deltaPosition":
                                nodes.Add(Node("CpuParticleDeltaPosition", replacementId));
                                break;
                            case "time":
                                nodes.Add(Node("Time", replacementId));
                                break;
                            case "seed":
                                nodes.Add(Node("Float", replacementId, ("value", "float", SystemNumber(system, "seed", 1d))));
                                break;
                            case "rate":
                                nodes.Add(Node("Float", replacementId, ("value", "float", SystemNumber(system, "rate", 30d))));
                                break;
                            case "capacity":
                                nodes.Add(Node("Float", replacementId, ("value", "float", SystemNumber(system, "capacity", 1024d))));
                                break;
                            case "vertexCount":
                                nodes.Add(Node("CpuParticleMeshVertexCount", replacementId));
                                break;
                            case "triangleCount":
                                nodes.Add(Node("CpuParticleMeshTriangleCount", replacementId));
                                break;
                            case "meshPosition":
                                nodes.Add(Node("CpuParticleMeshPosition", replacementId));
                                break;
                            case "meshNormal":
                                nodes.Add(Node("CpuParticleMeshNormal", replacementId));
                                break;
                            case "meshUv":
                                nodes.Add(Node("CpuParticleMeshUv", replacementId));
                                break;
                            case "meshVertexPosition":
                                nodes.Add(Node("CpuParticleMeshVertexPosition", replacementId));
                                break;
                            case "meshVertexNormal":
                                nodes.Add(Node("CpuParticleMeshVertexNormal", replacementId));
                                break;
                            default:
                                throw new InvalidDataException($"Unknown Emitter Input output '{port}'.");
                        }
                    }
                    var rewrittenPort = port switch
                    {
                        "scale" => rows.Length > 0 ? "scale" : null,
                        "position" => rows.Length > 0 ? "value" : null,
                        "time" or "seed" or "rate" or "capacity" => null,
                        _ => "value"
                    };
                    edges[Array.IndexOf(edges.ToArray(), edge)] = edge with { SourceNodeId = replacementId, SourcePortId = rewrittenPort };
                }
            }
            foreach (var meshIn in current.Nodes.Where(n => CpuParticleSchema.Name(n.Kind) == "CpuParticleInputMesh").ToArray())
            {
                nodes.RemoveAll(n => n.Id == meshIn.Id);
                edges.RemoveAll(e => e.SourceNodeId == meshIn.Id);
            }
            foreach (var meshInfo in current.Nodes.Where(n => CpuParticleSchema.Name(n.Kind) == "CpuParticleGetMeshInfo").ToArray())
            {
                nodes.RemoveAll(n => n.Id == meshInfo.Id);
                edges.RemoveAll(e => e.TargetNodeId == meshInfo.Id);
                var outgoing = edges.Where(e => e.SourceNodeId == meshInfo.Id).ToArray();
                var map = new Dictionary<string, Guid>(StringComparer.Ordinal);
                foreach (var edge in outgoing)
                {
                    var port = edge.SourcePortId ?? "surfacePosition";
                    if (!map.TryGetValue(port, out var replacementId))
                    {
                        replacementId = Id(meshInfo.Id, "mesh-info-" + port);
                        map[port] = replacementId;
                        var kindName = port switch
                        {
                            "vertexCount" => "CpuParticleMeshVertexCount",
                            "triangleCount" => "CpuParticleMeshTriangleCount",
                            "surfacePosition" => "CpuParticleMeshPosition",
                            "surfaceNormal" => "CpuParticleMeshNormal",
                            "surfaceUv" => "CpuParticleMeshUV",
                            "vertexPosition" => "CpuParticleMeshVertexPosition",
                            "vertexNormal" => "CpuParticleMeshVertexNormal",
                            _ => throw new InvalidDataException($"Unknown Get Mesh Info output '{port}'.")
                        };
                        nodes.Add(Node(kindName, replacementId));
                    }
                    edges[Array.IndexOf(edges.ToArray(), edge)] = edge with { SourceNodeId = replacementId, SourcePortId = "value" };
                }
            }
            if (root && usedCompose && rows.Length > 0)
            {
                nodes.Add(compose);
                nodes.AddRange(innerRows.Select(id => Node("FloatX4", id)));
                edges.AddRange(innerRows.Select((id, i) => new GraphConnectionSnapshot(id, compose.Id, "row" + i)));
            }
            return current with { Nodes = nodes, Connections = edges };
        }
        static double SystemNumber(GraphNodeSnapshot? sys, string paramId, double fallback)
        {
            var p = sys?.Parameters?.FirstOrDefault(item => item.Id == paramId);
            return p is not null && p.Value.ValueKind == System.Text.Json.JsonValueKind.Number
                ? p.Value.GetDouble() : fallback;
        }
        var result = Rewrite(GroupBoundaryLowering.Lower(graph), true);
        bindings = usedCompose && rows.Length > 0 ? innerRows.Zip(rows, (inner, outer) => (inner, outer)).ToArray() : [];
        return result;
    }
}
