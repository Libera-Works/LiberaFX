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
    internal static Guid[] RowIds(Guid system, string role) => Enumerable.Range(0, 4).Select(i => Id(system, role + "-row" + i)).ToArray();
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
        var hasEmitterInputs = graph.Nodes.Any(n => CpuParticleSchema.Name(n.Kind) == "CpuParticleEmitterInput");
        if (rows.Length == 0 && !hasEmitterInputs) { bindings = []; return graph; }
        var compose = Node("MatrixCompose", Id(stage, "matrix"));
        var innerRows = rows.Length > 0 ? Enumerable.Range(0, 4).Select(i => Id(stage, "row" + i)).ToArray() : [];
        bindings = innerRows.Zip(rows, (inner, outer) => (inner, outer)).ToArray();
        static double SystemNumber(GraphNodeSnapshot? sys, string paramId, double fallback)
        {
            var p = sys?.Parameters?.FirstOrDefault(item => item.Id == paramId);
            return p is not null && p.Value.ValueKind == System.Text.Json.JsonValueKind.Number
                ? p.Value.GetDouble() : fallback;
        }
        GraphSnapshot Rewrite(GraphSnapshot current, bool root)
        {
            var nodes = current.Nodes.Select(n => n with { ChildGraph = n.ChildGraph is { } child ? Rewrite(child, false) : null }).ToList();
            var edges = current.Connections.ToList();
            var usedCompose = false;
            if (rows.Length > 0)
            {
                // Ordinary groups are flattened before invoking this method, so all shapes share these row inputs.
                foreach (var shape in current.Nodes.Where(n => CpuParticleSchema.Name(n.Kind) is
                             "CpuParticleEmitterBox" or "CpuParticleEmitterSphere" or "CpuParticleEmitterCircle" or
                             "CpuParticleMeshPosition" or "CpuParticleMeshVertexPosition"))
                {
                    usedCompose = true;
                    var transform = Node("TransformPoint", Id(shape.Id, "point"));
                    for (var i = 0; i < edges.Count; i++)
                        if (edges[i].SourceNodeId == shape.Id && edges[i].SourcePortId is null or "value")
                            edges[i] = edges[i] with { SourceNodeId = transform.Id, SourcePortId = "value" };
                    nodes.Add(transform);
                    edges.Add(new(shape.Id, transform.Id, "point", "value"));
                    edges.Add(new(compose.Id, transform.Id, "matrix", "value"));
                }
            }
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
                            default:
                                throw new InvalidDataException($"Unknown Emitter Input output '{port}'.");
                        }
                    }
                    var rewrittenPort = port is "vertexCount" or "triangleCount" ? "value" : null;
                    edges[Array.IndexOf(edges.ToArray(), edge)] = edge with { SourceNodeId = replacementId, SourcePortId = rewrittenPort };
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
        return Rewrite(GroupBoundaryLowering.Lower(graph), true);
    }
}
