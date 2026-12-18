using LiberaFx.Services.Gpu;

namespace LiberaFx.Models.Graph;

/// <summary>A field provider (Fluid 2D / Fluid 3D / Flow Map Field) and the graph path of the graph that holds it:
/// its scope's Local Field graph (the scope path, then the Local Field container).</summary>
public sealed record LocalFieldEntry(GraphNodeSnapshot Node, IReadOnlyList<Guid> ParentPath);

/// <summary>
/// One Local Field scope: the root Effect Graph or a Spawnable Group. A scope sees its own
/// fields and its ancestors' fields; it never sees siblings' or children's (ui-root-cards §3).
/// </summary>
public sealed class LocalFieldScope
{
    internal LocalFieldScope(Guid? groupId, string name, IReadOnlyList<Guid> graphPath, LocalFieldScope? parent)
    {
        GroupId = groupId;
        Name = name;
        GraphPath = graphPath;
        Parent = parent;
        Depth = parent is null ? 0 : parent.Depth + 1;
    }

    public Guid? GroupId { get; }
    public string Name { get; }
    /// <summary>The path of the scope's own graph (empty for the root).</summary>
    public IReadOnlyList<Guid> GraphPath { get; }
    public LocalFieldScope? Parent { get; }
    public int Depth { get; }
    public bool IsRoot => Parent is null;
    /// <summary>The Fluid 2D / Fluid 3D / Flow Map Field nodes of the scope's Local Field graph (#183).</summary>
    public List<LocalFieldEntry> Fields { get; } = [];
    /// <summary>The scope's Local Field graph container (#120), or null when the scope has none.</summary>
    public GraphNodeSnapshot? Container { get; internal set; }
    /// <summary>The Field nodes of the scope's Local Field graph that are rows of the Field table (#120).</summary>
    public IEnumerable<GraphNodeSnapshot> Kinds => Container?.ChildGraph?.Nodes.Where(node =>
        LiberaFx.Services.Compilation.WorldFieldTable.IsLocalKind(node.Kind.Value)) ?? [];
    /// <summary>The scope's Local Topology graph container (#202), or null when the scope has none.</summary>
    public GraphNodeSnapshot? TopologyContainer { get; internal set; }
    /// <summary>The ◆ names of the scope's Local Topology graph (#202), in graph order.</summary>
    public IEnumerable<string> TopologyNames => TopologyContainer?.ChildGraph?.Nodes.Where(node => node.Kind == TopologyLayer.OutputKind)
        .Select(node => TopologyLayer.Text(node, TopologyLayer.OutputParameter)).Where(name => name.Length > 0) ?? [];
    /// <summary>The scope id the Field table records: the Spawnable Group id, or <see cref="Guid.Empty"/> for the root.</summary>
    public Guid Id => GroupId ?? Guid.Empty;
    public List<LocalFieldScope> Children { get; } = [];

    /// <summary>This scope, then its parent, up to the root.</summary>
    public IEnumerable<LocalFieldScope> SelfAndAncestors()
    {
        for (var scope = this; scope is not null; scope = scope.Parent) yield return scope;
    }

    /// <summary>The scopes in depth-first order (root first).</summary>
    public IEnumerable<LocalFieldScope> DepthFirst()
    {
        yield return this;
        foreach (var child in Children)
            foreach (var nested in child.DepthFirst()) yield return nested;
    }

    /// <summary>Local Field kinds visible here (#120): own first, then each ancestor's.</summary>
    public IEnumerable<(LocalFieldScope Scope, GraphNodeSnapshot Node)> VisibleKinds() =>
        SelfAndAncestors().SelectMany(scope => scope.Kinds.Select(node => (scope, node)));

    /// <summary>Fields visible here: own first, then each ancestor's.</summary>
    public IEnumerable<(LocalFieldScope Scope, LocalFieldEntry Field)> VisibleFields() =>
        SelfAndAncestors().SelectMany(scope => scope.Fields.Select(field => (scope, field)));
}

