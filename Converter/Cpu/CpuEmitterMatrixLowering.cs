using System.Security.Cryptography;
using System.Text;
using LiberaFx.Models.Graph;

namespace LiberaFx.Converter.Cpu;

internal static class CpuEmitterMatrixLowering
{
    internal sealed record Binding(GraphSnapshot Graph, Guid[] Rows);
    internal static Guid Id(Guid owner, string role) => new(SHA256.HashData(
        Encoding.UTF8.GetBytes($"LiberaFx.cpu-emitter.v1:{owner:D}:{role}")).AsSpan(0, 16), true);
    internal static GraphNodeSnapshot Node(string kind, Guid id, params (string Id, string Type, object Value)[] values)
    {
        var definition = GraphNodeDefinition.All.Single(d => d.Kind.Value == kind);
        return new(id, definition.Kind, definition.Name, 0, 0, definition.PortType, definition.PortCategory,
            Parameters: values.Length == 0 ? null : values.Select(v =>
                new NodeParameterSnapshot(v.Id, v.Type, System.Text.Json.JsonSerializer.SerializeToElement(v.Value))).ToArray());
    }
    /// <summary>#562: the nodes that hold the Width and the Tint of a ribbon of GPU particles.</summary>
    internal static Guid[] LookIds(Guid ribbon) => [Id(ribbon, "width"), Id(ribbon, "tint")];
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
    // The root Owner Matrix as four FloatX4 rows (added when the root has none: the host feeds it).
    // Tagged Point Sets publish their points through it, so a mesh Field follows its owner.
    // In a placed effect (#377) they are the rows of its Matrix input.
    internal static Binding BindOwner(GraphSnapshot graph, Guid key, Guid? matrixInput)
    {
        if (matrixInput is { } input)
        {
            var passed = RowIds(key, "owner").Select((_, i) => Id(input, "point-set-owner-row" + i)).ToArray();
            return new(graph with
            {
                Nodes = [.. graph.Nodes, .. passed.Select(id => Node("FloatX4", id))],
                Connections = [.. graph.Connections, .. passed.Select((id, i) => new GraphConnectionSnapshot(SpawnInputMatrixLowering.RowId(input, i), id))]
            }, passed);
        }
        var owner = graph.Nodes.FirstOrDefault(node => OwnerMatrixLowering.IsNode(node.Kind));
        var nodes = graph.Nodes.ToList();
        if (owner is null)
        {
            owner = Node(OwnerMatrixLowering.KindName, Id(key, "owner"));
            nodes.Add(owner);
        }
        var split = Node("MatrixBreak", Id(key, "owner-matrix"));
        var rows = RowIds(key, "owner");
        nodes.Add(split);
        nodes.AddRange(rows.Select(id => Node("FloatX4", id)));
        if (nodes.Select(n => n.Id).Distinct().Count() != nodes.Count) throw new InvalidDataException("Owner Matrix row ID collision.");
        var edges = graph.Connections.Append(new GraphConnectionSnapshot(owner.Id, split.Id, "matrix", "value"))
            .Concat(rows.Select((id, i) => new GraphConnectionSnapshot(split.Id, id, SourcePortId: "row" + i))).ToArray();
        return new(graph with { Nodes = nodes, Connections = edges }, rows);
    }
    internal static GraphSnapshot TransformShapes(GraphSnapshot graph, Guid stage, Guid[] rows,
        out IReadOnlyList<(Guid Inner, Guid Outer)> bindings, GraphNodeSnapshot? system = null)
    {
        static bool HasEmitterNodes(GraphSnapshot g) => g.Nodes.Any(n =>
            CpuParticleSchema.Name(n.Kind) == "CpuParticleEmitterInput" || n.ChildGraph is { } cg && HasEmitterNodes(cg));
        var hasEmitterInputs = HasEmitterNodes(graph);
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
                                    nodes.Add(Node($"CpuParticleEmitterRuntimeDeltaRow{row}", rowNodeId));
                                    edges.Add(new(rowNodeId, replacementId, $"row{row}", "value"));
                                }
                                break;
                            case "deltaPosition":
                                nodes.Add(Node("CpuParticleDeltaPosition", replacementId));
                                break;
                            case "time":
                                // The whole effect's time, as the pin says; "Time" is the Spawnable instance's in a group.
                                nodes.Add(Node("RuntimeEffectAge", replacementId));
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
                            default:
                                throw new InvalidDataException($"Unknown Emitter Input output '{port}'.");
                        }
                    }
                    var rewrittenPort = port switch
                    {
                        "scale" => rows.Length > 0 ? "scale" : null,
                        "position" => rows.Length > 0 ? "value" : null,
                        "seed" or "rate" or "capacity" => null,
                        _ => "value"
                    };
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
