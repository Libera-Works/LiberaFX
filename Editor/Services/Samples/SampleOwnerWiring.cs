using System.Security.Cryptography;
using System.Text;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;

namespace LiberaFx.Services.Samples;

/// <summary>
/// Bundled samples follow their owner explicitly (#92): nothing places an effect at its actor implicitly.
/// Each scope that holds an unplaced system gets one Owner Matrix: particle systems emit from it in world
/// space (Emitter Matrix), so World Fields and topologies see world positions; fluids and Direct Draws,
/// which have no emitter, are placed by it (Draw Matrix), except a Direct Draw that draws only ◆ topologies of particle
/// systems or of shared points, which are already in effect world (#286: one Draw Matrix per point, the drawer's). A Spawnable Group whose instances sit at the owner is anchored by
/// it too (#262 Instance Matrix pin: LOD distance, sort point, bounds centre). Pins that are already wired are left alone,
/// so a sample whose instances start elsewhere (a hit position, a burst centre) wires its own anchor first.
/// Fluids and Flow Map Fields are authored in a scope graph for brevity and moved into that scope's Local Field graph
/// first (#183), and the shapes that a sample emits from become cards of the Attribute Graph (<see cref="SampleShapes"/>); the Local Field graph gets its own Owner Matrix for them.
/// </summary>
public static class SampleOwnerWiring
{
    private static readonly Dictionary<string, string> Pins = new(StringComparer.Ordinal)
    {
        ["CpuParticle"] = "emitterMatrix", ["GpuParticle"] = "emitterMatrix",
        ["Fluid2D"] = "drawMatrix", ["Fluid3D"] = "drawMatrix", [DirectDrawSchema.KindName] = "drawMatrix",
        [GraphNodeKind.SpawnableGroup.Value] = InstanceMatrixLowering.PortId
    };

    public static GraphSnapshot Wire(GraphSnapshot graph, string sample)
    {
        graph = MoveProviders(SampleShapes.Place(graph));
        return Scope(graph, sample, WorldTopologies(graph));
    }

    // #286: one Draw Matrix per point, the drawer's. The ◆ topologies built only from particle systems and from the points
    // that others share: these are already in effect world (the particles emit from the Owner Matrix, shared points are where
    // their publishers are), so a Direct Draw that draws only these keeps its Draw Matrix unconnected, or the owner would
    // apply twice. A ◆ of other Point Sets, Point Lists, History or Fields is placed by the Owner Matrix like any other
    // Direct Draw.
    private static HashSet<string> WorldTopologies(GraphSnapshot root)
    {
        static IEnumerable<GraphNodeSnapshot> All(GraphSnapshot graph) =>
            graph.Nodes.SelectMany(node => node.ChildGraph is { } child ? [node, .. All(child)] : new[] { node });
        var nodes = All(root).ToArray();
        var particles = nodes.Where(node => TopologyLayer.IsParticleProducer(node.Kind) || TopologyLayer.IsGpuParticleProducer(node.Kind))
            .Select(node => TopologyLayer.Text(node, TopologyLayer.ProducerParameter)).Where(name => name.Length > 0)
            .ToHashSet(StringComparer.Ordinal);
        particles.UnionWith(SharedSets(root));
        // A particle's own Topology Graph: its Sources are the particle itself.
        var names = nodes.Where(node => node.Kind == GraphLayers.ParticleTopologyKind)
            .SelectMany(node => node.ChildGraph?.Nodes ?? []).Where(node => node.Kind == TopologyLayer.OutputKind)
            .Select(node => TopologyLayer.Text(node, TopologyLayer.OutputParameter)).ToHashSet(StringComparer.Ordinal);
        if (GraphLayers.Find(root, GraphLayer.Topology)?.ChildGraph is not { } world) return names;
        var byId = world.Nodes.ToDictionary(node => node.Id);
        bool Particles(Guid id, HashSet<Guid> seen)
        {
            if (!seen.Add(id) || !byId.TryGetValue(id, out var node)) return true;
            if (node.Kind == TopologyLayer.SourceKind) return particles.Contains(TopologyLayer.Text(node, TopologyLayer.SourceParameter));
            var inputs = world.Connections.Where(edge => edge.TargetNodeId == id).ToArray();
            return inputs.Length > 0 && inputs.All(edge => Particles(edge.SourceNodeId, seen));
        }
        foreach (var output in world.Nodes.Where(node => node.Kind == TopologyLayer.OutputKind && Particles(node.Id, [])))
            names.Add(TopologyLayer.Text(output, TopologyLayer.OutputParameter));
        names.Remove("");
        return names;
    }

    // The Point Sets made of nothing but shared points (External Points, source Shared).
    private static IEnumerable<string> SharedSets(GraphSnapshot root)
    {
        if (GraphLayers.Find(root, GraphLayer.Attribute)?.ChildGraph is not { } graph) return [];
        var byId = graph.Nodes.ToDictionary(node => node.Id);
        bool Shared(Guid id, HashSet<Guid> seen)
        {
            if (!seen.Add(id) || !byId.TryGetValue(id, out var node)) return true;
            if (node.Kind.Value == PointSetTable.ExternalPointsKind) return PointSetTable.IsShared(node);
            var inputs = graph.Connections.Where(edge => edge.TargetNodeId == id).ToArray();
            return inputs.Length > 0 && inputs.All(edge => Shared(edge.SourceNodeId, seen));
        }
        return graph.Nodes.Where(node => node.Kind.Value == PointSetTable.OutputKind && Shared(node.Id, [])).Select(PointSetTable.OutputName)
            .Where(name => name.Length > 0);
    }

    private static bool DrawsWorldPointsOnly(GraphNodeSnapshot node, HashSet<string> world) =>
        DirectDrawSchema.IsNode(node.Kind) && node.ChildGraph?.Nodes.Where(card => RibbonRendererSchema.Is(card.Kind)).ToArray() is { Length: > 0 } cards &&
        node.ChildGraph.Nodes.All(card => DirectDrawSchema.Card(card.Kind) is null || RibbonRendererSchema.Is(card.Kind)) &&
        cards.All(card => world.Contains(TopologyLayer.Text(card, TopologyLayer.DrawParameter)));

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

    private static GraphSnapshot Scope(GraphSnapshot graph, string scope, HashSet<string> world)
    {
        var nodes = graph.Nodes.Select(node => node.ChildGraph is { } child &&
                (node.Kind == GraphNodeKind.SpawnableGroup || node.Kind == GraphNodeKind.GraphGroup || node.Kind == GraphLayers.LocalFieldKind)
            ? node with { ChildGraph = Scope(child, scope + "/" + node.Id.ToString("N"), world) } : node).ToList();
        var edges = graph.Connections.ToList();
        var targets = nodes.Where(node => Pins.TryGetValue(node.Kind.Value, out var pin) && !DrawsWorldPointsOnly(node, world) &&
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
