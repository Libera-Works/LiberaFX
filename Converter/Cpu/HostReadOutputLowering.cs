using System.Security.Cryptography;
using System.Text;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Gpu;

namespace LiberaFx.Converter.Cpu;

/// <summary>
/// #317: what leaves the VM (a particle's inputs and rate, a Spawnable's inputs, material and model parameters, debug
/// and Ribbon values) is recorded as a source node id, and the host reads that node's first output. A wire from any
/// other output, or from a node that lowers into nodes with other ids (Compose Vector2/3, Transform Between Points, Even Directions, Color Ramp),
/// gets an ordinary value node between: it has one output and keeps its id. Every other wire stays as it is, so the
/// programs of graphs without such a wire do not change. The added ids derive from the source output, so a compile is
/// deterministic and a second pass changes nothing.
/// </summary>
internal static class HostReadOutputLowering
{
    private static readonly HashSet<string> ValueTypes =
        new(["Float", "FloatX2", "FloatX3", "FloatX4", "Color", "Bool"], StringComparer.Ordinal);

    /// <summary>Lowers one execution scope, its Graph Groups included; a Spawnable Group's body is a scope of its own.</summary>
    public static GraphSnapshot Lower(GraphSnapshot graph)
    {
        var nodes = graph.Nodes.Select(node => node.Kind == GraphNodeKind.GraphGroup && node.ChildGraph is { } child
            ? Lower(child) is var lowered && ReferenceEquals(lowered, child) ? node : node with { ChildGraph = lowered } : node).ToList();
        var changed = nodes.Where((node, index) => !ReferenceEquals(node, graph.Nodes[index])).Any();
        var byId = new Dictionary<Guid, GraphNodeSnapshot>();
        foreach (var node in nodes) byId.TryAdd(node.Id, node);
        var edges = graph.Connections.ToArray();
        IReadOnlyDictionary<Guid, GraphNodeDefinition>? resolved = null;
        for (var index = 0; index < edges.Length; index++)
        {
            var edge = edges[index];
            if (!byId.TryGetValue(edge.TargetNodeId, out var target) || !byId.TryGetValue(edge.SourceNodeId, out var source) ||
                !ReadByHost(target) || !NeedsValueNode(source, edge.SourcePortId))
                continue;
            resolved ??= GraphPolymorphism.Resolve(graph);
            if (resolved[source.Id].GetOutputPortType(edge.SourcePortId) is not { } type || !ValueTypes.Contains(type)) continue;
            var id = ValueNodeId(source.Id, edge.SourcePortId);
            if (!byId.ContainsKey(id))
            {
                var definition = GraphNodeDefinition.Find(new(type)) ?? GraphNodeDefinition.All.FirstOrDefault(item => item.Namespace == "LiberaFx" && item.TypeName == type) ??
                    throw new InvalidOperationException($"Missing value node definition {type}.");
                var value = new GraphNodeSnapshot(id, definition.Kind, source.Name, source.X, source.Y,
                    definition.PortType, definition.PortCategory);
                nodes.Add(value);
                byId.Add(id, value);
                edges = [.. edges, new(source.Id, id, null, edge.SourcePortId)];
            }
            edges[index] = edge with { SourceNodeId = id, SourcePortId = null };
            changed = true;
        }
        return changed ? graph with { Nodes = nodes, Connections = edges } : graph;
    }

    /// <summary>The id of the value node that stands for one output of <paramref name="source"/>.</summary>
    public static Guid ValueNodeId(Guid source, string? port) => new(SHA256.HashData(Encoding.UTF8.GetBytes(
        $"LiberaFx.HostReadOutput.v1:{source:D}:{port}")).AsSpan(0, 16), true);

    // Nodes outside the VM: the host feeds them from node ids.
    private static bool ReadByHost(GraphNodeSnapshot node) => node.Kind == GraphNodeKind.SpawnableGroup ||
        CpuParticleSchema.IsContainer(node.Kind) || GpuParticleEditorService.IsGpu(node.Kind) ||
        RibbonRendererCompiler.IsMetadata(node.Kind) || ProceduralResourceSchema.IsMetadata(node.Kind) ||
        RenderProgramBindings.IsRenderNode(node.Kind) ||
        GraphNodeDefinition.Find(node.Kind)?.TypeName is "EngineMaterial" or "EngineModel" or "EngineTexture";

    private static bool NeedsValueNode(GraphNodeSnapshot source, string? port)
    {
        // A Spawnable's outputs and an Input Signal's value have bindings of their own (captures, #257).
        if (source.Kind == GraphNodeKind.SpawnableGroup || GameIoSchema.IsSignalValueSource(source, port)) return false;
        return TwoPointTransformLowering.IsNode(source.Kind) || EvenDirectionsLowering.IsNode(source.Kind) || ColorRampLowering.IsNode(source.Kind) || port is not null &&
            GraphNodeDefinition.Find(source.Kind)?.OutputPorts is { Count: > 1 } ports && ports[0].Id != port;
    }
}
