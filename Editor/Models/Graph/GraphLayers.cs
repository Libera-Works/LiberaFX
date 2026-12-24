using System.Text.Json;

namespace LiberaFx.Models.Graph;

public enum GraphLayer { Effect, Field, Topology, Attribute, LocalField, Constraint }

// One .lfxproj holds four graphs (world-layers.md §1.5, point-sets-attributes.md): the
// Effect Graph is the document root; the Field, Topology and Attribute graphs are the
// child graphs of hidden root container nodes. Keeping them as ordinary child graphs means every path
// walker, undo, save, copy and MCP edit already handles them. The Effect canvas
// never shows the containers, and compilation strips them.
public static class GraphLayers
{
    public const string FieldLayerKind = "FieldLayer";
    public const string TopologyLayerKind = "TopologyLayer";
    public static readonly Guid FieldLayerTypeId = Guid.Parse("a17e0000-82d7-4b6a-9f15-6e2d0a7b5c01");
    public static readonly Guid TopologyLayerTypeId = Guid.Parse("a17e0000-82d7-4b6a-9f15-6e2d0a7b5c02");
    public static readonly GraphNodeKind FieldKind = new(FieldLayerKind);
    public static readonly GraphNodeKind TopologyKind = new(TopologyLayerKind);
    // The Attribute Graph: Point Sets, which the Effect Graph reads by name.
    public const string AttributeLayerKind = "AttributeLayer";
    public static readonly Guid AttributeLayerTypeId = Guid.Parse("a17e0000-82d7-4b6a-9f15-6e2d0a7b5c04");
    public static readonly GraphNodeKind AttributeKind = new(AttributeLayerKind);
    // A particle's own Topology Graph: a hidden container directly inside a CPU / GPU
    // particle's child graph. Its Sources mean "this particle"; compilation moves its
    // nodes into the root topology (TopologyLayer.HoistParticleTopologies).
    public const string ParticleTopologyLayerKind = "ParticleTopologyLayer";
    public static readonly GraphNodeKind ParticleTopologyKind = new(ParticleTopologyLayerKind);
    public static readonly Guid ParticleTopologyLayerTypeId = Guid.Parse("a17e0000-82d7-4b6a-9f15-6e2d0a7b5c03");
    // A CPU particle's Constraint graph (#193, constraint-domain.md §12): a hidden container directly inside the particle's
    // child graph. Its cards run from the Constraint Shapes down to the one Constraint Solver; compilation puts the solver
    // behind the Update stage (CpuParticleCompilation.LowerConstraintLayer). It holds no values that change: InvMass and
    // RestScale are written in Spawn and Update.
    public const string ParticleConstraintLayerKind = "ParticleConstraintLayer";
    public static readonly GraphNodeKind ParticleConstraintKind = new(ParticleConstraintLayerKind);
    public static readonly Guid ParticleConstraintLayerTypeId = Guid.Parse("a17e0000-82d7-4b6a-9f15-6e2d0a7b5c07");
    // A scope's Local Field graph (#120, field-kinds.md §10): a hidden container directly in the Effect Graph root or
    // in a Spawnable Group's graph. Its Field nodes (the World Field kinds marked "localField") are read only inside
    // the effect, by this scope and its descendants; compilation turns them into rows of the Field table.
    public const string LocalFieldLayerKind = "LocalFieldLayer";
    public static readonly GraphNodeKind LocalFieldKind = new(LocalFieldLayerKind);
    public static readonly Guid LocalFieldLayerTypeId = Guid.Parse("a17e0000-82d7-4b6a-9f15-6e2d0a7b5c05");
    // A scope's Local Topology graph (#202, docs/design/local-topology.md): a hidden container next to the Local Field one.
    // Its child graph is an ordinary topology graph (place "topology"); its ◆ names are read by the scope and the scopes
    // below it. Compilation moves its nodes into the root topology (TopologyLayer.HoistParticleTopologies).
    public const string LocalTopologyLayerKind = "LocalTopologyLayer";
    public static readonly GraphNodeKind LocalTopologyKind = new(LocalTopologyLayerKind);
    public static readonly Guid LocalTopologyLayerTypeId = Guid.Parse("a17e0000-82d7-4b6a-9f15-6e2d0a7b5c06");

