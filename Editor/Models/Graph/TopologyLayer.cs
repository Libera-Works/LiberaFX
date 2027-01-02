using System.Text.Json;

namespace LiberaFx.Models.Graph;

/// <summary>
/// Root World Topology graph (world-layers.md §6, W3). Point producers stay in the
/// Effect Graph and carry a Source name (Ribbon Point List / Point History);
/// the World Topology graph picks them with Source nodes and names the result with a
/// Topology Output; a Ribbon renderer card (CPU / GPU / Direct Ribbon Renderer) draws a ◆ topology by name.
///
/// Compilation draws each card from its container's scope (RibbonRendererSchema.Lift) and lowers the name back to
/// the producer → Ribbon renderer "points" wire (or a particle route). That wire is also authored directly: a Ribbon
/// Point List / Point History wired to a Direct Draw's Points pin for a Direct Ribbon Renderer (no name) draws a line
/// particles do not make, such as a rope with fixed ends.
/// </summary>
public static partial class TopologyLayer
{
    public static readonly GraphNodeKind SourceKind = new("TopologySource");
    public static readonly GraphNodeKind OutputKind = new("TopologyOutput");
    public static readonly GraphNodeKind TrailKind = new("TopologyTrail");
    public static readonly GraphNodeKind ChainKind = new("TopologyChain");
    public static readonly GraphNodeKind RadialKind = new("TopologyRadial");
    // Restored DAG rules (topology-ops-restore): neighbour rules, the spawn-order diagnostic, and the combinators.
    public static readonly GraphNodeKind SpatialKind = new("TopologySpatial");
    public static readonly GraphNodeKind ShortestPathKind = new("TopologyShortestPath");
    public static readonly GraphNodeKind PropagationKind = new("TopologyPropagation");
    public static readonly GraphNodeKind SequentialKind = new("TopologySequential");
    /// <summary>#183: a Point Set's points joined in their order (Sort Points), one strip a Sort Points strip.</summary>
    public static readonly GraphNodeKind PointOrderKind = new("TopologyPointOrder");
    /// <summary>#479: points joined where the surface of a Point Set has an edge.</summary>
    public static readonly GraphNodeKind SurfaceEdgesKind = new("TopologySurfaceEdges");
    public const string SurfaceParameter = "pointSet";
    /// <summary>#524: the attribute that is the group of a neighbour rule.</summary>
    public const string GroupParameter = "group";
    public static readonly GraphNodeKind MergeKind = new("TopologyMerge");
    public static readonly GraphNodeKind FilterKind = new("TopologyFilter");
    // Custom Topology (custom-topology-plan): a per-point rule graph run by the Topology VM.
    public static readonly GraphNodeKind CustomKind = new("TopologyCustom");
    public const string ParticleParameter = "particleTopology";
    public const string DrawParameter = "topology";
    public const string SourceParameter = "source";
    public const string OutputParameter = "name";
    public const string ProducerParameter = "sourceName";
    public const string DrawPort = "points";

    public static bool IsProducer(GraphNodeKind kind) => kind.Value is "RibbonPointList" or "RibbonPointHistory";
    public static bool IsParticleProducer(GraphNodeKind kind) => kind.Value == "CpuParticle";
    /// <summary>W6-2: a GPU particle system with a Source name is a topology source too (built and drawn on the GPU).</summary>
    public static bool IsGpuParticleProducer(GraphNodeKind kind) => kind.Value == "GpuParticle";
    public static bool IsRule(GraphNodeKind kind) => kind == TrailKind || kind == ChainKind || kind == RadialKind ||
        kind == SpatialKind || kind == ShortestPathKind || kind == PropagationKind || kind == SequentialKind || kind == CustomKind || kind == PointOrderKind ||
        kind == SurfaceEdgesKind;
    /// <summary>The rules that search for neighbours: Spatial, Shortest Path and Neighbor Propagation.</summary>
    public static bool IsNeighbourRule(GraphNodeKind kind) => kind == SpatialKind || kind == ShortestPathKind || kind == PropagationKind;
    public static bool IsCombinator(GraphNodeKind kind) => kind == MergeKind || kind == FilterKind || kind == InterpolateKind;

    /// <summary>One drawn branch of a named topology: its Source name, the optional rule, the Filter length (0 none), and
    /// #409 the pieces Interpolate makes of every link (1 none) along its curve.</summary>
    public sealed record Route(string SourceName, GraphNodeSnapshot? Rule)
    {
        public double FilterLength { get; init; }
        public int Pieces { get; init; } = 1;
        public int Curve { get; init; }
        /// <summary>The name of the Interpolate node that gives <see cref="Pieces"/>.</summary>
        public string? PiecesNode { get; init; }
    }

