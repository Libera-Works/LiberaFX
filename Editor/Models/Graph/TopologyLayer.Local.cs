using System.Text.Json;

namespace LiberaFx.Models.Graph;

// Local Topology (#202, docs/design/local-topology.md §2). A scope (the Effect Graph root or a Spawnable Group) may hold a
// Local Topology graph: an ordinary topology graph whose ◆ names its own scope and the scopes below it read. It has no
// runtime of its own: after the scope rule is checked, compilation moves its nodes into the root topology graph, where
// every route is an ordinary World Topology route (CPU, GPU, Point Sets, Fields).
public static partial class TopologyLayer
{
    /// <summary>The nodes of every scope's Local Topology graph (root first, depth first).</summary>
    private static IEnumerable<GraphNodeSnapshot> LocalTopologyNodes(GraphSnapshot root) => !HasLocalTopology(root) ? [] :
        LocalFieldScopes.Build(root, "Root").DepthFirst().SelectMany(scope => scope.TopologyContainer?.ChildGraph?.Nodes ?? []);

    /// <summary>Whether any scope of the document holds a Local Topology graph container.</summary>
    public static bool HasLocalTopology(GraphSnapshot graph) => graph.Nodes.Any(node => node.Kind == GraphLayers.LocalTopologyKind ||
        !GraphLayers.IsLayer(node.Kind) && node.ChildGraph is { } child && HasLocalTopology(child));

    /// <summary>
    /// For compilation: every scope's Local Topology graph moves into the root topology graph (after the World Topology
    /// nodes, root scope first) and the containers go. A document without Local Topology is returned unchanged.
    /// </summary>
    public static GraphSnapshot HoistLocalTopologies(GraphSnapshot root)
    {
        if (!HasLocalTopology(root)) return root;
        var nodes = new List<GraphNodeSnapshot>();
        var connections = new List<GraphConnectionSnapshot>();
        foreach (var scope in LocalFieldScopes.Build(root, "Root").DepthFirst())
        {
            if (scope.TopologyContainer?.ChildGraph is not { } graph) continue;
            nodes.AddRange(graph.Nodes);
            connections.AddRange(graph.Connections);
        }
        var stripped = StripLocalTopologies(root);
        if (nodes.Count == 0) return stripped;
        var withLayer = GraphLayers.Ensure(stripped, GraphLayer.Topology, out var container);
        var world = container.ChildGraph ?? new GraphSnapshot([], []);
        var updated = container with { ChildGraph = world with { Nodes = [.. world.Nodes, .. nodes], Connections = [.. world.Connections, .. connections] } };
        return withLayer with { Nodes = withLayer.Nodes.Select(node => node.Id == container.Id ? updated : node).ToArray() };
    }

    private static GraphSnapshot StripLocalTopologies(GraphSnapshot graph)
    {
        var changed = false;
        var nodes = new List<GraphNodeSnapshot>(graph.Nodes.Count);
        foreach (var node in graph.Nodes)
        {
            if (node.Kind == GraphLayers.LocalTopologyKind) { changed = true; continue; }
            if (!GraphLayers.IsLayer(node.Kind) && node.ChildGraph is { } child && StripLocalTopologies(child) is var stripped &&
                !ReferenceEquals(stripped, child))
            {
                changed = true;
                nodes.Add(node with { ChildGraph = stripped });
                continue;
            }
            nodes.Add(node);
        }
        return changed ? graph with { Nodes = nodes } : graph;
    }

    /// <summary>The ◆ names a reader in <paramref name="scope"/> may draw: World Topology, particle topologies and the
    /// Local Topologies of that scope and the scopes above it.</summary>
    public static IReadOnlyList<string> VisibleNames(GraphSnapshot root, LocalFieldScope scope)
    {
        var hidden = LocalFieldScopes.Build(root, "Root").DepthFirst().Where(item => !scope.SelfAndAncestors().Any(seen => seen.Id == item.Id))
            .SelectMany(item => item.TopologyNames).ToHashSet(StringComparer.Ordinal);
        return Names(root).Where(name => !hidden.Contains(name)).ToArray();
    }

