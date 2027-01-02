using LiberaFx.Models.Dependencies;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;
using LiberaFx.Converter.Cpu;

namespace LiberaFx.Services.Dependencies;

/// <summary>One effect's own edges (docs/design/dependency-graph.md §1–§3).</summary>
public sealed record EffectDependencyList(DependencyVertex Effect, IReadOnlyList<DependencyVertex> Targets,
    IReadOnlyList<DependencyEdge> Edges)
{
    /// <summary>The Effect nodes met (their content belongs to their own file in the project graph).</summary>
    public IReadOnlySet<Guid> EffectNodes { get; init; } = new HashSet<Guid>();
    /// <summary>Nodes whose slots are bound through resource identities (no path edge for them).</summary>
    public IReadOnlySet<Guid> IdentityNodes { get; init; } = new HashSet<Guid>();
}

/// <summary>
/// #203: reads one effect's dependencies from its root graph, explicit data only: Effect node links, Graph Group
/// instances, resource identities, and the World Field channels it reads and publishes. Slots that hold only a
/// engine path are added by the editor's index (ProjectDependencyIndex), which can walk every slot.
/// </summary>
public static class EffectDependencies
{
    private const string FieldWrite = WorldFieldTable.WriteParameter;

    /// <param name="root">The effect's root graph.</param>
    /// <param name="fullPath">The effect's file (resolves relative Effect node links); null while unsaved.</param>
    /// <param name="name">Display name.</param>
    /// <param name="embedded">
    /// False (the project graph): an Effect node is one reference edge; what it plays belongs to its own file.
    /// True (a package): the Effect nodes' content is compiled in, so its reads, publishes and resources are this
    /// package's too, and every effect played at any depth is listed.
    /// </param>
    public static EffectDependencyList Collect(GraphSnapshot root, string? fullPath, string name, bool embedded = false)
    {
        root = PreviewMotionGraph.Strip(root);
        var self = EffectVertex(root.AssetId, fullPath, name);
        var targets = new List<DependencyVertex>();
        var edges = new List<DependencyEdge>();
        var directory = fullPath is null ? null : Path.GetDirectoryName(Path.GetFullPath(fullPath));
        var effectTags = Tags(GraphLayers.Find(root, GraphLayer.Field));
        var effectNodes = new HashSet<Guid>();
        var identityNodes = new HashSet<Guid>();

        void Add(DependencyVertex target, DependencyEdgeKind kind, DependencyStrength strength, GraphNodeSnapshot? node,
            IReadOnlyList<Guid> scope, bool excludeSelf = false, bool untagged = false)
        {
            targets.Add(target);
            edges.Add(new DependencyEdge(self.Key, target.Key, kind, strength, node?.Id ?? Guid.Empty, scope, node?.Name ?? "")
            { ExcludeSelf = excludeSelf, MatchesUntagged = untagged });
        }

        void Identities(GraphSnapshot scopeGraph, IReadOnlyList<Guid> scope)
        {
            if (scopeGraph.ResourceIdentities is not { } identities) return;
            var definitions = identities.Resources.ToDictionary(item => item.Id);
            foreach (var use in identities.Uses)
            {
                var definition = definitions.GetValueOrDefault(use.ResourceId);
                identityNodes.Add(use.NodeId);
                Add(new DependencyVertex(DependencyKeys.Resource(use.ResourceId), DependencyVertexKind.Resource,
                        definition?.Name ?? use.ResourceId.ToString("D"), use.ResourceId),
                    DependencyEdgeKind.Reference, DependencyStrength.Hard, null, [.. scope, .. use.InstancePath ?? []]);
                edges[^1] = edges[^1] with { NodeId = use.NodeId, NodeName = use.Location };
            }
        }

        void Walk(GraphSnapshot graph, IReadOnlyList<Guid> scope, bool inWorldField, bool inLocalField)
        {
            Identities(graph, scope);
            // #227: a linked Sprite Animation is a hard reference to its library asset (always in the package).
            foreach (var sprite in LiberaFx.Services.Sprite.SpriteAnimationLibrary.References(graph))
            {
                var node = graph.Nodes.First(item => item.Id == sprite.NodeId);
                Add(new DependencyVertex(DependencyKeys.Library(DependencyKeys.SpriteLibrary, sprite.Link.Id), DependencyVertexKind.Library,
                        node.Name, sprite.Link.Id, Tag: DependencyKeys.SpriteLibrary),
                    DependencyEdgeKind.Reference, DependencyStrength.Hard, node, scope);
            }
            // #215: a Point Set library reader: hard (in the package) or soft (the engine loads its .lfxpts).
            foreach (var points in LiberaFx.Services.PointSets.PointSetLibrary.References(graph))
            {
                var node = graph.Nodes.First(item => item.Id == points.NodeId);
                Add(new DependencyVertex(DependencyKeys.Library(DependencyKeys.PointsLibrary, points.Link.Id), DependencyVertexKind.Library,
                        points.Link.Name.Length == 0 ? node.Name : points.Link.Name, points.Link.Id, Tag: DependencyKeys.PointsLibrary),
                    DependencyEdgeKind.Reference, points.Link.Soft ? DependencyStrength.Soft : DependencyStrength.Hard, node, scope);
            }
            // #290: the globals an effect uses, for the list's page. The package names its own in another place.
            if (!embedded)
                foreach (var node in graph.Nodes)
                    if (GlobalGameIoCard.IsGlobal(node) && GlobalGameIoCard.Read(node) is { Name.Length: > 0 } global)
                        Add(new DependencyVertex(DependencyKeys.Library(DependencyKeys.Global, global.Entry?.Id ?? global.EffectiveId), DependencyVertexKind.Library,
                                global.Name, global.Entry?.Id ?? global.EffectiveId, Tag: DependencyKeys.Global),
                            DependencyEdgeKind.Reference, DependencyStrength.Soft, node, scope);
            foreach (var node in graph.Nodes)
            {
                var kind = node.Kind.Value;
                if (EffectNodeSchema.TryRead(node) is { } link)
                {
                    effectNodes.Add(node.Id);
                    var path = EffectNodeAssets.ResolvePath(link.Path, directory);
                    Add(EffectVertex(link.AssetId == Guid.Empty ? null : link.AssetId, path, Path.GetFileNameWithoutExtension(path)),
                        DependencyEdgeKind.Reference, DependencyStrength.Hard, node, scope);
                    if (!embedded || node.ChildGraph is null) continue;
                }
                if (node.GroupAsset is { } group)
                    Add(new DependencyVertex(DependencyKeys.Group(group.Id), DependencyVertexKind.Group, node.Name, group.Id),
                        DependencyEdgeKind.Reference, DependencyStrength.Copy, node, scope);
                if (kind == PointSetTable.ExternalPointsKind && PointSetTable.IsShared(node))
                    SharedRead(node, scope);
                else if (Read(kind) is { } category)
                {
                    var mode = (int)Number(node, "queryMode", 0);
                    var excludeSelf = category != DependencyChannelCategory.Game && Bool(node, "excludeSelf", true);
                    foreach (var tag in Tags(node))
                        Add(DependencyKeys.ChannelVertex(category, tag), DependencyEdgeKind.Read, DependencyStrength.Soft,
                            node, scope, excludeSelf, mode == 2);
                }
                else if (kind == "WorldFieldPublishAttractor" && inWorldField && !inLocalField)
                    Publish(DependencyChannelCategory.Fields, node, scope);
                else if (Bool(node, FieldWrite, false) && !inWorldField)
                    Publish(kind is "Fluid2D" or "Fluid3D" ? DependencyChannelCategory.Fluids : DependencyChannelCategory.Particles,
                        node, scope);
                if (node.ChildGraph is { } child)
                    Walk(child, [.. scope, node.Id], inWorldField || node.Kind == GraphLayers.FieldKind,
                        inLocalField || node.Kind == GraphLayers.LocalFieldKind);
            }
        }

        // #201: External Points reading a shared name: a soft read of the points channel, keyed by the registry id when
        // the name is registered (renames keep the edge); an unregistered name keeps the name the card last saw.
        void SharedRead(GraphNodeSnapshot node, IReadOnlyList<Guid> scope)
        {
            var entry = PointSetTable.SharedEntry(node);
            var name = entry?.Name ?? (node.Parameters?.FirstOrDefault(item => item.Id == "sharedName")?.Value is
                { ValueKind: System.Text.Json.JsonValueKind.String } value ? value.GetString() ?? "" : "").Trim();
            if (name.Length == 0) return;
            var vertex = DependencyKeys.ChannelVertex(DependencyChannelCategory.Points, name) with { Id = entry?.Id ?? Guid.Empty };
            Add(vertex, DependencyEdgeKind.Read, DependencyStrength.Soft, node, scope);
        }

        void Publish(DependencyChannelCategory category, GraphNodeSnapshot node, IReadOnlyList<Guid> scope)
        {
            foreach (var tag in effectTags.Concat(Tags(node)).Distinct(StringComparer.Ordinal))
                Add(DependencyKeys.ChannelVertex(category, tag), DependencyEdgeKind.Publish, DependencyStrength.Soft, node, scope);
        }

        Walk(root, [], false, false);

        return new EffectDependencyList(self, targets, edges.Distinct().ToArray())
        { EffectNodes = effectNodes, IdentityNodes = identityNodes };
    }