    /// <summary>
    /// What a Ribbon renderer of a particle source sends to the engine (render config ribbon.topology).
    /// Field (W4): the index of a remembering Field in the effect's Field table, whose captured
    /// particles are the points (System is empty then). Center: the Radial rule's center in effect space.
    /// Gpu (W6-2): System is a GPU particle system; its program builds and draws the topology, so the
    /// draw leaves the render configuration and travels with the GPU program instead.
    /// </summary>
    public sealed record ParticleRoute(Guid System, string Rule, int TrailPoints, double MaxAge, double MaxSegment, int MaxParticles,
        double TailWidth = 1, double TailAlpha = 1, double MinDistance = 0, int Subdivisions = 1,
        int Field = -1, double CenterX = 0, double CenterY = 0, double CenterZ = 0, bool Gpu = false)
    {
        // Point Set topology (#103): the index of a Point Set in the effect's Attribute Graph table, whose points
        // are the topology's points (System is empty then); -1 for particles and Fields.
        public int PointSet { get; init; } = -1;
        // #149 Trail: the tail is cut (interpolated) to this length; 0 off and for the other rules.
        public double MaxLength { get; init; }
        // Neighbour rules (spatial, shortestPath, propagation) and Filter; zero for the other rules.
        public double Radius { get; init; }
        public int MaxNeighbors { get; init; }
        public double MaxDistance { get; init; }
        public int Metric { get; init; }
        public int Falloff { get; init; }
        public int Aggregate { get; init; }
        public int Passes { get; init; }
        public double BlendWeight { get; init; }
        public bool IncludeSelf { get; init; }
        // #524 neighbour rules: 0 all particles may be neighbours, 1 those of another group only, 2 of the same (LIBERA_RIBBON_JOIN_*).
        // JoinAttribute is the group: on CPU particles its Custom slot is JoinSlot; on GPU particles the delivery finds its place.
        [global::System.Text.Json.Serialization.JsonIgnore(Condition = global::System.Text.Json.Serialization.JsonIgnoreCondition.WhenWritingDefault)]
        public int JoinGroup { get; init; }
        [global::System.Text.Json.Serialization.JsonIgnore(Condition = global::System.Text.Json.Serialization.JsonIgnoreCondition.WhenWritingNull)]
        public string? JoinAttribute { get; init; }
        [global::System.Text.Json.Serialization.JsonIgnore(Condition = global::System.Text.Json.Serialization.JsonIgnoreCondition.WhenWritingDefault)]
        public int JoinSlot { get; init; }
        public double FilterLength { get; init; }
        // #409 Interpolate: the curve of the added points (LIBERA_RIBBON_CURVE_*); 0 without them.
        public int Curve { get; init; }
        // #452 on GPU particles: the name of that Interpolate node, for messages. It does not reach the runtime.
        [global::System.Text.Json.Serialization.JsonIgnore(Condition = global::System.Text.Json.Serialization.JsonIgnoreCondition.WhenWritingNull)]
        public string? InterpolateNode { get; init; }
        // #183 Point Order: every strip is a ring (Core's per-strip closed flag); false for the other rules.
        public bool Closed { get; init; }
        // #479 Surface Edges: the index of the Point Set whose edges join the points; none for the other rules.
        [global::System.Text.Json.Serialization.JsonIgnore(Condition = global::System.Text.Json.Serialization.JsonIgnoreCondition.WhenWritingNull)]
        public int? Surface { get; init; }
        // #193: the Constraints of the source that link with this topology and can break links: the strips end at broken ones.
        // Bit k is the particle's k-th Constraint (bit 31 that one and all below); 1 for a Point Set's. 0: none.
        public uint Tear { get; init; }
        // Custom rule: the LFTP binary (base64) of the rule graph; on GPU particles, its register packet.
        public string? Program { get; init; }
        public LiberaFx.Converter.Cpu.CustomTopologyCompilation.GpuProgram? GpuProgram { get; init; }
        private static readonly JsonSerializerOptions Options = new(JsonSerializerDefaults.Web);
        public string Encode() => JsonSerializer.Serialize(this, Options);
        public static ParticleRoute? Decode(GraphNodeSnapshot draw) =>
            Text(draw, ParticleParameter) is { Length: > 0 } json ? JsonSerializer.Deserialize<ParticleRoute>(json, Options) : null;
    }

    public static string Text(GraphNodeSnapshot node, string id) =>
        node.Parameters?.FirstOrDefault(parameter => parameter.Id == id)?.Value is { ValueKind: JsonValueKind.String } value
            ? value.GetString()?.Trim() ?? "" : "";

    /// <summary>Topology names of this document (World Topology and every particle's Topology Graph), in order.</summary>
    public static IReadOnlyList<string> Names(GraphSnapshot root)
    {
        root = EffectNodeSchema.WithoutCopies(root); // the names of a placed effect are its own
        return (GraphLayers.Find(root, GraphLayer.Topology)?.ChildGraph?.Nodes ?? []).Concat(ParticleTopologyNodes(root)).Concat(LocalTopologyNodes(root))
            .Where(node => node.Kind == OutputKind).Select(node => Text(node, OutputParameter))
            .Where(name => name.Length > 0).Distinct(StringComparer.Ordinal).OrderBy(name => name, StringComparer.Ordinal).ToArray();
    }

    /// <summary>#183 root overview: the World Topology Source names that name one of <paramref name="pointSets"/>.</summary>
    public static IReadOnlyList<string> PointSetSources(GraphSnapshot root, IEnumerable<string> pointSets)
    {
        var sets = pointSets.ToHashSet(StringComparer.Ordinal);
        return (GraphLayers.Find(root, GraphLayer.Topology)?.ChildGraph?.Nodes ?? []).Where(node => node.Kind == SourceKind || node.Kind == SurfaceEdgesKind)
            .Select(node => Text(node, node.Kind == SourceKind ? SourceParameter : SurfaceParameter)).Where(sets.Contains).Distinct(StringComparer.Ordinal)
            .OrderBy(name => name, StringComparer.Ordinal).ToArray();
    }

    /// <summary>#183 root overview: the particle systems (any scope) that own a Topology Graph, by name.</summary>
    public static IReadOnlyList<string> TopologyGraphOwners(GraphSnapshot scope) => scope.Nodes
        .Where(node => !GraphLayers.IsLayer(node.Kind))
        .SelectMany(node => ParticleConnect.Topologies(node).Any() ? [node.Name]
            : node.ChildGraph is { } child ? TopologyGraphOwners(child) : [])
        .ToArray();

    /// <summary>The ◆ names of one particle's Connect, top to bottom.</summary>
    public static IReadOnlyList<string> ParticleNames(GraphNodeSnapshot particle) =>
        ParticleConnect.Topologies(particle).SelectMany(ParticleConnect.Names).ToArray();

    private static IEnumerable<GraphNodeSnapshot> ParticleTopologyNodes(GraphSnapshot scope) => scope.Nodes
        .Where(node => !GraphLayers.IsLayer(node.Kind))
        .SelectMany(node => node.Kind == GraphLayers.ParticleTopologyKind ? node.ChildGraph?.Nodes ?? []
            : node.ChildGraph is { } child ? ParticleTopologyNodes(child) : []);

    /// <summary>
    /// For compilation: the graph of each particle's Topology cards moves into the root topology. Its
    /// Sources take the particle's Source name (an internal one when the particle has
    /// none), so the rest of lowering sees ordinary World Topology routes.
    /// </summary>
    public static GraphSnapshot HoistParticleTopologies(GraphSnapshot root)
    {
        // #202: each scope's Local Topology joins the root topology first (TopologyLayer.Local.cs).
        root = HoistLocalTopologies(root);
        if (!HasParticleTopology(root)) return root;
        var nodes = new List<GraphNodeSnapshot>();
        var connections = new List<GraphConnectionSnapshot>();
        var hoisted = HoistScope(root, nodes, connections);
        var withLayer = GraphLayers.Ensure(hoisted, GraphLayer.Topology, out var container);
        var graph = container.ChildGraph ?? new GraphSnapshot([], []);
        var updated = container with { ChildGraph = graph with { Nodes = [.. graph.Nodes, .. nodes], Connections = [.. graph.Connections, .. connections] } };
        return withLayer with { Nodes = withLayer.Nodes.Select(node => node.Id == container.Id ? updated : node).ToArray() };
    }

