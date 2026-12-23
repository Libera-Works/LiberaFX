using System.Text.Json;
using LiberaFx.Models.Graph;
using LiberaFx.Converter.Cpu;

namespace LiberaFx.Services.Gpu;

/// <summary>
/// #212 indirect GPU spawn (docs/design/gpu-event-spawn.md): in the Emission graph of a GPU particle system,
/// Point Set Count (Events so far) of a GPU Event Points set, times a constant K (or alone, K = 1), added into the
/// Requested total, becomes the program's event spawn: K children per event, decided on the GPU. The term leaves the
/// host emission graph (it becomes 0 there). Any other use of that count stays the #175 compile error.
/// The same in every Spawnable Group: its systems count the events of the group's own systems.
/// </summary>
public static class GpuEventSpawnLowering
{
    /// <summary>Compile-time only: the program's event spawn { Set, PerEvent }, as JSON text.</summary>
    public const string ParameterId = "liberafxEventSpawn";
    public const int MaximumPerEvent = 1024;

    public sealed record EventSpawn(int Set, int PerEvent);

    public static GraphSnapshot Bind(GraphSnapshot graph, PointSetTable table)
    {
        var gpuEvents = GpuPointSetSources.GpuEventSets(graph, table);
        return gpuEvents.Count == 0 ? graph : Bind(graph, graph, table, gpuEvents);
    }

    // `scope`: the effect or the Spawnable Group that `graph` belongs to.
    private static GraphSnapshot Bind(GraphSnapshot graph, GraphSnapshot scope, PointSetTable table, HashSet<string> gpuEvents)
    {
        var changed = false;
        var nodes = graph.Nodes.Select(node =>
        {
            if (GpuPointSetSources.IsGpuSystem(node) && node.ChildGraph is { } child && ParticleEmission.Stage(child) is { ChildGraph: { } emission } stage)
            {
                var (lowered, spawn) = Lower(node.Name, emission, table, gpuEvents);
                if (spawn is null) return node;
                var set = table.Sets[spawn.Set];
                if (!GpuPointSetSources.MakesEvents(scope, set))
                    throw new InvalidDataException($"GPU particles '{node.Name}' counts the events of '{set.Name}', but '{set.ParticleSystem}' makes them in another place: put both {(set.Spray is null ? "into the same Spawnable Group, or both " : "")}outside of the groups.");
                changed = true;
                var stageNode = stage with { ChildGraph = lowered };
                return node with
                {
                    ChildGraph = child with { Nodes = child.Nodes.Select(n => n.Id == stage.Id ? stageNode : n).ToArray() },
                    Parameters = [.. node.Parameters?.Where(p => p.Id != ParameterId) ?? [],
                        new NodeParameterSnapshot(ParameterId, "string", JsonSerializer.SerializeToElement(JsonSerializer.Serialize(spawn)))]
                };
            }
            if (node.ChildGraph is { } nested)
            {
                var bound = Bind(nested, node.Kind == GraphNodeKind.SpawnableGroup ? nested : scope, table, gpuEvents);
                if (!ReferenceEquals(bound, nested)) { changed = true; return node with { ChildGraph = bound }; }
            }
            return node;
        }).ToArray();
        return changed ? graph with { Nodes = nodes } : graph;
    }

    /// <summary>The program's event spawn, or null.</summary>
    public static EventSpawn? Read(GraphNodeSnapshot node) =>
        node.Parameters?.FirstOrDefault(parameter => parameter.Id == ParameterId)?.Value is { ValueKind: JsonValueKind.String } text
            ? JsonSerializer.Deserialize<EventSpawn>(text.GetString() ?? "null") : null;

    private static string? Text(GraphNodeSnapshot node, string id) =>
        node.Parameters?.FirstOrDefault(p => p.Id == id)?.Value is { ValueKind: JsonValueKind.String } text ? (text.GetString() ?? "").Trim() : null;

    private static (GraphSnapshot Graph, EventSpawn? Spawn) Lower(string system, GraphSnapshot emission, PointSetTable table,
        HashSet<string> gpuEvents)
    {
        var counts = emission.Nodes.Where(node => node.Kind.Value == PointSetCountBinding.Kind && Text(node, "domain") == "events" &&
            Text(node, "pointSet") is { } name && gpuEvents.Contains(name)).ToArray();
        if (counts.Length == 0) return (emission, null);
        if (counts.Length > 1)
            throw new InvalidDataException($"GPU particles '{system}': their Emission counts the events of GPU particles more than once. One Point Set Count (Events so far) × K spawns K children per event on the GPU.");
        var count = counts[0];
        var name = Text(count, "pointSet")!;
        var perEvent = PerEvent(system, emission, count, name);
        // The count leaves the host graph: the input it fed reads 0, so the host's own children stay as they were.
        var edge = emission.Connections.Single(e => e.SourceNodeId == count.Id);
        var lowered = emission with
        {
            Nodes = emission.Nodes.Where(node => node.Id != count.Id).Select(node => node.Id != edge.TargetNodeId || edge.TargetPortId is null ? node : node with
            {
                Parameters = [.. node.Parameters?.Where(p => p.Id != edge.TargetPortId) ?? [],
                    new NodeParameterSnapshot(edge.TargetPortId!, "float", JsonSerializer.SerializeToElement(0d))]
            }).ToArray(),
            Connections = emission.Connections.Where(e => e.SourceNodeId != count.Id && e.TargetNodeId != count.Id).ToArray()
        };
        return (lowered, new EventSpawn(table.IndexOf(name), perEvent));
    }

    // Count → (Multiply by a constant K) → Add … → the output, every step with one consumer; anything else is an error.
    private static int PerEvent(string system, GraphSnapshot emission, GraphNodeSnapshot count, string set)
    {
        InvalidDataException Shape() => new($"GPU particles '{system}' count the events of '{set}' (GPU particles) in their Emission: add Point Set Count (Events so far) × K into the Requested total, with K a whole number from 1 to {MaximumPerEvent}, to spawn K children per event on the GPU. The count cannot be used otherwise: it never reaches the CPU.");
        GraphConnectionSnapshot Single(GraphNodeSnapshot node)
        {
            var outgoing = emission.Connections.Where(edge => edge.SourceNodeId == node.Id).ToArray();
            return outgoing.Length == 1 ? outgoing[0] : throw Shape();
        }
        var nodes = emission.Nodes.ToDictionary(node => node.Id);
        var edge = Single(count);
        var next = nodes[edge.TargetNodeId];
        var perEvent = 1.0;
        if (next.Kind.Value == "Multiply")
        {
            var other = edge.TargetPortId == "a" ? "b" : edge.TargetPortId == "b" ? "a" : throw Shape();
            if (emission.Connections.Any(e => e.TargetNodeId == next.Id && e.TargetPortId == other)) throw Shape();
            perEvent = next.Parameters?.FirstOrDefault(p => p.Id == other)?.Value is { ValueKind: JsonValueKind.Number } value ? value.GetDouble() : 1;
            if (!double.IsFinite(perEvent) || perEvent < 1 || perEvent > MaximumPerEvent || Math.Truncate(perEvent) != perEvent) throw Shape();
            next = nodes[Single(next).TargetNodeId];
        }
        while (next.Kind.Value == "Add") next = nodes[Single(next).TargetNodeId];
        if (next.Kind.Value != "GroupOutputFloat") throw Shape();
        return (int)perEvent;
    }
}