    // Effect-level tags live on the Field layer container: they describe how the
    // effect meets the world. Node tags use the same parameter on any node.
    public const string TagsParameterId = "liberafxTags";
    public const string TagsParameterType = "liberaTags";
    public const int MaxTags = 64;


    public static bool ContainsPointSets(GraphSnapshot graph) => graph.Nodes.Any(node => node.Kind == AttributeKind ||
        node.Kind.Value is "PointSet" or "PointSetSample" or "EmitFromShape" or "PointSetRead" or "CpuParticleConstraintSolver" or "PointSetReadAttribute" or "PointSetInfo" or "PointSetCurveSample" or "PointSetCurveFollow" or "PointSetCount" || node.ChildGraph is { } child && ContainsPointSets(child));

    public static bool IsLayer(GraphNodeKind kind) => kind == FieldKind || kind == TopologyKind || kind == AttributeKind;
    // Containers no canvas shows: the root layers, and a particle's Topology and Constraint graphs.
    public static bool IsHidden(GraphNodeKind kind) => IsLayer(kind) || IsParticleGraph(kind) || kind == LocalFieldKind || kind == LocalTopologyKind || PreviewMotionGraph.Is(kind);

    /// <summary>A particle's own container (its Topology or Constraint graph): directly inside the particle.</summary>
    public static bool IsParticleGraph(GraphNodeKind kind) => kind == ParticleTopologyKind || kind == ParticleConstraintKind;

    /// <summary>A graph of cards where Owner Matrix may sit: it places a fluid (#183) or a Constraint Shape (#461).</summary>
    public static bool TakesOwnerMatrix(GraphNodeKind? kind) => kind == LocalFieldKind || kind == ParticleConstraintKind || kind == AttributeKind;

    /// <summary>A scope container (Local Field or Local Topology graph): directly in the Effect Graph root or a Spawnable Group.</summary>
    public static bool IsScopeContainer(GraphNodeKind kind) => kind == LocalFieldKind || kind == LocalTopologyKind;

    /// <summary>The Local Topology graph container of a scope graph (root or Spawnable Group graph), or null.</summary>
    public static GraphNodeSnapshot? LocalTopology(GraphSnapshot scope) => scope.Nodes.FirstOrDefault(node => node.Kind == LocalTopologyKind);

    /// <summary>Adds an empty Local Topology graph to a scope graph when it has none yet.</summary>
    public static GraphSnapshot EnsureLocalTopology(GraphSnapshot scope, out GraphNodeSnapshot container)
    {
        if (LocalTopology(scope) is { } existing)
        {
            container = existing;
            return scope;
        }
        var definition = GraphNodeDefinition.Find(LocalTopologyKind)!;
        container = new GraphNodeSnapshot(Guid.NewGuid(), definition.Kind, definition.Name, 0, 0, definition.PortType,
            definition.PortCategory, ChildGraph: new GraphSnapshot([], []));
        return scope with { Nodes = [.. scope.Nodes, container] };
    }

    /// <summary>The Local Field graph container of a scope graph (root or Spawnable Group graph), or null.</summary>
    public static GraphNodeSnapshot? LocalField(GraphSnapshot scope) => scope.Nodes.FirstOrDefault(node => node.Kind == LocalFieldKind);

    /// <summary>Adds an empty Local Field graph to a scope graph when it has none yet.</summary>
    public static GraphSnapshot EnsureLocalField(GraphSnapshot scope, out GraphNodeSnapshot container)
    {
        if (LocalField(scope) is { } existing)
        {
            container = existing;
            return scope;
        }
        var definition = GraphNodeDefinition.Find(LocalFieldKind)!;
        container = new GraphNodeSnapshot(Guid.NewGuid(), definition.Kind, definition.Name, 0, 0, definition.PortType,
            definition.PortCategory, ChildGraph: new GraphSnapshot([], []));
        return scope with { Nodes = [.. scope.Nodes, container] };
    }