    private static bool HasParticleTopology(GraphSnapshot scope) => scope.Nodes.Any(node =>
        node.Kind == GraphLayers.ParticleTopologyKind && node.ChildGraph is { Nodes.Count: > 0 } || !GraphLayers.IsLayer(node.Kind) && node.ChildGraph is { } child && HasParticleTopology(child));

    private static GraphSnapshot HoistScope(GraphSnapshot scope, List<GraphNodeSnapshot> nodes, List<GraphConnectionSnapshot> connections) => scope with
    {
        Nodes = scope.Nodes.Select(node =>
        {
            if (GraphLayers.IsLayer(node.Kind) || node.ChildGraph is not { } child) return node;
            if (GraphLayers.IsParticle(node.Kind) && ParticleConnect.Topologies(node).Any(card => card.ChildGraph is { Nodes.Count: > 0 }))
            {
                var name = Text(node, ProducerParameter);
                var parameters = node.Parameters;
                if (name.Length == 0)
                {
                    name = "#particle:" + node.Id.ToString("N");
                    parameters = [.. (parameters ?? []).Where(parameter => parameter.Id != ProducerParameter),
                        new NodeParameterSnapshot(ProducerParameter, "string", JsonSerializer.SerializeToElement(name))];
                }
                foreach (var card in ParticleConnect.Topologies(node))
                {
                    var local = card.ChildGraph ?? new GraphSnapshot([], []);
                    nodes.AddRange(local.Nodes.Select(item => item.Kind == SourceKind
                        ? item with { Parameters = [.. (item.Parameters ?? []).Where(parameter => parameter.Id != SourceParameter),
                            new NodeParameterSnapshot(SourceParameter, "string", JsonSerializer.SerializeToElement(name))] }
                        : item));
                    connections.AddRange(local.Connections);
                }
                var rest = ParticleConnect.WithCards(node, ParticleConnect.Cards(node).Select(card =>
                    card.Kind == GraphLayers.ParticleTopologyKind && card.ChildGraph is { Nodes.Count: > 0 } ? ParticleConnect.Hoisted(card) : card).ToArray());
                return rest with { Parameters = parameters, ChildGraph = HoistScope(rest.ChildGraph!, nodes, connections) };
            }
            return node with { ChildGraph = HoistScope(child, nodes, connections) };
        }).ToArray()
    };

    /// <summary>Files that use named topologies need project format 31.</summary>
    public static bool Contains(GraphSnapshot graph) => graph.Nodes.Any(node =>
        node.Kind == SourceKind || node.Kind == OutputKind || IsRule(node.Kind) || IsCombinator(node.Kind) ||
        (RibbonRendererSchema.Is(node.Kind) || IsProducer(node.Kind) || IsParticleProducer(node.Kind) || IsGpuParticleProducer(node.Kind)) &&
            (Text(node, DrawParameter).Length > 0 || Text(node, ProducerParameter).Length > 0) ||
        node.ChildGraph is { } child && Contains(child));

    internal static InvalidDataException SameName(string name) => new($"Two Topology Outputs are named '{name}'.");

    /// <summary>Topology name → route, validated (unique names; Output ← optional rule ← Source).</summary>
    public static IReadOnlyDictionary<string, IReadOnlyList<Route>> Resolve(GraphSnapshot root)
    {
        root = HoistParticleTopologies(root);
        var result = new Dictionary<string, IReadOnlyList<Route>>(StringComparer.Ordinal);
        if (GraphLayers.Find(root, GraphLayer.Topology)?.ChildGraph is not { } graph) return result;
        var nodes = graph.Nodes.ToDictionary(node => node.Id);
        foreach (var output in graph.Nodes.Where(node => node.Kind == OutputKind))
        {
            var name = Text(output, OutputParameter);
            if (name.Length == 0) throw new InvalidDataException("A Topology Output needs a name.");
            if (result.ContainsKey(name)) throw SameName(name);
            GraphNodeSnapshot? Upstream(GraphNodeSnapshot node, string port = DrawPort)
            {
                var wires = graph.Connections.Where(edge => edge.TargetNodeId == node.Id && edge.TargetPortId == port).ToArray();
                return wires.Length == 1 && nodes.TryGetValue(wires[0].SourceNodeId, out var found) ? found : null;
            }
            // Output <- [Filter / Merge / Interpolate]* <- [rule] <- Source; a Merge gives one branch per input.
            IReadOnlyList<Route> Branches(GraphNodeSnapshot? node, int depth)
            {
                if (depth > 64) throw new InvalidDataException($"Topology '{name}' is nested too deeply.");
                if (node is null) throw new InvalidDataException($"Topology '{name}' needs one connected Source.");
                if (node.Kind == MergeKind)
                {
                    var a = Upstream(node, "a");
                    var b = Upstream(node, "b");
                    if (a is null || b is null) throw new InvalidDataException($"The Merge of topology '{name}' needs both A and B connected.");
                    return [.. Branches(a, depth + 1), .. Branches(b, depth + 1)];
                }
                if (node.Kind == FilterKind)
                {
                    var length = Number(node, "maxLength", 100);
                    if (!double.IsFinite(length) || length <= 0 || length > 1e15)
                        throw new InvalidDataException($"The Filter of topology '{name}' needs a positive length.");
                    var filtered = Branches(Upstream(node), depth + 1);
                    if (filtered.Any(route => route.Pieces > 1))
                        throw new InvalidDataException($"Topology '{name}': put the Filter above Interpolate. Below it, the Filter would measure the short pieces, not the links.");
                    return filtered.Select(route => route with { FilterLength = route.FilterLength > 0 ? Math.Min(route.FilterLength, length) : length }).ToArray();
                }
                if (node.Kind == InterpolateKind)
                {
                    var (pieces, curve) = Interpolation(node, name);
                    var lines = Branches(Upstream(node), depth + 1);
                    if (lines.Any(route => route.Pieces > 1))
                        throw new InvalidDataException($"Topology '{name}' has two Interpolate nodes on one path: keep one and set its Pieces per link.");
                    return lines.Select(route => route with { Pieces = pieces, Curve = curve, PiecesNode = node.Name }).ToArray();
                }
                GraphNodeSnapshot? rule = null;
                var source = node;
                if (IsRule(source.Kind))
                {
                    rule = source;
                    source = Upstream(rule);
                }
                if (source is null || source.Kind != SourceKind)
                    throw new InvalidDataException(rule is null
                        ? $"Topology '{name}' needs one connected Source."
                        : $"The {rule.Name} of topology '{name}' needs one connected Source.");
                var sourceName = Text(source, SourceParameter);
                if (sourceName.Length == 0) throw new InvalidDataException($"The Source of topology '{name}' needs a Source name.");
                return [new Route(sourceName, rule)];
            }
            result[name] = Branches(Upstream(output), 0);
        }
        return result;
    }

