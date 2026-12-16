using System.Security.Cryptography;
using System.Text;
using LiberaFx.Models.Graph;

namespace LiberaFx.Services.Samples;

/// <summary>
/// Bundled samples follow their owner explicitly (#92): nothing places an effect at its actor implicitly.
/// Each scope that holds an unplaced system gets one Owner Matrix: particle systems emit from it in world
/// space (Emitter Matrix), so World Fields and topologies see world positions; fluids and Direct Draws,
/// which have no emitter, are placed by it (Draw Matrix). A Spawnable Group whose instances sit at the owner is anchored by
/// it too (#262 Instance Matrix pin: LOD distance, sort point, bounds centre). Pins that are already wired are left alone,
/// so a sample whose instances start elsewhere (a hit position, a burst centre) wires its own anchor first.
/// Fluids and Flow Map Fields are authored in a scope graph for brevity and moved into that scope's Local Field graph
/// first (#183); the Local Field graph gets its own Owner Matrix for them.
/// </summary>
public static class SampleOwnerWiring
{
    private static readonly Dictionary<string, string> Pins = new(StringComparer.Ordinal)
    {
        ["CpuParticle"] = "emitterMatrix", ["GpuParticle"] = "emitterMatrix",
        ["Fluid2D"] = "drawMatrix", ["Fluid3D"] = "drawMatrix", [DirectDrawSchema.KindName] = "drawMatrix",
        [GraphNodeKind.SpawnableGroup.Value] = InstanceMatrixLowering.PortId
    };

    public static GraphSnapshot Wire(GraphSnapshot graph, string sample) => Scope(MoveProviders(graph), sample);

    /// <summary>Moves the Fluid 2D / Fluid 3D / Flow Map Field nodes of each scope graph (the root, Spawnable Groups and the
    /// Graph Groups in them) into the scope's Local Field graph, adding it when needed.</summary>
    public static GraphSnapshot MoveProviders(GraphSnapshot graph) => MoveProviders(graph, scope: true);

    private static GraphSnapshot MoveProviders(GraphSnapshot graph, bool scope)
    {
        var nodes = graph.Nodes.Select(node => node.ChildGraph is { } child &&
                (node.Kind == GraphNodeKind.SpawnableGroup || node.Kind == GraphNodeKind.GraphGroup)
            ? node with { ChildGraph = MoveProviders(child, node.Kind == GraphNodeKind.SpawnableGroup) } : node).ToList();
        var moved = nodes.Where(node => LocalFieldScopes.IsProvider(node.Kind)).ToArray();
        if (moved.Length == 0) return graph with { Nodes = nodes.ToArray() };
        if (!scope) throw new InvalidOperationException("Sample fluids belong directly in the effect root or a Spawnable Group.");
        var ids = moved.Select(node => node.Id).ToHashSet();
        if (graph.Connections.Any(edge => ids.Contains(edge.SourceNodeId) || ids.Contains(edge.TargetNodeId)))
            throw new InvalidOperationException("Wire sample fluids after they are moved into the Local Field graph.");
        var rest = graph with { Nodes = nodes.Where(node => !ids.Contains(node.Id)).ToArray() };
        rest = GraphLayers.EnsureLocalField(rest, out var container);
        var local = container.ChildGraph ?? new GraphSnapshot([], []);
        var filled = container with { ChildGraph = local with { Nodes = [.. local.Nodes, .. moved] } };
        return rest with { Nodes = rest.Nodes.Select(node => node.Id == container.Id ? filled : node).ToArray() };
    }

    private static GraphSnapshot Scope(GraphSnapshot graph, string scope)
    {
        var nodes = graph.Nodes.Select(node => node.ChildGraph is { } child &&
                (node.Kind == GraphNodeKind.SpawnableGroup || node.Kind == GraphNodeKind.GraphGroup || node.Kind == GraphLayers.LocalFieldKind)
            ? node with { ChildGraph = Scope(child, scope + "/" + node.Id.ToString("N")) } : node).ToList();
        var edges = graph.Connections.ToList();
        var targets = nodes.Where(node => Pins.TryGetValue(node.Kind.Value, out var pin) &&
            !edges.Any(edge => edge.TargetNodeId == node.Id && edge.TargetPortId == pin)).ToArray();
        if (targets.Length == 0) return graph with { Nodes = nodes.ToArray() };
        var owner = nodes.FirstOrDefault(node => OwnerMatrixLowering.IsNode(node.Kind));
        if (owner is null)
        {
            var definition = GraphNodeDefinition.All.Single(item => item.TypeName == OwnerMatrixLowering.KindName);
            var id = new Guid(SHA256.HashData(Encoding.UTF8.GetBytes("LiberaFx.sample-owner:" + scope)).AsSpan(0, 16));
            owner = new GraphNodeSnapshot(id, definition.Kind, definition.Name,
                targets.Min(node => node.X) - 320, targets.Min(node => node.Y) - 160, definition.PortType, definition.PortCategory);
            nodes.Add(owner);
        }
        foreach (var target in targets)
            edges.Add(new(owner.Id, target.Id, Pins[target.Kind.Value], "value"));
        return graph with { Nodes = nodes.ToArray(), Connections = edges.ToArray() };
    }
}