    public static DependencyVertex EffectVertex(Guid? assetId, string? fullPath, string name) =>
        assetId is { } id && id != Guid.Empty
            ? new DependencyVertex(DependencyKeys.Effect(id), DependencyVertexKind.Effect, name, id, Path: fullPath)
            : new DependencyVertex(fullPath is null ? "effect-unsaved:" + name : DependencyKeys.EffectPath(fullPath),
                DependencyVertexKind.Effect, name, Path: fullPath);

    /// <summary>The channel a collecting node reads, or null when the node reads none.</summary>
    public static DependencyChannelCategory? Read(string kind) => FieldCollections.Of(new(kind)) switch
    {
        FieldCollections.Particles => DependencyChannelCategory.Particles,
        FieldCollections.Fields => DependencyChannelCategory.Fields,
        FieldCollections.Fluids => DependencyChannelCategory.Fluids,
        FieldCollections.Game => DependencyChannelCategory.Game,
        _ => null
    };

    private static IReadOnlyList<string> Tags(GraphNodeSnapshot? node) =>
        GraphLayers.ReadTags(node).Where(tag => tag.Length > 0 && LiberaTag.IsValid(tag) &&
            !LiberaTag.Matches(tag, LiberaTag.InternalRoot)).ToArray();

    private static double Number(GraphNodeSnapshot node, string id, double fallback) =>
        node.Parameters?.FirstOrDefault(item => item.Id == id)?.Value is { ValueKind: System.Text.Json.JsonValueKind.Number } value
            ? value.GetDouble() : fallback;

    private static bool Bool(GraphNodeSnapshot node, string id, bool fallback) =>
        node.Parameters?.FirstOrDefault(item => item.Id == id)?.Value.ValueKind switch
        {
            System.Text.Json.JsonValueKind.True => true,
            System.Text.Json.JsonValueKind.False => false,
            _ => fallback
        };
}
