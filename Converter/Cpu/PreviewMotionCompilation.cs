using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using LiberaFx.Models.Graph;

namespace LiberaFx.Converter.Cpu;

/// <summary>
/// Compiles the preview's Motion graph (#187) into a Render Graph program ("LFRG"), as Point Attributes and Custom Topology do.
/// The outputs of Preview Copy become custom slots that the editor fills for each copy; the matrix leaves as four Float3
/// outputs, the columns of <see cref="RenderGraphCompilation.MatrixColumns"/>. The program is run in the editor only.
/// </summary>
public static class PreviewMotionCompilation
{
    /// <summary>The custom slots of a copy, by the output of Preview Copy that each one is.</summary>
    public static readonly IReadOnlyList<string> Slots = ["index", "count", "loop", "seed"];

    public static RenderGraphCompilation.Result Compile(GraphSnapshot graph)
    {
        if (NodeAvailability.Problems(graph, NodePlace.PreviewMotion, []).FirstOrDefault() is { } problem)
            throw NodeAvailability.NodeError(NodeAvailability.Describe(problem), problem.Node.Id, problem.Path);
        RenderGraphSchema.Validate(PreviewMotionGraph.Container(graph));
        return RenderGraphCompilation.Compile(PreviewMotionGraph.Container(Rewrite(graph)));
    }

    private static GraphSnapshot Rewrite(GraphSnapshot graph)
    {
        graph = GroupBoundaryLowering.Lower(RerouteLowering.Lower(FixedChoiceLowering.Lower(graph)));
        graph = ParticleRandomLowering.Lower(graph, NodePlace.PreviewMotion);
        var copies = graph.Nodes.Where(node => node.Kind.Value == PreviewMotionGraph.CopyKind).Select(node => node.Id).ToHashSet();
        if (copies.Count == 0) return graph;
        var nodes = graph.Nodes.Where(node => !copies.Contains(node.Id)).ToList();
        var definition = GraphNodeDefinition.All.Single(item => item.Namespace == "LiberaFx" && item.TypeName == RenderGraphSchema.ParticleCustomKind);
        var slots = new Dictionary<string, Guid>(StringComparer.Ordinal);
        Guid Slot(string? port)
        {
            var index = port is null ? -1 : Slots.ToList().IndexOf(port);
            if (index < 0) throw new InvalidDataException($"Preview Copy has no output '{port}'.");
            if (slots.TryGetValue(port!, out var existing)) return existing;
            var id = new Guid(SHA256.HashData(Encoding.UTF8.GetBytes("LiberaFx.preview.motion:" + port)).AsSpan(0, 16), true);
            nodes.Add(new(id, definition.Kind, "Preview Copy: " + port, 0, 0, definition.PortType, definition.PortCategory,
                Parameters: [new("slot", "int", JsonSerializer.SerializeToElement(index))]));
            slots.Add(port!, id);
            return id;
        }
        var edges = graph.Connections.Select(edge => copies.Contains(edge.SourceNodeId)
            ? edge with { SourceNodeId = Slot(edge.SourcePortId), SourcePortId = null } : edge).ToArray();
        return graph with { Nodes = nodes, Connections = edges };
    }
}
