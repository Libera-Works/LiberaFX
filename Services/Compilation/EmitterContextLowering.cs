using System.Text.Json;
using LiberaFx.Models.Graph;

namespace LiberaFx.Services.Compilation;

internal static class EmitterContextLowering
{
    internal static GraphSnapshot Lower(GraphSnapshot graph, IReadOnlyDictionary<Guid, Guid[]> contexts)
    {
        var nodes = graph.Nodes.ToList();
        var edges = graph.Connections.ToList();
        var replacements = new Dictionary<(Guid, string), GraphRuntimeOutput>();
        foreach (var (owner, ids) in contexts)
        {
            if (ids.Length == 0) continue;
            Guid Id(string role) => ParticleEmission.DerivedId(owner, "context:" + role);
            GraphNodeSnapshot Node(string kind, string role) => ParticleEmission.Node(kind, Id(role), 0, 0);
            GraphNodeSnapshot History(string role, string type) => Node("PreviousValue", role) with
            { Parameters = [new("valueType", TemporalValueSchema.TypeParameter, JsonSerializer.SerializeToElement(Array.IndexOf(TemporalValueSchema.Types, type)))] };
            var matrix = History("matrix", "Matrix");
            var time = Node("Time", "clock");
            var history = History("time", "Float");
            var delta = Node("Subtract", "delta");
            nodes.AddRange([matrix, time, history, delta]);
            var input = edges.SingleOrDefault(e => e.TargetNodeId == owner && e.TargetPortId == "emitterMatrix");
            if (input is not null)
            {
                edges.Remove(input);
                edges.Add(input with { TargetNodeId = matrix.Id, TargetPortId = "value" });
            }
            else
            {
                var identity = Node("MatrixCompose", "identity"); nodes.Add(identity);
                edges.Add(new(identity.Id, matrix.Id, "value", "value"));
            }
            // The matrix sent to either particle backend is the same snapshot exposed by Context.
            edges.Add(new(matrix.Id, owner, "emitterMatrix", "current"));
            edges.AddRange([new(time.Id, history.Id, "value"), new(history.Id, delta.Id, "a", "current"),
                new(history.Id, delta.Id, "b", "value")]);
            var reset = Node("Signal", "reset");
            var hasReset = edges.Any(e => ids.Contains(e.TargetNodeId));
            if (hasReset)
            {
                nodes.Add(reset);
                TemporalValueSchema.Fanout(nodes, edges, reset.Id, null,
                    [new(reset.Id, matrix.Id, "reset"), new(reset.Id, history.Id, "reset")]);
            }
            foreach (var id in ids)
            {
                replacements[(id, "matrix")] = new(matrix.Id, "current");
                replacements[(id, "previousMatrix")] = new(matrix.Id, "value");
                replacements[(id, "time")] = new(history.Id, "current");
                replacements[(id, "previousTime")] = new(history.Id, "value");
                replacements[(id, "deltaTime")] = new(delta.Id, null);
                replacements[(id, "hasPrevious")] = new(history.Id, "hasPrevious");
            }
            nodes.RemoveAll(n => ids.Contains(n.Id));
            for (var i = 0; i < edges.Count; ++i)
                if (ids.Contains(edges[i].TargetNodeId)) edges[i] = edges[i] with { TargetNodeId = reset.Id, TargetPortId = null };
        }
        return graph with { Nodes = nodes, Connections = edges.Select(e =>
            replacements.TryGetValue((e.SourceNodeId, e.SourcePortId ?? "matrix"), out var source)
                ? e with { SourceNodeId = source.NodeId, SourcePortId = source.PortId } : e).ToArray() };
    }
}