    /// <summary>
    /// The scope rule (#202): a ◆ name of a Local Topology is read only in its scope and the scopes below it, and a
    /// topology Source names only Local Fields its graph's scope can read. The Attribute Graph, the World Field graph,
    /// World Topology and Constraint link sets belong to the root scope. The error names the reader, the topology and both scopes.
    /// </summary>
    public static void ValidateLocalReads(GraphSnapshot root)
    {
        if (!HasLocalTopology(root) && !HasLocalFieldSource(root)) return;
        var tree = LocalFieldScopes.Build(root, "Root");
        var owners = new Dictionary<string, LocalFieldScope>(StringComparer.Ordinal);
        foreach (var scope in tree.DepthFirst())
            foreach (var name in scope.TopologyNames)
                owners.TryAdd(name, scope);
        var fieldOwners = new Dictionary<string, LocalFieldScope>(StringComparer.Ordinal);
        foreach (var scope in tree.DepthFirst())
            foreach (var field in scope.Kinds)
                if (FieldName(field) is { Length: > 0 } name) fieldOwners.TryAdd(name, scope);

        void Check(string reader, string name, LocalFieldScope scope)
        {
            if (name.Length == 0 || !owners.TryGetValue(name, out var owner) || scope.SelfAndAncestors().Any(item => item.Id == owner.Id)) return;
            throw new InvalidDataException(
                $"'{reader}' in {scope.Name} reads Local Topology '{name}' of {owner.Name}. A scope reads its own Local Topologies and its ancestors' only; " +
                "move the topology up to a scope both share, or use World Topology.");
        }

        void Walk(GraphSnapshot graph, LocalFieldScope scope, GraphNodeKind? container)
        {
            foreach (var node in graph.Nodes)
            {
                if (RibbonRendererSchema.Is(node.Kind)) Check(node.Name, Text(node, DrawParameter), scope);
                else if (node.Kind.Value == "PointSetTopology") Check(node.Name, Text(node, "topology"), tree);
                else if (Converter.Cpu.WorldFieldTable.ReadsLines(node.Kind.Value) && Converter.Cpu.WorldFieldTable.LineSource(node) == 1) Check(node.Name, Text(node, "topology"), scope);
                else if (node.Kind.Value == "CpuParticleConstraintSolver")
                    foreach (var id in new[] { "stretchTopology", "bendTopology" }) Check(node.Name, Text(node, id), tree);
                if (node.Kind == SourceKind && (container == GraphLayers.LocalTopologyKind || container == GraphLayers.TopologyKind) &&
                    fieldOwners.TryGetValue(Text(node, SourceParameter), out var fieldOwner) && !scope.SelfAndAncestors().Any(item => item.Id == fieldOwner.Id))
                    throw new InvalidDataException(
                        $"The Source of a topology in {scope.Name} names Local Field '{Text(node, SourceParameter)}' of {fieldOwner.Name}. " +
                        "A topology reads its own scope's Local Fields and its ancestors' only.");
                if (node.ChildGraph is not { } child) continue;
                if (node.Kind == GraphNodeKind.SpawnableGroup)
                    Walk(child, tree.DepthFirst().FirstOrDefault(item => item.GroupId == node.Id) ?? scope, null);
                else if (GraphLayers.IsLayer(node.Kind)) Walk(child, tree, node.Kind);
                else if (GraphLayers.IsScopeContainer(node.Kind)) Walk(child, scope, node.Kind);
                else Walk(child, scope, container);
            }
        }
        Walk(root, tree, null);
    }

    // Whether a topology Source could name a Local Field (any Local Field graph exists).
    private static bool HasLocalFieldSource(GraphSnapshot graph) => graph.Nodes.Any(node => node.Kind == GraphLayers.LocalFieldKind ||
        !GraphLayers.IsLayer(node.Kind) && node.ChildGraph is { } child && HasLocalFieldSource(child));

    private static string FieldName(GraphNodeSnapshot node) =>
        node.Parameters?.FirstOrDefault(parameter => parameter.Id == "fieldName")?.Value is { ValueKind: JsonValueKind.String } value
            ? value.GetString()?.Trim() ?? "" : "";
}
