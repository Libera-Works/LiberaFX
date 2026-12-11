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
        return graph with { Nodes = graph.Nodes.Select(node => BindNode(node, table)).ToArray() };
    }

    private static bool Contains(GraphSnapshot graph) =>
        graph.Nodes.Any(node => node.Kind.Value == Kind || node.ChildGraph is { } child && Contains(child));

    private static GraphNodeSnapshot BindNode(GraphNodeSnapshot node, PointSetTable table)
    {
        if (node.ChildGraph is { } child && Contains(child)) node = node with { ChildGraph = Bind(child, table) };
        if (node.Kind.Value != Kind) return node;
        var name = node.Parameters?.FirstOrDefault(p => p.Id == "pointSet")?.Value is { ValueKind: JsonValueKind.String } text
            ? (text.GetString() ?? "").Trim() : "";
        if (name.Length == 0) throw new InvalidDataException($"'{node.Name}' needs a Point Set: choose one from the Attribute Graph.");
        var index = table.IndexOf(name);
        if (index < 0) throw new InvalidDataException($"Point Set '{name}' is not in the Attribute Graph. Add a Point Set Output named '{name}'.");
        return node with
        {
            Parameters = [.. node.Parameters?.Where(p => p.Id != "set") ?? [], new NodeParameterSnapshot("set", "float", JsonSerializer.SerializeToElement((double)index))]
        };
    }
}
