using System.Text.Json;

namespace LiberaFx.Models.Graph;

/// <summary>
/// The Normal slot of a material's Result (#490), as the editor tells about it: which nodes feed it and so see the surface's own normal, a slot
/// that nothing looks at, and a normal picture on a surface without a UV.
/// </summary>
internal static class NormalSlot
{
    public const string FeedsKey = "PictureNodes.Normal.Feeds", UnreadKey = "PictureNodes.Normal.Unread", NoUvKey = "PictureNodes.Normal.NoUv";

    /// <summary>Whether a node stands before the Normal slot of the Result of its graph.</summary>
    public static bool Feeds(GraphSnapshot graph, Guid node) => Before(PictureGroups.Flatten(graph, strict: false), ProceduralPixelGraph.NormalPort).Contains(node);

    /// <summary>The nodes that look at a normal and feed the slot, so that they see the surface's own whatever they are set to.</summary>
    public static IEnumerable<Guid> SeeTheSurface(GraphSnapshot graph)
    {
        graph = PictureGroups.Flatten(graph, strict: false);
        var before = Before(graph, ProceduralPixelGraph.NormalPort);
        return graph.Nodes.Where(node => before.Contains(node.Id) && Looks(node)).Select(node => node.Id);
    }

    /// <summary>The Result whose slot has a wire that nothing in the picture looks at.</summary>
    public static Guid? Unread(GraphSnapshot graph)
    {
        graph = PictureGroups.Flatten(graph, strict: false);
        if (graph.Nodes.FirstOrDefault(node => ProceduralPixelGraph.IsResult(node.Kind)) is not { } result || !Wired(graph, result.Id)) return null;
        return Read(graph, result) ? null : result.Id;
    }

    /// <summary>The nodes of this level that draw metaballs with a material whose slot reads a normal picture. A metaball has no UV to lay it along.</summary>
    public static IEnumerable<(Guid Node, string Material)> WithoutUv(GraphSnapshot level)
    {
        foreach (var holder in level.Nodes.Where(node => RendererInputs.IsHolder(node.Kind) && node.ChildGraph is not null))
            foreach (var card in holder.ChildGraph!.Nodes.Where(node => GraphNodeDefinition.Find(node.Kind)?.TypeName?.EndsWith("MetaballRenderer", StringComparison.Ordinal) == true))
                if (RendererInputs.OuterPin(holder.ChildGraph, card.Id, RendererInputs.MaterialPort) is { } pin &&
                    level.Connections.FirstOrDefault(edge => edge.TargetNodeId == holder.Id && edge.TargetPortId == pin) is { } wire &&
                    level.Nodes.FirstOrDefault(node => node.Id == wire.SourceNodeId) is { ChildGraph: { } inside } material &&
                    ProceduralResourceSchema.Name(material.Kind) == "ProceduralMaterial" && PictureGroups.Flatten(inside, strict: false) is var graph &&
                    graph.Nodes.FirstOrDefault(node => ProceduralPixelGraph.IsResult(node.Kind)) is { } result &&
                    Wired(graph, result.Id) && Read(graph, result) && !Is(result, ProceduralPixelGraph.NormalIsParameter, ProceduralPixelGraph.NormalIs[1]))
                    yield return (holder.Id, material.Name);
    }

    private static bool Wired(GraphSnapshot graph, Guid result) =>
        graph.Connections.Any(edge => edge.TargetNodeId == result && edge.TargetPortId == ProceduralPixelGraph.NormalPort);

    private static bool Looks(GraphNodeSnapshot node) => ProceduralPixelGraph.Operator(node.Kind) is { } kind && ProceduralResourceSchema.HasNormalChoice(kind);

    private static bool Read(GraphSnapshot graph, GraphNodeSnapshot result)
    {
        var channels = result.Parameters?.FirstOrDefault(value => value.Id == "channels")?.Value.ValueKind == JsonValueKind.True;
        var shown = Before(graph, channels ? ["r", "g", "b", "a"] : ["color"]);
        return graph.Nodes.Any(node => shown.Contains(node.Id) && Looks(node) && !Is(node, "normal", "surface"));
    }

    private static bool Is(GraphNodeSnapshot node, string parameter, string value) =>
        node.Parameters?.FirstOrDefault(item => item.Id == parameter)?.Value is { ValueKind: JsonValueKind.String } saved && saved.GetString() == value;

    private static HashSet<Guid> Before(GraphSnapshot graph, params string[] ports)
    {
        var found = new HashSet<Guid>();
        if (graph.Nodes.FirstOrDefault(node => ProceduralPixelGraph.IsResult(node.Kind)) is not { } result) return found;
        var incoming = graph.Connections.ToLookup(edge => edge.TargetNodeId);
        var open = new Stack<Guid>(incoming[result.Id].Where(edge => ports.Contains(edge.TargetPortId)).Select(edge => edge.SourceNodeId));
        while (open.TryPop(out var id))
            if (found.Add(id))
                foreach (var edge in incoming[id]) open.Push(edge.SourceNodeId);
        return found;
    }
}