    /// <summary>
    /// For compilation: every Ribbon renderer that names a topology gets the internal
    /// wire from the producer with that Source name in its own graph, and loses
    /// the name. Source names stay on producers (they do not reach the runtime).
    /// </summary>
    /// <remarks>#202: compilation passes the tables it built before the Local Field graphs were stripped, so a topology
    /// Source can name a Local Field (its rows follow the World rows in the same table).</remarks>
    public static GraphSnapshot Lower(GraphSnapshot root, LiberaFx.Converter.Cpu.WorldFieldTable? fields = null,
        LiberaFx.Converter.Cpu.PointSetTable? pointSets = null)
    {
        // #202: every ◆ read of a Local Topology is checked against the scope rule before the scopes are merged.
        ValidateLocalReads(root);
        root = HoistParticleTopologies(RibbonRendererSchema.Lift(root));
        var topologies = Resolve(root);
        if (topologies.Count == 0)
            return LowerScope(root, topologies, LiberaFx.Converter.Cpu.WorldFieldTable.Empty, LiberaFx.Converter.Cpu.PointSetTable.Empty);
        return LowerScope(root, topologies, fields ?? LiberaFx.Converter.Cpu.WorldFieldTable.Extract(root),
            pointSets ?? LiberaFx.Converter.Cpu.PointSetTable.Extract(root));
    }

    private static GraphSnapshot LowerScope(GraphSnapshot scope, IReadOnlyDictionary<string, IReadOnlyList<Route>> topologies,
        LiberaFx.Converter.Cpu.WorldFieldTable fields, LiberaFx.Converter.Cpu.PointSetTable pointSets)
    {
        var nodes = scope.Nodes.Select(node => node.ChildGraph is { } child && !GraphLayers.IsLayer(node.Kind)
            ? node with { ChildGraph = LowerScope(child, topologies, fields, pointSets) } : node).ToList();
        var added = new List<GraphConnectionSnapshot>();
        foreach (var draw in nodes.Where(node => RibbonRendererSchema.Is(node.Kind)).ToArray())
        {
            var name = Text(draw, DrawParameter);
            var wired = scope.Connections.Any(edge => edge.TargetNodeId == draw.Id && edge.TargetPortId == DrawPort);
            if (name.Length == 0) continue; // a draw wired to a Ribbon Point List / Point History compiles as it is
            if (wired) throw new InvalidDataException($"Ribbon renderer '{draw.Name}' both names topology '{name}' and has a wired point source: use one of them.");
            if (!topologies.TryGetValue(name, out var routes))
                throw new InvalidDataException($"Ribbon renderer '{draw.Name}' draws topology '{name}', which is not in this effect's World Topology graph.");
            var index = nodes.IndexOf(draw);
            // A Merge draws each branch with its own copy of the draw (same settings and inputs).
            for (var branch = 0; branch < routes.Count; branch++)
            {
                var copy = branch == 0 ? draw : draw with { Id = BranchId(draw.Id, branch), ChildGraph = BranchGraph(draw.ChildGraph, branch) };
                var lowered = LowerBranch(nodes, copy, name, routes[branch], fields, pointSets, added);
                if (branch == 0) nodes[index] = lowered;
                else
                {
                    nodes.Add(lowered);
                    added.AddRange(scope.Connections.Where(edge => edge.TargetNodeId == draw.Id)
                        .Select(edge => edge with { TargetNodeId = copy.Id }));
                }
            }
        }
        return added.Count == 0 && nodes.SequenceEqual(scope.Nodes) ? scope
            : scope with { Nodes = nodes.ToArray(), Connections = [.. scope.Connections, .. added] };
    }

    // A branch copy's Render Graph gets its own node ids (derived, so compiles stay byte-identical).
    private static GraphSnapshot? BranchGraph(GraphSnapshot? graph, int branch)
    {
        if (graph is null) return null;
        var ids = graph.Nodes.ToDictionary(node => node.Id, node => BranchId(node.Id, branch));
        return graph with
        {
            Nodes = graph.Nodes.Select(node => node with { Id = ids[node.Id], ChildGraph = BranchGraph(node.ChildGraph, branch) }).ToArray(),
            Connections = graph.Connections.Select(edge => edge with
            {
                SourceNodeId = ids.GetValueOrDefault(edge.SourceNodeId, edge.SourceNodeId),
                TargetNodeId = ids.GetValueOrDefault(edge.TargetNodeId, edge.TargetNodeId)
            }).ToArray()
        };
    }

    private static Guid BranchId(Guid draw, int branch)
    {
        var bytes = System.Security.Cryptography.MD5.HashData(System.Text.Encoding.UTF8.GetBytes($"topology-branch:{draw:N}:{branch}"));
        return new Guid(bytes);
    }

