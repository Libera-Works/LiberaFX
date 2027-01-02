using System.Text.Json;
using LiberaFx.Converter.Cpu;

namespace LiberaFx.Models.Graph;

/// <summary>
/// #396: what the Problems list says about a CPU Particle whose Emitter Matrix is connected while none of its stages reads
/// it. The matrix is a value for the stages, not a placement: the particles then stay at the effect's origin wherever the
/// owner is. A GPU Particle's Spawn position always goes through it, and a connected Draw Matrix places the particles. No hint
/// either when the position comes from a value of the effect graph or from points that are in the world already (events,
/// other particles, points of the game), or when a renderer draws the particles around the camera (Bounds: Camera): there the connection does nothing, but the particles are where they belong. And none for a system
/// that reads a World Field or collides with a shape of its own (Collide Box, Collide Plane...): these stay at the effect's
/// origin too, and particles that went on with the owner would leave them.
/// </summary>
internal static class EmitterMatrixHints
{
    public const string TextKey = "Cpu.EmitterMatrixUnread";

    /// <summary>The particle systems of this graph, and of the groups in it, with the node of this graph that holds each. An
    /// Effect node's own file is where its hint belongs.</summary>
    /// <param name="root">The whole effect, whose Attribute Graph has the Point Sets; asked only when a system reads one.</param>
    public static IEnumerable<(Guid NodeId, GraphNodeSnapshot System)> Of(GraphSnapshot graph, Func<GraphSnapshot> root)
    {
        foreach (var node in graph.Nodes)
        {
            if (CpuParticleSchema.IsContainer(node.Kind))
            {
                if (Wired(graph, node.Id, "emitterMatrix") && !Wired(graph, node.Id, "drawMatrix") && !Reads(node.ChildGraph) &&
                    !StaysWithEffect(node.ChildGraph) && !Placed(node.ChildGraph, root))
                    yield return (node.Id, node);
            }
            else if ((node.Kind == GraphNodeKind.GraphGroup || node.Kind == GraphNodeKind.SpawnableGroup) &&
                     EffectNodeSchema.TryRead(node) is null && node.ChildGraph is { } child)
                foreach (var (_, system) in Of(child, root)) yield return (node.Id, system);
        }
    }

    private static bool Wired(GraphSnapshot graph, Guid node, string port) =>
        graph.Connections.Any(edge => edge.TargetNodeId == node && edge.TargetPortId == port);

    private static bool StaysWithEffect(GraphSnapshot? graph) => graph is not null && graph.Nodes.Any(node =>
        CpuParticleSchema.Name(node.Kind) is "CpuParticleWorldField" or "CollideField" ||
        CpuParticleSchema.Name(node.Kind) is "CollidePlane" or "CollideSphere" or "CollideBox" || StaysWithEffect(node.ChildGraph));

    // Whether what the position is made of has a place of its own, at Spawn or in Update. Without a position the particles
    // start at the origin.
    private static bool Placed(GraphSnapshot? system, Func<GraphSnapshot> root) => system is not null && system.Nodes.Any(node =>
        CpuParticleSchema.Name(node.Kind) is "CpuParticleSpawn" or "CpuParticleUpdate" && node.ChildGraph is { } stage && PlacedIn(stage, root) ||
        node.Parameters?.Any(value => value.Id == RendererBounds.ModeParameterId && value.Value.ValueKind == JsonValueKind.String && value.Value.GetString() == RendererBounds.Camera) == true);

    private static bool PlacedIn(GraphSnapshot stage, Func<GraphSnapshot> root)
    {
        var byId = stage.Nodes.ToDictionary(node => node.Id);
        var open = new Stack<Guid>(stage.Connections.Where(edge => byId.TryGetValue(edge.TargetNodeId, out var target) &&
            CpuParticleSchema.Name(target.Kind) is var name && (name == "CpuParticleAttributesOutput" && edge.TargetPortId == "position" ||
                name == "CpuParticleSetPosition" && edge.TargetPortId != "signal")).Select(edge => edge.SourceNodeId));
        var seen = new HashSet<Guid>();
        while (open.TryPop(out var id))
        {
            if (!seen.Add(id) || !byId.TryGetValue(id, out var node)) continue;
            if (HasPlace(node, root)) return true;
            foreach (var edge in stage.Connections.Where(edge => edge.TargetNodeId == id)) open.Push(edge.SourceNodeId);
        }
        return false;
    }

    private static bool HasPlace(GraphNodeSnapshot node, Func<GraphSnapshot> root) => CpuParticleSchema.Name(node.Kind) is "CpuParticleInputVector3" or "CpuParticleInputVector4" ||
        node.Parameters?.Any(value => value.Id == "pointSet" && value.Value.ValueKind == JsonValueKind.String && InWorld(root(), value.Value.GetString()!)) == true ||
        node.ChildGraph?.Nodes.Any(inner => HasPlace(inner, root)) == true;

    // Whether a Point Set is made of points that others place.
    private static bool InWorld(GraphSnapshot root, string set)
    {
        if (GraphLayers.Find(root, GraphLayer.Attribute)?.ChildGraph is not { } graph) return false;
        var open = new Stack<Guid>(graph.Nodes.Where(node => node.Kind.Value == PointSetTable.OutputKind && PointSetTable.OutputName(node) == set).Select(node => node.Id));
        var seen = new HashSet<Guid>();
        while (open.TryPop(out var id))
        {
            if (!seen.Add(id)) continue;
            if (graph.Nodes.Any(node => node.Id == id && node.Kind.Value is (PointSetTable.EventsKind or PointSetTable.ParticlesKind or PointSetTable.ExternalPointsKind))) return true;
            foreach (var edge in graph.Connections.Where(edge => edge.TargetNodeId == id)) open.Push(edge.SourceNodeId);
        }
        return false;
    }

    // Whether a stage, or a group in it, takes the matrix or something made from it.
    private static bool Reads(GraphSnapshot? graph) => graph is not null && graph.Nodes.Any(node => Reads(graph, node) || Reads(node.ChildGraph));

    private static bool Reads(GraphSnapshot graph, GraphNodeSnapshot node)
    {
        bool Out(params string[] ports) => graph.Connections.Any(edge => edge.SourceNodeId == node.Id && (edge.SourcePortId is null || ports.Contains(edge.SourcePortId)));
        if (CpuParticleSchema.Name(node.Kind) == "CpuParticleEmitterInput") return Out("position", "matrix", "trMatrix", "scale");
        if (TemporalValueSchema.IsContext(node.Kind)) return Out("matrix", "previousMatrix");
        if (node.Kind.Value == EmitShapes.NodeKind) return PointSetTable.EffectiveValue(node, "followEmitter").ValueKind == JsonValueKind.True;
        // Follow Curve goes along the curve as the emitter places it, unless it has a matrix of its own.
        return node.Kind.Value == "PointSetCurveFollow" && !Wired(graph, node.Id, "matrix");
    }
}