    /// <summary>Removes every Local Field graph container (compilation, after the Field table is read).</summary>
    public static GraphSnapshot StripLocalFields(GraphSnapshot graph)
    {
        var changed = false;
        var nodes = new List<GraphNodeSnapshot>(graph.Nodes.Count);
        foreach (var node in graph.Nodes)
        {
            if (node.Kind == LocalFieldKind) { changed = true; continue; }
            if (node.ChildGraph is { } child && StripLocalFields(child) is var stripped && !ReferenceEquals(stripped, child))
            {
                changed = true;
                nodes.Add(node with { ChildGraph = stripped });
                continue;
            }
            nodes.Add(node);
        }
        return changed ? graph with { Nodes = nodes } : graph;
    }
    public static bool IsParticle(GraphNodeKind kind) => kind.Value is "CpuParticle" or "GpuParticle";

    public static GraphNodeSnapshot? ParticleTopology(GraphNodeSnapshot particle) =>
        particle.ChildGraph?.Nodes.FirstOrDefault(node => node.Kind == ParticleTopologyKind);

    public static GraphNodeSnapshot? ParticleConstraint(GraphNodeSnapshot particle) =>
        particle.ChildGraph?.Nodes.FirstOrDefault(node => node.Kind == ParticleConstraintKind);

    // Node tags anywhere also need the layered format (older editors reject the parameter type).
    public static bool Contains(GraphSnapshot graph) => graph.Nodes.Any(node => IsHidden(node.Kind) ||
        node.Parameters?.Any(parameter => parameter.Type == TagsParameterType) == true ||
        node.ChildGraph is { } child && Contains(child));

    public static GraphNodeKind KindOf(GraphLayer layer) => layer switch
    {
        GraphLayer.Field => FieldKind,
        GraphLayer.Topology => TopologyKind,
        GraphLayer.Attribute => AttributeKind,
        _ => throw new ArgumentOutOfRangeException(nameof(layer))
    };

    public static string Name(GraphLayer layer) => layer switch
    {
        GraphLayer.Field => "field",
        GraphLayer.Topology => "topology",
        GraphLayer.Attribute => "attribute",
        GraphLayer.LocalField => "localField",
        GraphLayer.Constraint => "constraint",
        _ => "effect"
    };

    public static bool Allows(GraphNodeDefinition definition, GraphLayer layer) =>
        definition.Layers.Contains(Name(layer), StringComparer.Ordinal);

    // Which layer a graph path (from the document root) is in.
    public static GraphLayer LayerOf(GraphSnapshot root, IReadOnlyList<Guid> path)
    {
        var graph = root;
        foreach (var id in path)
        {
            var node = graph?.Nodes.FirstOrDefault(item => item.Id == id);
            if (node is null) return GraphLayer.Effect;
            if (node.Kind == FieldKind) return GraphLayer.Field;
            if (node.Kind == LocalFieldKind) return GraphLayer.LocalField;
            if (node.Kind == ParticleConstraintKind) return GraphLayer.Constraint;
            // A Local Topology graph (#202) is a topology card flow like World Topology.
            if (node.Kind == LocalTopologyKind)
                return path.SkipWhile(item => item != id).Skip(1).Any(inner => FindRule(node.ChildGraph, inner))
                    ? GraphLayer.Effect : GraphLayer.Topology;
            // A Point Attributes card's value graph (#106) is an ordinary node canvas, like a Custom Topology's.
            if (node.Kind == AttributeKind)
                return path.SkipWhile(item => item != id).Skip(1).Any(inner => FindRule(node.ChildGraph, inner))
                    ? GraphLayer.Effect : GraphLayer.Attribute;
            if (node.Kind == TopologyKind || node.Kind == ParticleTopologyKind)
            {
                // A Custom Topology's rule graph inside it is an ordinary node canvas.
                return path.SkipWhile(item => item != id).Skip(1).Any(inner => FindRule(node.ChildGraph, inner))
                    ? GraphLayer.Effect : GraphLayer.Topology;
            }
            graph = node.ChildGraph;
        }
        return GraphLayer.Effect;
    }

    private static bool FindRule(GraphSnapshot? graph, Guid id) =>
        graph?.Nodes.FirstOrDefault(item => item.Id == id) is { } node && HasCanvas(node.Kind);