    // One branch of a named topology on one Ribbon renderer: the lowered draw (and a wire for point lists).
    private static GraphNodeSnapshot LowerBranch(IReadOnlyList<GraphNodeSnapshot> nodes, GraphNodeSnapshot draw, string name, Route route,
        LiberaFx.Converter.Cpu.WorldFieldTable fields, LiberaFx.Converter.Cpu.PointSetTable pointSets,
        List<GraphConnectionSnapshot> added)
    {
        var sourceName = route.SourceName;
        var producers = nodes.Where(node => (IsProducer(node.Kind) || IsParticleProducer(node.Kind) || IsGpuParticleProducer(node.Kind)) &&
            Text(node, ProducerParameter) == sourceName).ToArray();
        var fieldIndex = fields.Find(sourceName);
        var pointSetIndex = pointSets.IndexOf(sourceName);
        var rest = draw.Parameters!.Where(parameter => parameter.Id is not (DrawParameter or ParticleParameter)).ToList();
        // The nodes below the rule: the Filter's length and Interpolate's pieces.
        ParticleRoute Styled(ParticleRoute particle)
        {
            if (route.Pieces > 1) particle = particle with { Subdivisions = route.Pieces, Curve = route.Curve };
            if (route.Rule!.Kind == SurfaceEdgesKind) particle = particle with { Surface = Surface(route.Rule, name, sourceName, particle, pointSets) };
            return particle with { FilterLength = route.FilterLength };
        }
        // #183: Point Order joins a Point Set's own order; particles and Fields have Chain (birth / capture order).
        if (route.Rule?.Kind == PointOrderKind && !(producers.Length == 0 && pointSetIndex >= 0))
            throw new InvalidDataException($"Topology '{name}': Point Order joins the points of a Point Set. '{sourceName}' is not a Point Set; use Chain to join particles in birth order.");
        if (producers.Length == 0 && fieldIndex >= 0 && pointSetIndex >= 0)
            throw new InvalidDataException($"Topology '{name}' uses Source '{sourceName}', which names both a Field and a Point Set. Rename one of them.");
        if (producers.Length == 0 && pointSetIndex >= 0)
        {
            // #103: the Point Set topology — the set's points as of the last step, in the set's own space.
            if (route.Rule is not { } setRule)
                throw new InvalidDataException($"Topology '{name}' uses Point Set '{sourceName}': put a Chain, Spatial (or another topology rule) between its Source and Output.");
            var set = pointSets.Sets[pointSetIndex];
            var points = LIBERA_TOPOLOGY_MAX;
            if (set.Events == LiberaFx.Converter.Cpu.PointSetTable.BrokenEvents) points = Math.Min(points, 4096); // links, not particles: event-points-per-frame
            else if (set.ParticleSystem is { } systemName)
            {
                var system = nodes.FirstOrDefault(node => IsParticleProducer(node.Kind) && node.Name == systemName);
                if (system is not null) points = (int)Math.Clamp(Number(system, "capacity", 1024), 1, LIBERA_TOPOLOGY_MAX);
            }
            var setRoute = Rule(setRule, name, points) with { PointSet = pointSetIndex, Tear = set.Constraint?.Tears(name) == true ? 1u : 0u };
            RequireNoGroup(setRoute, setRule, name, sourceName);
            rest.Add(new NodeParameterSnapshot(ParticleParameter, "string", JsonSerializer.SerializeToElement(Styled(setRoute).Encode())));
            return draw with { Parameters = rest };
        }
        if (producers.Length == 0 && fieldIndex >= 0)
        {
            // W4: the Field topology — what a remembering Field captured.
            var field = fields.Fields[fieldIndex];
            if (!field.Memory)
                throw new InvalidDataException($"Topology '{name}' uses Field '{sourceName}', which does not remember: turn on Remember what comes in.");
            if (route.Rule is not { } fieldRule)
                throw new InvalidDataException($"Topology '{name}' uses Field '{sourceName}': put a Trail, Chain or Radial (or another topology rule) between its Source and Output.");
            // The Field runs with the CPU particles of the draw's scope (it has the Field table).
            if (!nodes.Any(node => IsParticleProducer(node.Kind)))
                throw new InvalidDataException($"Topology '{name}' uses Field '{sourceName}': Ribbon renderer '{draw.Name}' needs a CPU particle system next to it (Fields run with the CPU particles).");
            if (field.MaxSources > LIBERA_TOPOLOGY_MAX)
                throw new InvalidDataException($"Topology '{name}': Field '{sourceName}' may hold up to {field.MaxSources} particles; a topology supports up to {LIBERA_TOPOLOGY_MAX}.");
            var fieldRoute = Rule(fieldRule, name, (int)field.MaxSources) with { Field = fieldIndex };
            if (fieldRoute.Rule == "radial")
                fieldRoute = fieldRoute with
                {
                    CenterX = fieldRoute.CenterX + field.Offset.X, CenterY = fieldRoute.CenterY + field.Offset.Y,
                    CenterZ = fieldRoute.CenterZ + field.Offset.Z
                };
            RequireNoGroup(fieldRoute, fieldRule, name, sourceName);
            rest.Add(new NodeParameterSnapshot(ParticleParameter, "string", JsonSerializer.SerializeToElement(Styled(fieldRoute).Encode())));
            return draw with { Parameters = rest };
        }
        if (producers.Length != 1)
            throw new InvalidDataException(producers.Length == 0
                ? $"Topology '{name}' uses Source '{sourceName}', but no Ribbon Point List, Point History, CPU / GPU particle system next to Ribbon renderer '{draw.Name}', Field or Point Set has that Source name."
                : $"More than one point source is named '{sourceName}'.");
        var producer = producers[0];
        if (IsGpuParticleProducer(producer.Kind))
        {
            // W6-2: the GPU program builds the strips from its particle buffer and draws them.
            if (route.Rule is not { } gpuRule)
                throw new InvalidDataException($"Topology '{name}' uses the GPU particles of '{sourceName}': put a Trail, Chain or Radial (or another topology rule) between its Source and Output.");
            var gpuRoute = Styled(GpuParticle(producer, gpuRule, name)) with { InterpolateNode = route.PiecesNode };
            RequireInterpolated(gpuRoute, name);
            rest.Add(new NodeParameterSnapshot(ParticleParameter, "string", JsonSerializer.SerializeToElement(gpuRoute.Encode())));
        }
        else if (IsParticleProducer(producer.Kind))
        {
            // W3-2: particles are not wired; the draw carries the system and the rule for the engine.
            if (route.Rule is not { } rule)
                throw new InvalidDataException($"Topology '{name}' uses the particles of '{sourceName}': put a Trail, Chain or Radial (or another topology rule) between its Source and Output.");
            rest.Add(new NodeParameterSnapshot(ParticleParameter, "string",
                JsonSerializer.SerializeToElement(Styled(Particle(producer, rule, name) with { Tear = LiberaFx.Converter.Cpu.CpuParticleCompilation.ConstraintTears(producer, name) }).Encode())));
        }
        else
        {
            if (route.Rule is { } rule)
                throw new InvalidDataException($"Topology '{name}' has a {rule.Name}, but Ribbon Point List and Point History are already lines; connect their Source straight to the Output.");
            if (route.FilterLength > 0)
                throw new InvalidDataException($"Topology '{name}': a Filter needs particles or a Field; Ribbon Point List and Point History are drawn as they are.");
            if (route.Pieces > 1)
                throw new InvalidDataException($"Topology '{name}': Interpolate needs particles, a Field or a Point Set; Ribbon Point List and Point History are drawn as they are.");
            added.Add(new GraphConnectionSnapshot(producer.Id, draw.Id, DrawPort));
        }
        // The lowered draw is exactly the wired draw, so lowering again (a nested compile) changes nothing.
        return draw with { Parameters = rest.Count == 0 ? null : rest };
    }

