using LiberaFx.Models.Graph;

namespace LiberaFx.Converter.Cpu;

// #208 (docs/design/collide-shapes.md, "Radius from the size"): Collide Plane, Sphere, Box and Scene Depth take their radius
// from the particle's size with Radius from Size on: min(Size.x, Size.y) × Size Factor / 2, as ordinary math nodes wired to
// Radius, so the runtime nodes stay as they are. The GPU form is LiberaFx.Converter.Gpu GpuCollideRadius.
public static partial class CpuParticleCompilation
{
    private static bool HasSizeRadius(GraphNodeSnapshot node) =>
        CpuParticleSchema.Name(node.Kind) is "CollidePlane" or "CollideSphere" or "CollideBox" or "CollideSceneDepth" or "CollideField" &&
        node.Parameters?.FirstOrDefault(parameter => parameter.Id == "radiusFromSize")?.Value.ValueKind == System.Text.Json.JsonValueKind.True;

    internal static GraphSnapshot LowerCollideRadius(GraphSnapshot graph)
    {
        var collides = graph.Nodes.Where(HasSizeRadius).ToArray();
        if (collides.Length == 0) return graph;
        var nodes = graph.Nodes.ToList();
        var ids = collides.Select(node => node.Id).ToHashSet();
        // Radius gives way, also when something is wired to it.
        var edges = graph.Connections.Where(edge => !(ids.Contains(edge.TargetNodeId) && edge.TargetPortId == "radius")).ToList();
        var first = new GoalBuilder(collides[0], nodes, edges);
        var size = WrittenSize(graph, ids) is { } written
            ? new GoalBuilder.Source(written.SourceNodeId, written.SourcePortId)
            : first.Read("CpuParticleSize", "collideSize");
        var split = first.Node("BreakVector2", "collideSplit");
        first.Wire(size, split, "a");
        var smaller = first.Op("Min", "collideSmaller", ("a", new(split, "x")), ("b", new(split, "y")));
        foreach (var node in collides)
        {
            var builder = new GoalBuilder(node, nodes, edges);
            var factor = node.Parameters!.FirstOrDefault(parameter => parameter.Id == "sizeFactor") is null ? 1 : Number(node, "sizeFactor");
            builder.Wire(builder.Op("Multiply", "collideRadius", ("a", smaller), ("b", builder.Constant("collideFactor", factor / 2))), node.Id, "radius");
        }
        return graph with { Nodes = nodes.ToArray(), Connections = edges.ToArray() };
    }

    /// <summary>The wire to the Size this stage gives every particle, so a growing particle rests on the surface in the same
    /// step. Null reads the size before the step: nothing writes Size, only some particles or several cards do, or the size
    /// depends on such a collision itself.</summary>
    private static GraphConnectionSnapshot? WrittenSize(GraphSnapshot graph, HashSet<Guid> collides)
    {
        if (graph.Nodes.Any(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleSetSize")) return null;
        var nodes = graph.Nodes.ToDictionary(node => node.Id);
        string Kind(Guid id) => nodes.TryGetValue(id, out var node) ? CpuParticleSchema.Name(node.Kind) : "";
        var writes = graph.Connections.Where(edge => edge.TargetPortId == "size" && Kind(edge.TargetNodeId) == "CpuParticleAttributesOutput").ToArray();
        if (writes.Length != 1) return null;
        var incoming = graph.Connections.ToLookup(edge => edge.TargetNodeId);
        // Always: only Stage Outputs stand between the stage's start and the card.
        var walked = new HashSet<Guid>();
        for (var at = writes[0].TargetNodeId; Kind(at) != "CpuParticleStageEvent";)
        {
            if (Kind(at) != "CpuParticleAttributesOutput" || !walked.Add(at)) return null;
            var signals = incoming[at].Where(edge => edge.TargetPortId is "signal" or null).ToArray();
            if (signals.Length != 1) return null;
            at = signals[0].SourceNodeId;
        }
        var seen = new HashSet<Guid>();
        var open = new Stack<Guid>([writes[0].SourceNodeId]);
        while (open.TryPop(out var id))
        {
            if (collides.Contains(id)) return null;
            if (!seen.Add(id)) continue;
            foreach (var edge in incoming[id]) open.Push(edge.SourceNodeId);
        }
        return writes[0];
    }
}