    // Nodes with an ordinary node graph inside, in every layer: a card with a rule or value graph, and a procedural
    // resource. A Procedural Model is also a source of Point Sets in the Attribute Graph (#192).
    private static bool HasCanvas(GraphNodeKind kind) => RenderGraphSchema.IsRenderer(kind) || CardGraph.IsOwner(kind);

    /// <summary>Whether a graph path ends inside a scope's Local Topology graph (#202).</summary>
    public static bool IsLocalTopologyPath(GraphSnapshot root, IReadOnlyList<Guid> path)
    {
        var graph = root;
        foreach (var id in path)
        {
            var node = graph?.Nodes.FirstOrDefault(item => item.Id == id);
            if (node is null) return false;
            if (node.Kind == LocalTopologyKind) return true;
            graph = node.ChildGraph;
        }
        return false;
    }

    // Whether a graph path ends inside a particle's Topology Graph.
    public static bool IsParticleTopologyPath(GraphSnapshot root, IReadOnlyList<Guid> path)
    {
        var graph = root;
        foreach (var id in path)
        {
            var node = graph?.Nodes.FirstOrDefault(item => item.Id == id);
            if (node is null) return false;
            if (node.Kind == ParticleTopologyKind) return true;
            graph = node.ChildGraph;
        }
        return false;
    }

    public static GraphNodeSnapshot? Find(GraphSnapshot root, GraphLayer layer) =>
        layer == GraphLayer.Effect ? null : root.Nodes.FirstOrDefault(node => node.Kind == KindOf(layer));

    // Adds the layer container if the document does not have it yet.
    public static GraphSnapshot Ensure(GraphSnapshot root, GraphLayer layer, out GraphNodeSnapshot container)
    {
        if (Find(root, layer) is { } existing)
        {
            container = existing;
            return root;
        }
        var definition = GraphNodeDefinition.Find(KindOf(layer))!;
        container = new GraphNodeSnapshot(Guid.NewGuid(), definition.Kind, definition.Name, 0, 0, definition.PortType,
            definition.PortCategory, ChildGraph: new GraphSnapshot([], []));
        return root with { Nodes = [.. root.Nodes, container] };
    }

    public static IEnumerable<GraphNodeSnapshot> Containers(GraphSnapshot root) => root.Nodes.Where(node => IsLayer(node.Kind));

    // The Effect Graph as the runtime sees it today: the layer containers removed.
    public static GraphSnapshot StripLayers(GraphSnapshot root) =>
        root.Nodes.Any(node => IsLayer(node.Kind)) ? root with { Nodes = root.Nodes.Where(node => !IsLayer(node.Kind)).ToArray() } : root;

    // Re-attaches the containers of previousRoot to an Effect root rebuilt from the canvas.
    public static GraphSnapshot KeepLayers(GraphSnapshot effectRoot, GraphSnapshot previousRoot) => KeepHidden(effectRoot, previousRoot);

    // A scope as a canvas shows it: hidden containers removed.
    public static GraphSnapshot StripHidden(GraphSnapshot scope) =>
        scope.Nodes.Any(node => IsHidden(node.Kind)) ? scope with { Nodes = scope.Nodes.Where(node => !IsHidden(node.Kind)).ToArray() } : scope;

    // Re-attaches the hidden containers of previousScope to a scope rebuilt from the canvas.
    public static GraphSnapshot KeepHidden(GraphSnapshot scope, GraphSnapshot? previousScope)
    {
        if (previousScope is null) return scope;
        var missing = previousScope.Nodes.Where(hidden => IsHidden(hidden.Kind) && scope.Nodes.All(node => node.Id != hidden.Id)).ToArray();
        return missing.Length == 0 ? scope : scope with { Nodes = [.. scope.Nodes, .. missing] };
    }

