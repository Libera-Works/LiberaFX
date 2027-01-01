using System.Text.Json;
using LiberaFx.Models.Graph;

namespace LiberaFx.Converter.Cpu;

internal static class RerouteLowering
{
    internal static bool IsAnyRerouteKind(string kind) =>
        kind is "Reroute" or "NamedRerouteDeclaration" or "NamedRerouteUsage";

    private static string GetRerouteName(GraphNodeSnapshot node) =>
        node.Parameters?.FirstOrDefault(parameter => parameter.Id == "name")?.Value is
            { ValueKind: JsonValueKind.String } value
            ? value.GetString()?.Trim() ?? string.Empty
            : string.Empty;

    /// <param name="keepOuterNames">A use of a name that the graph does not declare stays: it is one of the graph around.</param>
    public static GraphSnapshot Lower(GraphSnapshot graph, bool keepOuterNames = false)
    {
        var nodes = graph.Nodes.Select(node => node.ChildGraph is { } child
            ? node with { ChildGraph = Lower(child) }
            : node).ToArray();
        var declared = nodes.Where(node => node.Kind.Value == "NamedRerouteDeclaration").Select(GetRerouteName).ToHashSet(StringComparer.Ordinal);
        var rerouteNodes = nodes.Where(node => IsAnyRerouteKind(node.Kind.Value) &&
            !(keepOuterNames && node.Kind.Value == "NamedRerouteUsage" && !declared.Contains(GetRerouteName(node)))).ToDictionary(node => node.Id);
        if (rerouteNodes.Count == 0)
        {
            return ReferenceEquals(nodes, graph.Nodes) ? graph : graph with { Nodes = nodes };
        }

        var declarationsByName = new Dictionary<string, GraphNodeSnapshot>(StringComparer.Ordinal);
        foreach (var node in rerouteNodes.Values)
        {
            if (node.Kind.Value != "NamedRerouteDeclaration")
            {
                continue;
            }

            var name = GetRerouteName(node);
            if (!string.IsNullOrWhiteSpace(name))
            {
                declarationsByName.TryAdd(name, node);
            }
        }

        var incomingByReroute = new Dictionary<Guid, GraphConnectionSnapshot>();
        foreach (var edge in graph.Connections)
        {
            if (rerouteNodes.ContainsKey(edge.TargetNodeId))
            {
                incomingByReroute[edge.TargetNodeId] = edge;
            }
        }

        (Guid SourceNodeId, string? SourcePortId)? ResolveUpstream(Guid nodeId, string? portId)
        {
            var visited = new HashSet<Guid>();
            var currentId = nodeId;
            var currentPort = portId;
            while (rerouteNodes.TryGetValue(currentId, out var rerouteNode))
            {
                if (!visited.Add(currentId))
                {
                    throw new InvalidDataException("Reroute nodes cannot form a cycle.");
                }
                if (rerouteNode.Kind.Value == "NamedRerouteUsage")
                {
                    var name = GetRerouteName(rerouteNode);
                    if (string.IsNullOrWhiteSpace(name) || !declarationsByName.TryGetValue(name, out var declaration))
                    {
                        return null;
                    }
                    currentId = declaration.Id;
                    currentPort = "in";
                    continue;
                }
                if (!incomingByReroute.TryGetValue(currentId, out var edge))
                {
                    return null;
                }
                currentId = edge.SourceNodeId;
                currentPort = edge.SourcePortId;
            }
            return (currentId, currentPort);
        }

        var resolvedConnections = new List<GraphConnectionSnapshot>(graph.Connections.Count);
        foreach (var edge in graph.Connections)
        {
            if (rerouteNodes.ContainsKey(edge.TargetNodeId)) continue;
            if (rerouteNodes.ContainsKey(edge.SourceNodeId))
            {
                if (ResolveUpstream(edge.SourceNodeId, edge.SourcePortId) is { } upstream)
                {
                    resolvedConnections.Add(edge with
                    {
                        SourceNodeId = upstream.SourceNodeId,
                        SourcePortId = upstream.SourcePortId
                    });
                }
                continue;
            }
            resolvedConnections.Add(edge);
        }

        return graph with
        {
            Nodes = nodes.Where(node => !rerouteNodes.ContainsKey(node.Id)).ToArray(),
            Connections = resolvedConnections.ToArray()
        };
    }
}
