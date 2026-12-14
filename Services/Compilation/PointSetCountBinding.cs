using System.Text.Json;
using LiberaFx.Models.Graph;

namespace LiberaFx.Services.Compilation;

// #101 Point Set Count (Emission graphs): resolves each node's Point Set name to its index in the scope's table (the
// hidden "set" parameter), which the custom node reads with the counts the particle world publishes.
public static class PointSetCountBinding
{
    public const string Kind = "PointSetCount";

    public static GraphSnapshot Bind(GraphSnapshot graph, PointSetTable table)
    {
        if (!Contains(graph)) return graph;
        // #175: Event Points of GPU particles reach the CPU 2-3 frames late and a busy readback skips a frame, so their
        // cumulative count ("events") is not available on the CPU.
        var gpuEvents = table.Sets.Where(set => set.Events != 0 && set.ParticleSystem is { } system && GpuSystemNamed(graph, system))
            .Select(set => set.Name).ToHashSet(StringComparer.Ordinal);
        return Bind(graph, table, gpuEvents);
    }

    private static GraphSnapshot Bind(GraphSnapshot graph, PointSetTable table, HashSet<string> gpuEvents) =>
        graph with { Nodes = graph.Nodes.Select(node => BindNode(node, table, gpuEvents)).ToArray() };

    private static bool GpuSystemNamed(GraphSnapshot graph, string name) =>
        graph.Nodes.Any(node => node.KindDomain == "GpuParticle" && node.Name == name ||
            node.ChildGraph is { } child && GpuSystemNamed(child, name));

    private static bool Contains(GraphSnapshot graph) =>
        graph.Nodes.Any(node => node.Kind.Value == Kind || node.ChildGraph is { } child && Contains(child));

    private static GraphNodeSnapshot BindNode(GraphNodeSnapshot node, PointSetTable table, HashSet<string> gpuEvents)
    {
        if (node.ChildGraph is { } child && Contains(child)) node = node with { ChildGraph = Bind(child, table, gpuEvents) };
        if (node.Kind.Value != Kind) return node;
        var name = node.Parameters?.FirstOrDefault(p => p.Id == "pointSet")?.Value is { ValueKind: JsonValueKind.String } text
            ? (text.GetString() ?? "").Trim() : "";
        if (name.Length == 0) throw new InvalidDataException($"'{node.Name}' needs a Point Set: choose one from the Attribute Graph.");
        var index = table.IndexOf(name);
        if (index < 0) throw new InvalidDataException($"Point Set '{name}' is not in the Attribute Graph. Add a Point Set Output named '{name}'.");
        if (gpuEvents.Contains(name) && node.Parameters?.FirstOrDefault(p => p.Id == "domain")?.Value is { ValueKind: JsonValueKind.String } domain &&
            domain.GetString() == "events")
            throw new InvalidDataException($"Point Set '{name}' holds the Event Points of GPU particles: their running count (Events) is not available on the CPU. Count Points instead (this frame's events, read back 2-3 frames late), or read the set from GPU particles.");
        return node with
        {
            Parameters = [.. node.Parameters?.Where(p => p.Id != "set") ?? [], new NodeParameterSnapshot("set", "float", JsonSerializer.SerializeToElement((double)index))]
        };
    }
}