    // Adds a particle's Topology Graph (with its Source: this particle) when it has none yet.
    public static GraphNodeSnapshot EnsureParticleTopology(GraphNodeSnapshot particle, out GraphNodeSnapshot container)
    {
        if (!IsParticle(particle.Kind)) throw new InvalidOperationException("Only CPU and GPU particles have a Topology Graph.");
        if (ParticleTopology(particle) is { } existing)
        {
            container = existing;
            return particle;
        }
        var definition = GraphNodeDefinition.Find(ParticleTopologyKind)!;
        var source = GraphNodeDefinition.Find(TopologyLayer.SourceKind)!;
        var sourceNode = new GraphNodeSnapshot(Guid.NewGuid(), source.Kind, source.Name, 0, 0, source.PortType, source.PortCategory);
        container = new GraphNodeSnapshot(Guid.NewGuid(), definition.Kind, definition.Name, 0, 0, definition.PortType,
            definition.PortCategory, ChildGraph: new GraphSnapshot([sourceNode], []));
        var child = particle.ChildGraph ?? new GraphSnapshot([], []);
        return particle with { ChildGraph = child with { Nodes = [.. child.Nodes, container] } };
    }

    /// <summary>Adds an empty Constraint graph to a CPU particle when it has none yet. Without a Constraint Solver it does nothing.</summary>
    public static GraphNodeSnapshot EnsureParticleConstraint(GraphNodeSnapshot particle, out GraphNodeSnapshot container)
    {
        if (!CpuParticleSchema.IsContainer(particle.Kind)) throw new InvalidOperationException("Only CPU particles have a Constraint graph.");
        if (ParticleConstraint(particle) is { } existing)
        {
            container = existing;
            return particle;
        }
        var definition = GraphNodeDefinition.Find(ParticleConstraintKind)!;
        container = new GraphNodeSnapshot(Guid.NewGuid(), definition.Kind, definition.Name, 0, 0, definition.PortType,
            definition.PortCategory, ChildGraph: new GraphSnapshot([], []));
        var child = particle.ChildGraph ?? new GraphSnapshot([], []);
        return particle with { ChildGraph = child with { Nodes = [.. child.Nodes, container] } };
    }

    public static IReadOnlyList<string> ReadTags(GraphNodeSnapshot? node) =>
        node?.Parameters?.FirstOrDefault(parameter => parameter.Id == TagsParameterId) is { } parameter &&
        parameter.Value.ValueKind == JsonValueKind.Array
            ? parameter.Value.EnumerateArray().Select(item => item.GetString() ?? string.Empty).ToArray()
            : [];

    public static IReadOnlyList<NodeParameterSnapshot>? WithTags(IReadOnlyList<NodeParameterSnapshot>? parameters, IEnumerable<string> tags)
    {
        var sorted = tags.Distinct(StringComparer.Ordinal).OrderBy(tag => tag, StringComparer.Ordinal).ToArray();
        foreach (var tag in sorted)
            if (LiberaTag.Error(tag) is { } error) throw new ArgumentException(error, nameof(tags));
        if (sorted.Length > MaxTags) throw new ArgumentException($"A node has at most {MaxTags} tags.", nameof(tags));
        var rest = (parameters ?? []).Where(parameter => parameter.Id != TagsParameterId).ToList();
        if (sorted.Length > 0) rest.Add(new NodeParameterSnapshot(TagsParameterId, TagsParameterType, JsonSerializer.SerializeToElement(sorted)));
        return rest.Count == 0 ? null : rest;
    }

    public static bool IsValidTagsValue(JsonElement value) =>
        value.ValueKind == JsonValueKind.Array && value.GetArrayLength() <= MaxTags &&
        value.EnumerateArray().All(item => item.ValueKind == JsonValueKind.String && LiberaTag.IsValid(item.GetString()));