    // #479 the Point Set whose edges join the points: the one that the card names, or the Source itself when that is a Point Set.
    private static int Surface(GraphNodeSnapshot rule, string name, string sourceName, ParticleRoute route, LiberaFx.Converter.Cpu.PointSetTable pointSets)
    {
        if (route.Field >= 0)
            throw new InvalidDataException($"Topology '{name}': Surface Edges joins particles or the points of a Point Set. '{sourceName}' is a Field, whose points have no place on a surface.");
        var surface = Text(rule, SurfaceParameter);
        var index = surface.Length == 0 ? route.PointSet : pointSets.IndexOf(surface);
        if (index < 0)
            throw new InvalidDataException(surface.Length == 0
                ? $"Topology '{name}': the {rule.Name} needs a Surface. Choose the Point Set whose edges join the particles of '{sourceName}'."
                : $"Topology '{name}': Point Set '{surface}' is not in the Attribute Graph. Add a Point Set Output named '{surface}'.");
        var set = pointSets.Sets[index];
        if (set.ParticleSystem is not null || set.Events != 0 || set.Topology is not null || set.PointSlot is not null || set.Shared is not null)
            throw new InvalidDataException($"Topology '{name}': Point Set '{set.Name}' has no surface. Surface Edges needs a shape, a mesh or a spline.");
        return index;
    }

    /// <summary>
    /// #103 Topology Points: the rule a Point Set built from topology <paramref name="topology"/> runs in Core, with the
    /// same Source lookup as a Ribbon renderer at the root (CPU particles, a remembering Field or another Point Set).
    /// </summary>
    /// <summary>#193: how many branches ◆ topology merges (0 when it does not exist), for the Constraint's link sets.</summary>
    public static int BranchCount(GraphSnapshot root, string topology) =>
        Resolve(HoistParticleTopologies(RibbonRendererSchema.Lift(root))).TryGetValue(topology, out var routes) ? routes.Count : 0;

    // branch: -1 for Topology Points (one branch only); #193 Constraint link sets name the branch they build.
    public static ParticleRoute PointSetRoute(GraphSnapshot root, string topology, string pointSet,
        LiberaFx.Converter.Cpu.PointSetTable pointSets, int branch = -1)
    {
        root = HoistParticleTopologies(RibbonRendererSchema.Lift(root));
        if (!Resolve(root).TryGetValue(topology, out var routes))
            throw new InvalidDataException($"Point Set '{pointSet}' uses topology '{topology}', which is not in this effect's Topology graph.");
        if (branch < 0 && routes.Count != 1)
            throw new InvalidDataException($"Point Set '{pointSet}': topology '{topology}' merges {routes.Count} branches. Topology Points take one branch.");
        if (branch >= routes.Count)
            throw new InvalidDataException($"Point Set '{pointSet}': topology '{topology}' has no branch {branch}.");
        var picked = routes[Math.Max(branch, 0)];
        // #202: a root Local Field (a remembering Local Collect) can be the Source too.
        var fields = GraphLayers.Find(root, GraphLayer.Field) is null && GraphLayers.LocalField(root) is null
            ? LiberaFx.Converter.Cpu.WorldFieldTable.Empty : LiberaFx.Converter.Cpu.WorldFieldTable.Extract(root);
        var definition = GraphNodeDefinition.Find(RibbonRendererSchema.CpuKind)!;
        var draw = new GraphNodeSnapshot(Guid.Empty, RibbonRendererSchema.CpuKind, pointSet, 0, 0, definition.PortType, definition.PortCategory, Parameters: []);
        var lowered = LowerBranch(root.Nodes.ToList(), draw, topology, picked, fields, pointSets, []);
        var route = ParticleRoute.Decode(lowered)
            ?? throw new InvalidDataException($"Point Set '{pointSet}': topology '{topology}' draws a Ribbon Point List or Point History. Topology Points need particles, a Field or a Point Set as the Source.");
        // #140: a topology built by GPU particles is published on the GPU (GpuPointSetSources); CPU readers read it back.
        if (route.PointSet >= 0 && pointSets.Sets[route.PointSet].Name == pointSet)
            throw new InvalidDataException($"Point Set '{pointSet}' is built from its own topology.");
        return route;
    }

    /// <summary>GPU neighbour rules search every particle slot: their systems hold at most this many particles.</summary>
    public const int GpuNeighbourMaxCapacity = 8192;

    private const int LIBERA_TOPOLOGY_MAX = 65536;

    private static ParticleRoute Particle(GraphNodeSnapshot system, GraphNodeSnapshot rule, string name)
    {
        var capacity = Number(system, "capacity", 1024);
        if (capacity is < 1 or > LIBERA_TOPOLOGY_MAX || capacity != Math.Floor(capacity))
            throw new InvalidDataException($"Topology '{name}': a ribbon of particles supports systems with a capacity of 1 to 65536.");
        var route = Rule(rule, name, (int)capacity) with { System = system.Id };
        if (route.JoinAttribute is not { } group) return route;
        return ParticleAttributeSchema.Layout(ParticleAttributeSchema.Read(system.Parameters)).Places.TryGetValue(group, out var place) && VariableSchema.Width(place.Type) == 1
            ? route with { JoinSlot = place.Slot } : throw NoGroup(rule, name, group, system);
    }

    /// <summary>GPU limits (W6-2): the trail history and the built points stay within a fixed budget.</summary>
    public const long GpuTopologyMaxTrailPoints = 2L * 1024 * 1024;

    private static ParticleRoute GpuParticle(GraphNodeSnapshot system, GraphNodeSnapshot rule, string name)
    {
        var capacity = (int)LiberaFx.Services.Gpu.GpuParticleEditorService.ReadState(system).Program.Capacity;
        if (capacity is < 1 or > LIBERA_TOPOLOGY_MAX)
            throw new InvalidDataException($"Topology '{name}': a ribbon of GPU particles supports systems with a capacity of 1 to 65536.");
        if (rule.Kind == CustomKind)
        {
            // GpuTopologyCustom ranks and searches every slot, like the neighbour rules.
            if (capacity > GpuNeighbourMaxCapacity)
                throw new InvalidDataException($"Topology '{name}': Custom Topology of GPU particles supports systems with a capacity of up to {GpuNeighbourMaxCapacity} ({capacity}).");
            var state = LiberaFx.Services.Gpu.GpuParticleEditorService.ReadState(system);
            return new ParticleRoute(system.Id, "custom", 0, 0, 0, capacity, 1, 1, 0, 1, Gpu: true)
            {
                GpuProgram = LiberaFx.Converter.Cpu.CustomTopologyCompilation.CompileGpu(rule, LiberaFx.Converter.Gpu.GpuStoredAttributes.Of(state.Program))
            };
        }
        var route = Rule(rule, name, capacity) with { System = system.Id, Gpu = true };
        if (route.Rule is "spatial" or "shortestPath" or "propagation" && capacity > GpuNeighbourMaxCapacity)
            throw new InvalidDataException($"Topology '{name}': {rule.Name} of GPU particles supports systems with a capacity of up to {GpuNeighbourMaxCapacity} ({capacity}).");
        if (route.JoinAttribute is { } group && !GroupAttributes(system).Contains(group, StringComparer.Ordinal)) throw NoGroup(rule, name, group, system);
        if (route.Rule == "trail" && (long)capacity * route.TrailPoints > GpuTopologyMaxTrailPoints)
            throw new InvalidDataException($"Topology '{name}': capacity × Trail points must be at most {GpuTopologyMaxTrailPoints} on the GPU ({capacity} × {route.TrailPoints}).");
        if (route.Rule == "chain" && route.TrailPoints > 0 && capacity % route.TrailPoints != 0)
            throw new InvalidDataException($"Topology '{name}': the lines of {route.TrailPoints} points need GPU particles with a capacity that is a multiple of it, such as {(capacity / route.TrailPoints + 1) * route.TrailPoints} instead of {capacity}.");
        return route;
    }

