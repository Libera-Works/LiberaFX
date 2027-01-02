using System.Text.Json;
using LiberaFx.Models.Graph;

namespace LiberaFx.Converter.Cpu;

/// <summary>One orientation pin of Render Output and the nodes upstream of it (empty: not connected).</summary>
public sealed record RenderGraphOrientationSlot(string Id, string Name, IReadOnlyList<string> Sources);

/// <summary>
/// What drives a renderer's orientation (#128): each orientation pin of Render Output with the nodes that feed it,
/// the particle attributes and view they read, and, for a ribbon, what points without a Normal fall back to.
/// </summary>
public sealed record RenderGraphOrientationSummary(
    IReadOnlyList<RenderGraphOrientationSlot> Slots, IReadOnlyList<string> Reads, string? RibbonFallback)
{
    /// <summary>Ribbon fallbacks: the Ribbon renderer's own facing for points whose Normal is zero or unconnected.</summary>
    public const string CameraFallback = "camera", FixedUpFallback = "fixedUp", CrossFallback = "crossRibbon";

    /// <summary>The orientation pins of Render Output: Right and Up of a sprite, the three axes of a model, Normal and Width Direction of a ribbon; null for the others.</summary>
    private static IReadOnlyList<string>? Pins(GraphNodeKind renderer)
    {
        if (GraphNodeDefinition.Find(renderer)?.RenderGraph is not { } contract) return null;
        bool Has(params string[] ids) => ids.All(id => contract.Find(id) is { PortType: "FloatX3" });
        return Has("right", "up") ? ["right", "up"] : Has("xAxis", "yAxis", "zAxis") ? ["xAxis", "yAxis", "zAxis"] : contract.Strip && Has("normal") ? ["normal", "widthDirection"] : null;
    }

    /// <summary>
    /// The summary of a renderer node (its authored Render Graph, or the default one). Null when its contract has
    /// no orientation pins (topology rules), and for metaballs that are balls.
    /// </summary>
    public static RenderGraphOrientationSummary? Describe(GraphNodeSnapshot renderer)
    {
        if (Pins(renderer.Kind) is not { } pins || MetaballRenderer.Is(renderer.Kind) && !MetaballRenderer.HasShape(renderer)) return null;
        var contract = GraphNodeDefinition.Find(renderer.Kind)!.RenderGraph!;
        var graph = renderer.ChildGraph ?? RenderGraphSchema.CreateDefault(renderer.Kind);
        var byId = graph.Nodes.ToDictionary(node => node.Id);
        var output = graph.Nodes.FirstOrDefault(node => node.Kind.Value == RenderGraphSchema.OutputKind);
        var reads = new SortedSet<string>(StringComparer.Ordinal);
        var slots = new List<RenderGraphOrientationSlot>();
        foreach (var id in pins)
        {
            if (contract.Find(id) is not { } slot) continue;
            var sources = new List<string>();
            var edge = output is null ? null : graph.Connections.FirstOrDefault(item => item.TargetNodeId == output.Id && item.TargetPortId == id);
            if (edge is not null) Walk(edge.SourceNodeId, edge.SourcePortId, graph, byId, sources, reads, []);
            if (edge is null && slot.Optional) continue;
            slots.Add(new(id, slot.Name, sources));
        }
        string? fallback = null;
        if (contract.Strip)
        {
            bool Flag(string id) => renderer.Parameters?.FirstOrDefault(parameter => parameter.Id == id)?.Value is { } value
                ? value.ValueKind == JsonValueKind.True
                : GraphNodeDefinition.Find(renderer.Kind)!.Parameters.FirstOrDefault(parameter => parameter.Id == id)?.DefaultValue is
                    { ValueKind: JsonValueKind.True };
            fallback = Flag("crossRibbon") ? CrossFallback : Flag("cameraFacing") ? CameraFallback : FixedUpFallback;
        }
        return new(slots, reads.ToArray(), fallback);
    }

    // Upstream nodes in the order met (depth first), each once; Render Particle / Render View / Render Context are
    // reported as what they read.
    private static void Walk(Guid id, string? port, GraphSnapshot graph, IReadOnlyDictionary<Guid, GraphNodeSnapshot> byId,
        List<string> sources, SortedSet<string> reads, HashSet<Guid> seen)
    {
        if (!byId.TryGetValue(id, out var node)) return;
        var kind = node.Kind.Value;
        if (kind == RenderGraphSchema.ParticleKind)
        {
            var read = "Render Particle." + (port ?? "?");
            reads.Add(read);
            if (!sources.Contains(read)) sources.Add(read);
            return;
        }
        if (kind is RenderGraphSchema.ViewKind or RenderGraphSchema.ContextKind)
        {
            var read = (kind == RenderGraphSchema.ViewKind ? "Render View." : "Render Context.") + (port ?? "?");
            reads.Add(read);
            if (!sources.Contains(read)) sources.Add(read);
            return;
        }
        if (!seen.Add(id)) return;
        sources.Add(Label(node));
        // Unconnected Position / Velocity / Tangent of orientation nodes read the particle (or the view) implicitly.
        foreach (var implicitRead in ImplicitReads(node, graph))
        {
            reads.Add(implicitRead);
            if (!sources.Contains(implicitRead)) sources.Add(implicitRead);
        }
        // A group is one source with its name; what the nodes inside read belongs to it.
        if (node.Kind == GraphNodeKind.GraphGroup && node.ChildGraph is { } inside) Reads(inside);
        foreach (var edge in graph.Connections.Where(edge => edge.TargetNodeId == id))
            Walk(edge.SourceNodeId, edge.SourcePortId, graph, byId, sources, reads, seen);

        void Reads(GraphSnapshot group)
        {
            foreach (var item in group.Nodes)
            {
                reads.UnionWith(ImplicitReads(item, group));
                if (item.Kind.Value is RenderGraphSchema.ParticleKind or RenderGraphSchema.ViewKind or RenderGraphSchema.ContextKind)
                    reads.UnionWith(group.Connections.Where(edge => edge.SourceNodeId == item.Id).Select(edge => item.Kind.Value switch
                        { RenderGraphSchema.ParticleKind => "Render Particle.", RenderGraphSchema.ViewKind => "Render View.", _ => "Render Context." } + (edge.SourcePortId ?? "?")));
                if (item.ChildGraph is { } child) Reads(child);
            }
        }
    }

    private static string Label(GraphNodeSnapshot node)
    {
        var definition = GraphNodeDefinition.Find(node.Kind);
        var name = string.IsNullOrWhiteSpace(node.Name) ? definition?.Name ?? node.Kind.Value : node.Name;
        if (node.Kind.Value is not (RenderGraphOrientationLowering.FacingKind or RenderGraphOrientationLowering.RibbonFacingKind)) return name;
        var mode = node.Parameters?.FirstOrDefault(parameter => parameter.Id == "mode")?.Value is { ValueKind: JsonValueKind.Number } value
            ? value.GetInt32() : 0;
        var modeName = node.Kind.Value == RenderGraphOrientationLowering.FacingKind
            ? mode switch { 1 => "Velocity", 2 => "Axis", 3 => "Target", _ => "Camera" }
            : mode switch { 1 => "Target", 2 => "Axis", _ => "Camera" };
        return $"{name} ({modeName})";
    }

    private static IEnumerable<string> ImplicitReads(GraphNodeSnapshot node, GraphSnapshot graph)
    {
        bool Wired(string port) => graph.Connections.Any(edge => edge.TargetNodeId == node.Id && edge.TargetPortId == port);
        var mode = node.Parameters?.FirstOrDefault(parameter => parameter.Id == "mode")?.Value is { ValueKind: JsonValueKind.Number } value
            ? value.GetInt32() : 0;
        if (node.Kind.Value == RenderGraphOrientationLowering.FacingKind)
        {
            yield return "Render View.matrix";
            if (mode != RenderGraphOrientationLowering.Camera && !Wired("position")) yield return "Render Particle.position";
            if (mode == RenderGraphOrientationLowering.Velocity && !Wired("velocity")) yield return "Render Particle.velocity";
        }
        else if (node.Kind.Value == RenderGraphOrientationLowering.RibbonFacingKind)
        {
            if (mode == RenderGraphOrientationLowering.RibbonCamera) yield return "Render View.matrix";
            if (!Wired("position")) yield return "Render Particle.position";
            if (!Wired("tangent")) yield return "Render Particle.tangent";
        }
    }
}