    // Validates the layer structure of a document root: at most one container per
    // layer, only at the root, and every node inside allowed in that layer.
    public static void Validate(GraphSnapshot root)
    {
        foreach (var layer in new[] { GraphLayer.Field, GraphLayer.Topology, GraphLayer.Attribute })
            if (root.Nodes.Count(node => node.Kind == KindOf(layer)) > 1)
                throw new InvalidDataException($"A document has at most one {Name(layer)} graph.");
        foreach (var node in root.Nodes)
        {
            var layer = node.Kind == FieldKind ? GraphLayer.Field : node.Kind == TopologyKind ? GraphLayer.Topology :
                node.Kind == AttributeKind ? GraphLayer.Attribute : GraphLayer.Effect;
            if (layer != GraphLayer.Effect)
            {
                if (node.ChildGraph is null) throw new InvalidDataException($"The {Name(layer)} graph container has no graph.");
                CheckScope(node.ChildGraph, layer, node);
            }
            else if (!PreviewMotionGraph.Is(node.Kind)) CheckNode(node, GraphLayer.Effect);
        }
        PreviewMotionGraph.ValidateRoot(root);
        if (root.Nodes.Count(node => node.Kind == LocalFieldKind) > 1) throw new InvalidDataException("A scope has at most one Local Field graph.");
        if (root.Nodes.Count(node => node.Kind == LocalTopologyKind) > 1) throw new InvalidDataException("A scope has at most one Local Topology graph.");
        foreach (var node in root.Nodes)
            if (node.ChildGraph is { } child && !IsLayer(node.Kind))
                CheckScope(child, node.Kind == LocalFieldKind ? GraphLayer.LocalField : node.Kind == LocalTopologyKind ? GraphLayer.Topology : GraphLayer.Effect, node);

        static void CheckScope(GraphSnapshot scope, GraphLayer layer, GraphNodeSnapshot? owner)
        {
            foreach (var node in scope.Nodes)
            {
                if (node.Kind == ParticleTopologyKind)
                {
                    if (layer != GraphLayer.Effect || owner is null || !IsParticle(owner.Kind))
                        throw new InvalidDataException("A particle's Topology Graph belongs directly inside a CPU or GPU particle.");
                    if (scope.Nodes.Count(item => item.Kind == ParticleTopologyKind) > 1)
                        throw new InvalidDataException("A particle has at most one Topology Graph.");
                    if (node.ChildGraph is null) throw new InvalidDataException("A particle's Topology Graph container has no graph.");
                    CheckScope(node.ChildGraph, GraphLayer.Topology, node);
                    continue;
                }
                if (node.Kind == ParticleConstraintKind)
                {
                    if (layer != GraphLayer.Effect || owner is null || !CpuParticleSchema.IsContainer(owner.Kind))
                        throw new InvalidDataException("A particle's Constraint graph belongs directly inside a CPU particle.");
                    if (scope.Nodes.Count(item => item.Kind == ParticleConstraintKind) > 1)
                        throw new InvalidDataException("A particle has at most one Constraint graph.");
                    if (node.ChildGraph is null) throw new InvalidDataException("A particle's Constraint graph container has no graph.");
                    CheckScope(node.ChildGraph, GraphLayer.Constraint, node);
                    continue;
                }
                if (node.Kind == LocalFieldKind)
                {
                    if (layer != GraphLayer.Effect || owner is null || owner.Kind != GraphNodeKind.SpawnableGroup)
                        throw new InvalidDataException("A Local Field graph belongs directly in the Effect Graph root or in a Spawnable Group.");
                    if (scope.Nodes.Count(item => item.Kind == LocalFieldKind) > 1)
                        throw new InvalidDataException("A scope has at most one Local Field graph.");
                    if (node.ChildGraph is null) throw new InvalidDataException("A Local Field graph container has no graph.");
                    CheckScope(node.ChildGraph, GraphLayer.LocalField, node);
                    continue;
                }
                if (node.Kind == LocalTopologyKind)
                {
                    // #202: a scope's Local Topology graph holds the same cards as World Topology.
                    if (layer != GraphLayer.Effect || owner is null || owner.Kind != GraphNodeKind.SpawnableGroup)
                        throw new InvalidDataException("A Local Topology graph belongs directly in the Effect Graph root or in a Spawnable Group.");
                    if (scope.Nodes.Count(item => item.Kind == LocalTopologyKind) > 1)
                        throw new InvalidDataException("A scope has at most one Local Topology graph.");
                    if (node.ChildGraph is null) throw new InvalidDataException("A Local Topology graph container has no graph.");
                    CheckScope(node.ChildGraph, GraphLayer.Topology, node);
                    continue;
                }
                CheckNode(node, layer);
                if (IsLayer(node.Kind) && owner is not null && EffectNodeSchema.IsEffect(owner))
                {
                    // #377: a placed effect's own Field, Topology or Attribute graph.
                    if (node.ChildGraph is { } own)
                        CheckScope(own, node.Kind == FieldKind ? GraphLayer.Field : node.Kind == TopologyKind ? GraphLayer.Topology : GraphLayer.Attribute, node);
                    continue;
                }
                if (node.ChildGraph is { } child) CheckScope(child, HasCanvas(node.Kind) ? GraphLayer.Effect : layer, node);
            }
        }

        static void CheckNode(GraphNodeSnapshot node, GraphLayer layer)
        {
            if (IsLayer(node.Kind) && layer != GraphLayer.Effect)
                throw new InvalidDataException("Field, Topology and Attribute graphs belong directly in the document root.");
            if (IsLayer(node.Kind)) return;
            if (PreviewMotionGraph.Is(node.Kind)) throw new InvalidDataException("The preview's Motion graph belongs directly in the document root.");
            if (node.Kind == ParticleTopologyKind)
                throw new InvalidDataException("A particle's Topology Graph belongs directly inside a CPU or GPU particle.");
            if (node.Kind == ParticleConstraintKind)
                throw new InvalidDataException("A particle's Constraint graph belongs directly inside a CPU particle.");
            if (node.Kind == LocalTopologyKind)
            {
                if (layer != GraphLayer.Effect) throw new InvalidDataException("A Local Topology graph belongs directly in the Effect Graph root or in a Spawnable Group.");
                return;
            }
            if (node.Kind == LocalFieldKind)
            {
                if (layer != GraphLayer.Effect) throw new InvalidDataException("A Local Field graph belongs directly in the Effect Graph root or in a Spawnable Group.");
                return;
            }
            // #183: a fluid or Flow Map Field is authored in a Local Field graph; compilation moves it into its scope graph
            // (LocalFieldLowering). Where it may be authored is the node places' job (NodeAvailability).
            if (layer == GraphLayer.Effect && LocalFieldScopes.IsProvider(node.Kind)) return;
            if (GraphNodeDefinition.Find(node.Kind) is { } definition && !Allows(definition, layer))
                throw new InvalidDataException(CpuParticleSchema.IsConstraintCard(node.Kind)
                    ? $"'{definition.Name}' belongs in the Constraint graph of its CPU particle."
                    : $"'{definition.Name}' cannot be placed in the {Name(layer)} graph.");
        }
    }