    /// <summary>#524: the attributes of a particle system that can be the Group of a neighbour rule: those with one number.</summary>
    public static IReadOnlyList<string> GroupAttributes(GraphNodeSnapshot system) => IsGpuParticleProducer(system.Kind)
        ? [.. LiberaFx.Services.Gpu.GpuParticleEditorService.ReadState(system).Program.Attributes
            .Where(attribute => RenderParticleCustomSchema.IsNamed(attribute.Id) && attribute.Type <= LiberaFx.Converter.Gpu.GpuType.Bool).Select(attribute => attribute.Id)]
        : [.. ParticleAttributeSchema.Read(system.Parameters).Where(attribute => VariableSchema.Width(attribute.Type) == 1).Select(attribute => attribute.Name)];

    /// <summary>The same for the particles that flow into a rule of a topology graph, for the list on its card.</summary>
    public static IReadOnlyList<string> GroupAttributes(GraphSnapshot root, Guid rule)
    {
        try { root = HoistParticleTopologies(root); }
        catch (InvalidDataException) { return []; } // two topologies of one name: the card still opens
        if (GraphLayers.Find(root, GraphLayer.Topology)?.ChildGraph is not { } graph) return [];
        var source = graph.Connections.FirstOrDefault(edge => edge.TargetNodeId == rule && edge.TargetPortId == DrawPort) is { } wire
            ? graph.Nodes.FirstOrDefault(node => node.Id == wire.SourceNodeId && node.Kind == SourceKind) : null;
        if (source is null || Text(source, SourceParameter) is not { Length: > 0 } name) return [];
        IEnumerable<GraphNodeSnapshot> Systems(GraphSnapshot scope) => scope.Nodes.Where(node => !GraphLayers.IsLayer(node.Kind)).SelectMany(node =>
            IsParticleProducer(node.Kind) || IsGpuParticleProducer(node.Kind) ? Text(node, ProducerParameter) == name ? [node] : []
            : node.ChildGraph is { } child ? Systems(child) : []);
        return Systems(root).SelectMany(GroupAttributes).Distinct(StringComparer.Ordinal).ToArray();
    }

    private static InvalidDataException NoGroup(GraphNodeSnapshot rule, string topology, string group, GraphNodeSnapshot system) =>
        new($"The {rule.Name} of topology '{topology}' takes '{group}' as its Group, but '{system.Name}' has no custom attribute of that name with one number. " +
            (GroupAttributes(system) is { Count: > 0 } names ? $"It has: {string.Join(", ", names)}." : "Add one to the particle's Custom Attributes."));

    private static void RequireNoGroup(ParticleRoute route, GraphNodeSnapshot rule, string topology, string source)
    {
        if (route.JoinGroup != 0)
            throw new InvalidDataException($"The {rule.Name} of topology '{topology}' has a Group, but '{source}' is a Field or a Point Set, whose points have no custom attributes. Clear the Group, or use the particles of a CPU or GPU Particle as the Source.");
    }