public static class LocalFieldScopes
{
    /// <summary>Whether a node kind is a Local Field provider (Fluid 2D, Fluid 3D, Flow Map Field). Providers live in a
    /// scope's Local Field graph next to the Field kinds (#183); Services.Compilation.LocalFieldLowering moves them into the scope
    /// graph when the effect compiles.</summary>
    public static bool IsProvider(GraphNodeKind kind) => GpuParticleEditorService.IsFluid(kind) || FlowMapFieldSchema.Is(kind);

    /// <summary>The field outputs a Local Field provider publishes.</summary>
    public static IReadOnlyList<LiberaFx.Converter.Gpu.Fields.FieldProviderOutput> Outputs(GraphNodeKind kind) =>
        FlowMapFieldSchema.Is(kind) ? LiberaFx.Converter.Gpu.Fields.FieldProviders.FlowMap
        : GpuParticleEditorService.IsFluid3D(kind) ? LiberaFx.Converter.Gpu.Fields.FieldProviders.Fluid3D
        : LiberaFx.Converter.Gpu.Fields.FieldProviders.Fluid2D;

    public static LocalFieldScope Build(GraphSnapshot root, string rootName)
    {
        var scope = new LocalFieldScope(null, rootName, [], null);
        Walk(root, [], scope);
        return scope;
    }

    /// <summary>The scope whose graph holds a node, or null when the node is not in the Effect Graph.</summary>
    public static LocalFieldScope? ScopeOf(LocalFieldScope root, GraphSnapshot graph, Guid nodeId) =>
        PathTo(graph, nodeId) is { } path ? ScopeOfPath(root, path) : null;

    /// <summary>The innermost scope whose graph contains the given graph path.</summary>
    public static LocalFieldScope ScopeOfPath(LocalFieldScope root, IReadOnlyList<Guid> parentPath)
    {
        var scope = root;
        while (scope.Children.FirstOrDefault(child => child.GraphPath.Count <= parentPath.Count &&
                   child.GraphPath.SequenceEqual(parentPath.Take(child.GraphPath.Count))) is { } child)
            scope = child;
        return scope;
    }

    /// <summary>The graph path of the graph holding <paramref name="nodeId"/>.</summary>
    public static IReadOnlyList<Guid>? PathTo(GraphSnapshot graph, Guid nodeId)
    {
        foreach (var node in graph.Nodes)
        {
            if (node.Id == nodeId) return [];
            if (node.ChildGraph is { } child && PathTo(child, nodeId) is { } nested) return [node.Id, .. nested];
        }
        return null;
    }

    private static void Walk(GraphSnapshot graph, IReadOnlyList<Guid> path, LocalFieldScope scope)
    {
        foreach (var node in graph.Nodes)
        {
            if (node.Kind == GraphLayers.LocalFieldKind)
            {
                // Only directly in the scope graph (GraphLayers.Validate); the first one wins in a broken document.
                if (scope.GraphPath.SequenceEqual(path) && scope.Container is null)
                {
                    scope.Container = node;
                    IReadOnlyList<Guid> containerPath = [.. path, node.Id];
                    foreach (var provider in node.ChildGraph?.Nodes.Where(item => IsProvider(item.Kind)) ?? [])
                        scope.Fields.Add(new(provider, containerPath));
                }
                continue;
            }
            if (node.Kind == GraphLayers.LocalTopologyKind)
            {
                if (scope.GraphPath.SequenceEqual(path) && scope.TopologyContainer is null) scope.TopologyContainer = node;
                continue;
            }
            if (GraphLayers.IsLayer(node.Kind) || GraphLayers.IsHidden(node.Kind)) continue;
            if (node.ChildGraph is not { } child || GpuParticleEditorService.IsGpu(node.Kind) || CpuParticleSchema.HasChild(node.Kind))
                continue;
            if (node.Kind == GraphNodeKind.SpawnableGroup)
            {
                var nested = new LocalFieldScope(node.Id, node.Name, [.. path, node.Id], scope);
                scope.Children.Add(nested);
                Walk(child, nested.GraphPath, nested);
            }
            else Walk(child, [.. path, node.Id], scope);
        }
    }
}