    // Placement message for the editor, or null when the node is allowed.
    public static string? PlacementError(GraphNodeKind kind, GraphLayer layer)
    {
        if (IsLayer(kind)) return "Field, Topology and Attribute graphs are created with the document and cannot be added.";
        if (GraphNodeDefinition.Find(kind) is not { } definition || Allows(definition, layer)) return null;
        return layer switch
        {
            GraphLayer.Field => $"'{definition.Name}' belongs in the Effect Graph. The World Field graph holds fields and their sources.",
            GraphLayer.Topology => $"'{definition.Name}' belongs in the Effect Graph. The World Topology graph holds point sources and connection rules.",
            GraphLayer.Attribute => $"'{definition.Name}' belongs in the Effect Graph. The Attribute Graph holds Point Sets and their sources.",
            GraphLayer.Constraint => $"'{definition.Name}' cannot be placed in a particle's Constraint graph. It holds Constraint Shapes with the matrices that place them, and the Constraint Solver; math belongs in Spawn and Update.",
            GraphLayer.LocalField => $"'{definition.Name}' cannot be placed in a Local Field graph. It holds Primitive, Procedural, Composite, SDF, Derived, Line Velocity and Particle Fields, fluids, Flow Map Fields and Owner Matrix.",
            _ => $"'{definition.Name}' belongs in the {(definition.Layers.Contains("field") ? "World Field" : definition.Layers.Contains("topology") ? "World Topology" : definition.Layers.Contains("localField") ? "Local Field" : definition.Layers.Contains("constraint") ? "particle's Constraint" : "Attribute")} graph."
        };
    }
}