    // The rule's settings for up to `capacity` points (System and Field are set by the caller).
    private static ParticleRoute Rule(GraphNodeSnapshot rule, string name, int capacity)
    {
        var trailRule = rule.Kind == TrailKind;
        var tailWidth = Number(rule, "tailWidth", trailRule ? 0 : 1);
        var tailAlpha = Number(rule, "tailAlpha", trailRule ? 0 : 1);
        if (!double.IsFinite(tailWidth) || tailWidth is < 0 or > 1e6 || !double.IsFinite(tailAlpha) || tailAlpha is < 0 or > 1)
            throw new InvalidDataException($"The {rule.Name} of topology '{name}' needs a tail width of 0 or more and a tail opacity of 0 to 1.");
        if (trailRule)
        {
            var points = Number(rule, "points", 32);
            var age = Number(rule, "maxAge", 0.5);
            var spacing = Number(rule, "minDistance", 0);
            var length = Number(rule, "maxLength", 0);
            if (points is < 2 or > 4096 || points != Math.Floor(points) || !double.IsFinite(age) || age <= 0 || age > 1e6 ||
                !double.IsFinite(spacing) || spacing is < 0 or > 1e6 || !double.IsFinite(length) || length is < 0 or > 1e15)
                throw new InvalidDataException($"The Trail of topology '{name}' needs 2 to 4096 points, a positive length in seconds, a length in distance and a point spacing of 0 or more.");
            return new ParticleRoute(Guid.Empty, "trail", (int)points, age, 0, capacity, tailWidth, tailAlpha, spacing, 1)
                { MaxLength = length };
        }
        if (rule.Kind == RadialKind)
        {
            var center = Vector(rule, "center");
            if (center.Any(value => !double.IsFinite(value) || Math.Abs(value) > float.MaxValue))
                throw new InvalidDataException($"The Radial of topology '{name}' needs a finite center.");
            return new ParticleRoute(Guid.Empty, "radial", 0, 0, 0, capacity, tailWidth, tailAlpha, 0, 1,
                CenterX: center[0], CenterY: center[1], CenterZ: center[2]);
        }
        if (rule.Kind == CustomKind)
            return new ParticleRoute(Guid.Empty, "custom", 0, 0, 0, capacity, 1, 1, 0, 1)
            {
                Program = Convert.ToBase64String(LiberaFx.Converter.Cpu.CustomTopologyCompilation.Compile(rule))
            };
        if (rule.Kind == SequentialKind)
            return new ParticleRoute(Guid.Empty, "sequential", 0, 0, 0, capacity, tailWidth, tailAlpha, 0, 1);
        if (rule.Kind == PointOrderKind)
            return new ParticleRoute(Guid.Empty, "pointOrder", 0, 0, 0, capacity, tailWidth, tailAlpha, 0, 1)
                { Closed = Flag(rule, "closed", false) };
        if (rule.Kind == SurfaceEdgesKind)
            return new ParticleRoute(Guid.Empty, "surfaceEdges", 0, 0, 0, capacity, tailWidth, tailAlpha, 0, 1);
        if (IsNeighbourRule(rule.Kind))
        {
            var radius = Number(rule, "radius", 100);
            var neighbours = Number(rule, "maxNeighbors", 4);
            if (!double.IsFinite(radius) || radius <= 0 || radius > 1e15 || neighbours is < 1 or > 64 || neighbours != Math.Floor(neighbours))
                throw new InvalidDataException($"The {rule.Name} of topology '{name}' needs a positive radius and 1 to 64 neighbours.");
            // #524 what may be a neighbour: one rule for the three, as they share one search.
            var nearest = Number(rule, "minDistance", 0);
            if (!double.IsFinite(nearest) || nearest is < 0 or > 1e6 || nearest >= radius)
                throw new InvalidDataException($"The {rule.Name} of topology '{name}' needs a Min Distance of 0 to 1,000,000 that is less than its Neighbour radius.");
            var group = Text(rule, GroupParameter);
            var join = Text(rule, "joinGroup");
            if (join is not ("" or "other" or "same"))
                throw new InvalidDataException($"The {rule.Name} of topology '{name}' connects different groups (other) or the same group (same), not '{join}'.");
            var neighbourRoute = new ParticleRoute(Guid.Empty, rule.Kind == SpatialKind ? "spatial" : rule.Kind == ShortestPathKind ? "shortestPath" : "propagation",
                0, 0, 0, capacity, tailWidth, tailAlpha, nearest, 1)
            {
                Radius = radius, MaxNeighbors = (int)neighbours,
                JoinGroup = group.Length == 0 ? 0 : join == "same" ? 2 : 1, JoinAttribute = group.Length == 0 ? null : group
            };
            if (rule.Kind == ShortestPathKind)
            {
                var reach = Number(rule, "maxDistance", 0);
                var metric = Number(rule, "metric", 0);
                var falloff = Number(rule, "falloff", 0);
                if (!double.IsFinite(reach) || reach < 0 || reach > 1e15 || metric is not (0 or 1) || falloff is not (0 or 1 or 2))
                    throw new InvalidDataException($"The Shortest Path of topology '{name}' needs a reach of 0 or more.");
                return neighbourRoute with { MaxDistance = reach, Metric = (int)metric, Falloff = (int)falloff };
            }
            if (rule.Kind == PropagationKind)
            {
                var aggregate = Number(rule, "aggregate", 0);
                var passes = Number(rule, "passes", 1);
                var blend = Number(rule, "blendWeight", 0.5);
                if (aggregate is not (0 or 1 or 2 or 3) || passes is < 1 or > 4 || passes != Math.Floor(passes) ||
                    !double.IsFinite(blend) || blend is < 0 or > 1)
                    throw new InvalidDataException($"The Neighbor Propagation of topology '{name}' needs 1 to 4 passes and a blend of 0 to 1.");
                return neighbourRoute with { Aggregate = (int)aggregate, Passes = (int)passes, BlendWeight = blend, IncludeSelf = Flag(rule, "includeSelf", true) };
            }
            return neighbourRoute;
        }
        var segment = Number(rule, "maxSegment", 0);
        if (!double.IsFinite(segment) || segment < 0 || segment > 1e15)
            throw new InvalidDataException($"The Chain of topology '{name}' needs a nonnegative break distance.");
        // The points of one line: 0 joins all into one.
        var line = Number(rule, "pointsPerLine", 0);
        if (line is < 0 or 1 or > LIBERA_TOPOLOGY_MAX || line != Math.Floor(line))
            throw new InvalidDataException($"The Chain of topology '{name}' needs 2 to 65536 points per line, or 0 for one line through all.");
        return new ParticleRoute(Guid.Empty, "chain", (int)line, 0, segment, capacity, tailWidth, tailAlpha, 0, 1);
    }

    private static double[] Vector(GraphNodeSnapshot node, string id) =>
        node.Parameters?.FirstOrDefault(parameter => parameter.Id == id)?.Value is { ValueKind: JsonValueKind.Array } value
            ? value.EnumerateArray().Select(item => item.ValueKind == JsonValueKind.Number ? item.GetDouble() : double.NaN).ToArray() is { Length: 3 } items
                ? items : [double.NaN, double.NaN, double.NaN]
            : [0, 0, 0];

    private static bool Flag(GraphNodeSnapshot node, string id, bool fallback) =>
        node.Parameters?.FirstOrDefault(parameter => parameter.Id == id)?.Value is { ValueKind: JsonValueKind.True or JsonValueKind.False } value
            ? value.GetBoolean() : fallback;

    private static double Number(GraphNodeSnapshot node, string id, double fallback) =>
        node.Parameters?.FirstOrDefault(parameter => parameter.Id == id)?.Value is { ValueKind: JsonValueKind.Number } value
            ? value.GetDouble() : fallback;

    private static GraphNodeSnapshot Create(GraphNodeKind kind, Guid id, double x, double y, params (string Id, string Type, object Value)[] parameters)
    {
        var definition = GraphNodeDefinition.Find(kind) ?? throw new InvalidDataException($"Node definition '{kind.Value}' is missing.");
        return new GraphNodeSnapshot(id, definition.Kind, definition.Name, x, y, definition.PortType, definition.PortCategory,
            Parameters: parameters.Select(parameter => new NodeParameterSnapshot(parameter.Id, parameter.Type,
                JsonSerializer.SerializeToElement(parameter.Value))).ToArray());
    }

    private static IEnumerable<string> AllProducerNames(GraphSnapshot scope) =>
        scope.Nodes.Where(node => IsProducer(node.Kind)).Select(node => Text(node, ProducerParameter)).Where(name => name.Length > 0)
            .Concat(scope.Nodes.Where(node => node.ChildGraph is not null).SelectMany(node => AllProducerNames(node.ChildGraph!)));

    private static Guid StableId(string key) => new(System.Security.Cryptography.MD5.HashData(System.Text.Encoding.UTF8.GetBytes("liberafx-w3:" + key)));

    private static GraphNodeSnapshot Create(GraphNodeKind kind, Guid id, double x, double y, (string Id, string Value) parameter)
    {
        var definition = GraphNodeDefinition.Find(kind) ?? throw new InvalidDataException($"Node definition '{kind.Value}' is missing.");
        return new GraphNodeSnapshot(id, definition.Kind, definition.Name, x, y, definition.PortType, definition.PortCategory,
            Parameters: [new NodeParameterSnapshot(parameter.Id, "string", JsonSerializer.SerializeToElement(parameter.Value))]);
    }
}
