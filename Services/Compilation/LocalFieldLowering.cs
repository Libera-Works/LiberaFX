using LiberaFx.Models.Graph;

namespace LiberaFx.Services.Compilation;

/// <summary>
/// The one place where a scope's Local Field graph (#120, #183) is split for compilation. A Local Field graph holds
/// two kinds of nodes:
/// <list type="bullet">
/// <item>Field kinds (Primitive, Procedural, Composite, SDF, Derived, Particle Field). They become rows of the effect's
/// one Field table (<see cref="WorldFieldTable"/>); the container is removed after that.</item>
/// <item>Field providers that run as GPU work of their scope (Fluid 2D, Fluid 3D) or are lowered into the GPU particles
/// that read them (Flow Map Field), with the matrix nodes that place them (Owner Matrix, Transform, Compose, Multiply).</item>
/// </list>
/// This pass moves the providers and every node that feeds them, with the wires between them, into the scope graph that
/// owns the Local Field graph, keeping node ids. Everything after it (GPU programs, Flow Map lowering, Owner Matrix routing)
/// sees the providers where a scope's GPU work lives, and the Field table reads only Field kinds.
/// </summary>
public static class LocalFieldLowering
{
    /// <summary>Moves each scope's Local Field providers into the scope graph. Returns the graph unchanged when no
    /// Local Field graph holds a provider.</summary>
    public static GraphSnapshot HoistProviders(GraphSnapshot root) => Scope(root);

    private static GraphSnapshot Scope(GraphSnapshot graph)
    {
        var changed = false;
        var nodes = new List<GraphNodeSnapshot>(graph.Nodes.Count);
        var edges = graph.Connections.ToList();
        foreach (var node in graph.Nodes)
        {
            if (node.Kind == GraphLayers.LocalFieldKind && node.ChildGraph is { } local && local.Nodes.Any(item => LocalFieldScopes.IsProvider(item.Kind)))
            {
                var moved = Moved(local);
                foreach (var edge in local.Connections.Where(edge => moved.Contains(edge.SourceNodeId) != moved.Contains(edge.TargetNodeId)))
                    throw new InvalidDataException(
                        "A wire in the Local Field graph joins a Field to a node that places a fluid or Flow Map. Fields and fluids do not connect by wires; " +
                        "read a Field by its name.");
                nodes.Add(node with
                {
                    ChildGraph = local with
                    {
                        Nodes = local.Nodes.Where(item => !moved.Contains(item.Id)).ToArray(),
                        Connections = local.Connections.Where(edge => !moved.Contains(edge.SourceNodeId)).ToArray()
                    }
                });
                nodes.AddRange(local.Nodes.Where(item => moved.Contains(item.Id)));
                edges.AddRange(local.Connections.Where(edge => moved.Contains(edge.SourceNodeId)));
                changed = true;
                continue;
            }
            // Local Field graphs sit in the root and in Spawnable Groups only (GraphLayers.Validate); a Spawnable Group
            // can sit inside a Graph Group.
            if ((node.Kind == GraphNodeKind.SpawnableGroup || node.Kind == GraphNodeKind.GraphGroup) && node.ChildGraph is { } child && Scope(child) is var lowered && !ReferenceEquals(lowered, child))
            {
                nodes.Add(node with { ChildGraph = lowered });
                changed = true;
                continue;
            }
            nodes.Add(node);
        }
        return changed ? graph with { Nodes = nodes, Connections = edges } : graph;
    }

    // The providers and every node that feeds them (the matrices that place a fluid).
    private static HashSet<Guid> Moved(GraphSnapshot local)
    {
        var moved = local.Nodes.Where(item => LocalFieldScopes.IsProvider(item.Kind)).Select(item => item.Id).ToHashSet();
        var incoming = local.Connections.ToLookup(edge => edge.TargetNodeId);
        var pending = new Stack<Guid>(moved);
        while (pending.TryPop(out var id))
            foreach (var edge in incoming[id])
                if (moved.Add(edge.SourceNodeId)) pending.Push(edge.SourceNodeId);
        return moved;
    }
}
