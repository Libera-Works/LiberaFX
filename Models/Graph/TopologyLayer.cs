using System.Text.Json;

namespace LiberaFx.Models.Graph;

/// <summary>
/// Root World Topology graph (world-layers.md §6, W3). Point producers stay in the
/// Effect Graph and carry a Source name (Ribbon Point List / Point History);
/// the World Topology graph picks them with Source nodes and names the result with a
/// Topology Output; Ribbon Draw in the Effect Graph draws a ◆ topology by name.
///
/// Compilation lowers the name back to the producer → Ribbon Draw "points" wire,
/// so packages and engines are unchanged. That wire is also authored directly:
/// a Ribbon Point List / Point History wired to a Ribbon Draw (no name) draws a line
/// particles do not make, such as a rope with fixed ends.
/// </summary>
public static class TopologyLayer
{
    public static readonly GraphNodeKind SourceKind = new("TopologySource");
    public static readonly GraphNodeKind OutputKind = new("TopologyOutput");
    public static readonly GraphNodeKind DrawKind = new("RibbonDraw");
    public static readonly GraphNodeKind TrailKind = new("TopologyTrail");
    public static readonly GraphNodeKind ChainKind = new("TopologyChain");
    public static readonly GraphNodeKind RadialKind = new("TopologyRadial");
    // Restored DAG rules (topology-ops-restore): neighbour rules, the spawn-order diagnostic, and the combinators.
    public static readonly GraphNodeKind SpatialKind = new("TopologySpatial");
    public static readonly GraphNodeKind ShortestPathKind = new("TopologyShortestPath");
    public static readonly GraphNodeKind PropagationKind = new("TopologyPropagation");
    public static readonly GraphNodeKind SequentialKind = new("TopologySequential");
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
    public const int ProjectFormatVersion = 31;

    public static bool IsProducer(GraphNodeKind kind) => kind.Value is "RibbonPointList" or "RibbonPointHistory";
    public static bool IsParticleProducer(GraphNodeKind kind) => kind.Value == "CpuParticle";
    /// <summary>W6-2: a GPU particle system with a Source name is a topology source too (built and drawn on the GPU).</summary>
    public static bool IsGpuParticleProducer(GraphNodeKind kind) => kind.Value == "GpuParticle";
    public static bool IsRule(GraphNodeKind kind) => kind == TrailKind || kind == ChainKind || kind == RadialKind ||
        kind == SpatialKind || kind == ShortestPathKind || kind == PropagationKind || kind == SequentialKind || kind == CustomKind;
    public static bool IsCombinator(GraphNodeKind kind) => kind == MergeKind || kind == FilterKind;

    /// <summary>One drawn branch of a named topology: its Source name, the optional rule, and the Filter length (0 none).</summary>
    public sealed record Route(string SourceName, GraphNodeSnapshot? Rule)
    {
        public double FilterLength { get; init; }
    }

    /// <summary>
    /// What a Ribbon Draw of a particle source sends to the engine (render config ribbon.topology).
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
        public double FilterLength { get; init; }
        // Custom rule: the LFTP binary (base64) of the rule graph; on GPU particles, its register packet.
        public string? Program { get; init; }
        public LiberaFx.Services.Compilation.CustomTopologyCompilation.GpuProgram? GpuProgram { get; init; }
        private static readonly JsonSerializerOptions Options = new(JsonSerializerDefaults.Web);
        public string Encode() => JsonSerializer.Serialize(this, Options);
        public static ParticleRoute? Decode(GraphNodeSnapshot draw) =>
            Text(draw, ParticleParameter) is { Length: > 0 } json ? JsonSerializer.Deserialize<ParticleRoute>(json, Options) : null;
    }

    public static string Text(GraphNodeSnapshot node, string id) =>
        node.Parameters?.FirstOrDefault(parameter => parameter.Id == id)?.Value is { ValueKind: JsonValueKind.String } value
            ? value.GetString()?.Trim() ?? "" : "";

    /// <summary>Topology names of this document (World Topology and every particle's Topology Graph), in order.</summary>
    public static IReadOnlyList<string> Names(GraphSnapshot root) =>
        (GraphLayers.Find(root, GraphLayer.Topology)?.ChildGraph?.Nodes ?? []).Concat(ParticleTopologyNodes(root))
            .Where(node => node.Kind == OutputKind).Select(node => Text(node, OutputParameter))
            .Where(name => name.Length > 0).Distinct(StringComparer.Ordinal).OrderBy(name => name, StringComparer.Ordinal).ToArray();

    /// <summary>Topology Output names of one particle's Topology Graph.</summary>
    public static IReadOnlyList<string> ParticleNames(GraphNodeSnapshot particle) =>
        (GraphLayers.ParticleTopology(particle)?.ChildGraph?.Nodes ?? []).Where(node => node.Kind == OutputKind)
            .Select(node => Text(node, OutputParameter)).Where(name => name.Length > 0).ToArray();

    private static IEnumerable<GraphNodeSnapshot> ParticleTopologyNodes(GraphSnapshot scope) => scope.Nodes
        .Where(node => !GraphLayers.IsLayer(node.Kind))
        .SelectMany(node => node.Kind == GraphLayers.ParticleTopologyKind ? node.ChildGraph?.Nodes ?? []
            : node.ChildGraph is { } child ? ParticleTopologyNodes(child) : []);

    /// <summary>
    /// For compilation: each particle's Topology Graph moves into the root topology. Its
    /// Sources take the particle's Source name (an internal one when the particle has
    /// none), so the rest of lowering sees ordinary World Topology routes.
    /// </summary>
    public static GraphSnapshot HoistParticleTopologies(GraphSnapshot root)
    {
        if (!HasParticleTopology(root)) return root;
        var nodes = new List<GraphNodeSnapshot>();
        var connections = new List<GraphConnectionSnapshot>();
        var hoisted = HoistScope(root, nodes, connections);
        var withLayer = GraphLayers.Ensure(hoisted, GraphLayer.Topology, out var container);
        var graph = container.ChildGraph ?? new GraphSnapshot([], []);
        var updated = container with { ChildGraph = graph with { Nodes = [.. graph.Nodes, .. nodes], Connections = [.. graph.Connections, .. connections] } };
        return withLayer with { Nodes = withLayer.Nodes.Select(node => node.Id == container.Id ? updated : node).ToArray() };
    }

    /// <summary>
    /// For compilation: a particle's Ribbon renderers (Ribbon Draws inside the CPU / GPU particle) move
    /// next to the particle as ordinary named Ribbon Draws. One that names no topology yet draws nothing.
    /// A CPU renderer's Particle Input Material takes the wire that feeds the particle's port.
    /// </summary>
    public static GraphSnapshot HoistParticleRibbons(GraphSnapshot scope)
    {
        if (!HasParticleRibbon(scope)) return scope;
        var nodes = new List<GraphNodeSnapshot>();
        var connections = scope.Connections.ToList();
        foreach (var original in scope.Nodes)
        {
            var node = original;
            if (!GraphLayers.IsLayer(node.Kind) && node.ChildGraph is { } nested && !GraphLayers.IsParticle(node.Kind))
                node = node with { ChildGraph = HoistParticleRibbons(nested) };
            if (GraphLayers.IsParticle(node.Kind) && node.ChildGraph is { } child &&
                child.Nodes.Any(item => CpuParticleSchema.IsRibbonRenderer(item.Kind)))
            {
                var ribbons = child.Nodes.Where(item => CpuParticleSchema.IsRibbonRenderer(item.Kind)).ToArray();
                var ids = ribbons.Select(item => item.Id).ToHashSet();
                var feeds = child.Connections.Where(edge => ids.Contains(edge.TargetNodeId)).ToArray();
                // Particle Input Materials that only feed Ribbon renderers leave with them.
                var inputs = feeds.Select(edge => edge.SourceNodeId).Distinct()
                    .Where(id => child.Connections.All(edge => edge.SourceNodeId != id || ids.Contains(edge.TargetNodeId))).ToHashSet();
                foreach (var (ribbon, index) in ribbons.Select((item, index) => (item, index)))
                {
                    if (Text(ribbon, DrawParameter).Length == 0) continue;
                    nodes.Add(ribbon with { X = node.X + 320, Y = node.Y + 160 * (index + 1) });
                    foreach (var feed in feeds.Where(edge => edge.TargetNodeId == ribbon.Id))
                        connections.AddRange(scope.Connections
                            .Where(edge => edge.TargetNodeId == node.Id && edge.TargetPortId == CpuParticleSchema.PortId(feed.SourceNodeId))
                            .Select(edge => edge with { TargetNodeId = ribbon.Id, TargetPortId = feed.TargetPortId }));
                }
                var ports = inputs.Select(CpuParticleSchema.PortId).ToHashSet(StringComparer.Ordinal);
                connections.RemoveAll(edge => edge.TargetNodeId == node.Id && ports.Contains(edge.TargetPortId ?? ""));
                node = node with { ChildGraph = HoistParticleRibbons(child with
                {
                    Nodes = child.Nodes.Where(item => !ids.Contains(item.Id) && !inputs.Contains(item.Id)).ToArray(),
                    Connections = child.Connections.Where(edge => !ids.Contains(edge.TargetNodeId) && !inputs.Contains(edge.SourceNodeId)).ToArray()
                }) };
            }
            else if (GraphLayers.IsParticle(node.Kind) && node.ChildGraph is { } inner)
                node = node with { ChildGraph = HoistParticleRibbons(inner) };
            nodes.Add(node);
        }
        return scope with { Nodes = nodes.ToArray(), Connections = connections.ToArray() };
    }

    private static bool HasParticleRibbon(GraphSnapshot scope) => scope.Nodes.Any(node =>
        !GraphLayers.IsLayer(node.Kind) && node.ChildGraph is { } child &&
        (GraphLayers.IsParticle(node.Kind) && child.Nodes.Any(item => CpuParticleSchema.IsRibbonRenderer(item.Kind)) || HasParticleRibbon(child)));

    private static bool HasParticleTopology(GraphSnapshot scope) => scope.Nodes.Any(node =>
        node.Kind == GraphLayers.ParticleTopologyKind || !GraphLayers.IsLayer(node.Kind) && node.ChildGraph is { } child && HasParticleTopology(child));

    private static GraphSnapshot HoistScope(GraphSnapshot scope, List<GraphNodeSnapshot> nodes, List<GraphConnectionSnapshot> connections) => scope with
    {
        Nodes = scope.Nodes.Select(node =>
        {
            if (GraphLayers.IsLayer(node.Kind) || node.ChildGraph is not { } child) return node;
            if (GraphLayers.IsParticle(node.Kind) && GraphLayers.ParticleTopology(node) is { } container)
            {
                var name = Text(node, ProducerParameter);
                var parameters = node.Parameters;
                if (name.Length == 0)
                {
                    name = "#particle:" + node.Id.ToString("N");
                    parameters = [.. (parameters ?? []).Where(parameter => parameter.Id != ProducerParameter),
                        new NodeParameterSnapshot(ProducerParameter, "string", JsonSerializer.SerializeToElement(name))];
                }
                var local = container.ChildGraph ?? new GraphSnapshot([], []);
                nodes.AddRange(local.Nodes.Select(item => item.Kind == SourceKind
                    ? item with { Parameters = [.. (item.Parameters ?? []).Where(parameter => parameter.Id != SourceParameter),
                        new NodeParameterSnapshot(SourceParameter, "string", JsonSerializer.SerializeToElement(name))] }
                    : item));
                connections.AddRange(local.Connections);
                child = child with { Nodes = child.Nodes.Where(item => item.Id != container.Id).ToArray() };
                return node with { Parameters = parameters, ChildGraph = HoistScope(child, nodes, connections) };
            }
            return node with { ChildGraph = HoistScope(child, nodes, connections) };
        }).ToArray()
    };

    /// <summary>Files that use named topologies need project format 31.</summary>
    public static bool Contains(GraphSnapshot graph) => graph.Nodes.Any(node =>
        node.Kind == SourceKind || node.Kind == OutputKind || IsRule(node.Kind) || IsCombinator(node.Kind) ||
        (node.Kind == DrawKind || IsProducer(node.Kind) || IsParticleProducer(node.Kind) || IsGpuParticleProducer(node.Kind)) &&
            (Text(node, DrawParameter).Length > 0 || Text(node, ProducerParameter).Length > 0) ||
        node.ChildGraph is { } child && Contains(child));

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
            if (result.ContainsKey(name)) throw new InvalidDataException($"Two Topology Outputs are named '{name}'.");
            GraphNodeSnapshot? Upstream(GraphNodeSnapshot node, string port = DrawPort)
            {
                var wires = graph.Connections.Where(edge => edge.TargetNodeId == node.Id && edge.TargetPortId == port).ToArray();
                return wires.Length == 1 && nodes.TryGetValue(wires[0].SourceNodeId, out var found) ? found : null;
            }
            // Output <- [Filter / Merge]* <- [rule] <- Source; a Merge gives one branch per input.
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
                    return Branches(Upstream(node), depth + 1)
                        .Select(route => route with { FilterLength = route.FilterLength > 0 ? Math.Min(route.FilterLength, length) : length }).ToArray();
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
    /// For compilation: every Ribbon Draw that names a topology gets the internal
    /// wire from the producer with that Source name in its own graph, and loses
    /// the name. Source names stay on producers (they do not reach the runtime).
    /// </summary>
    public static GraphSnapshot Lower(GraphSnapshot root)
    {
        root = HoistParticleTopologies(HoistParticleRibbons(root));
        var topologies = Resolve(root);
        if (topologies.Count == 0)
            return LowerScope(root, topologies, LiberaFx.Services.Compilation.WorldFieldTable.Empty, LiberaFx.Services.Compilation.PointSetTable.Empty);
        return LowerScope(root, topologies, LiberaFx.Services.Compilation.WorldFieldTable.Extract(root),
            LiberaFx.Services.Compilation.PointSetTable.Extract(root));
    }

    private static GraphSnapshot LowerScope(GraphSnapshot scope, IReadOnlyDictionary<string, IReadOnlyList<Route>> topologies,
        LiberaFx.Services.Compilation.WorldFieldTable fields, LiberaFx.Services.Compilation.PointSetTable pointSets)
    {
        var nodes = scope.Nodes.Select(node => node.ChildGraph is { } child && !GraphLayers.IsLayer(node.Kind)
            ? node with { ChildGraph = LowerScope(child, topologies, fields, pointSets) } : node).ToList();
        var added = new List<GraphConnectionSnapshot>();
        foreach (var draw in nodes.Where(node => node.Kind == DrawKind).ToArray())
        {
            var name = Text(draw, DrawParameter);
            var wired = scope.Connections.Any(edge => edge.TargetNodeId == draw.Id && edge.TargetPortId == DrawPort);
            if (name.Length == 0) continue; // a draw wired to a Ribbon Point List / Point History compiles as it is
            if (wired) throw new InvalidDataException($"Ribbon Draw '{draw.Name}' both names topology '{name}' and has a wired point source: use one of them.");
            if (!topologies.TryGetValue(name, out var routes))
                throw new InvalidDataException($"Ribbon Draw '{draw.Name}' draws topology '{name}', which is not in this effect's World Topology graph.");
            var index = nodes.IndexOf(draw);
            // A Merge draws each branch with its own copy of the draw (same settings and inputs).
            for (var branch = 0; branch < routes.Count; branch++)
            {
                var copy = branch == 0 ? draw : draw with { Id = BranchId(draw.Id, branch) };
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

    private static Guid BranchId(Guid draw, int branch)
    {
        var bytes = System.Security.Cryptography.MD5.HashData(System.Text.Encoding.UTF8.GetBytes($"topology-branch:{draw:N}:{branch}"));
        return new Guid(bytes);
    }

    // One branch of a named topology on one Ribbon Draw: the lowered draw (and a wire for point lists).
    private static GraphNodeSnapshot LowerBranch(IReadOnlyList<GraphNodeSnapshot> nodes, GraphNodeSnapshot draw, string name, Route route,
        LiberaFx.Services.Compilation.WorldFieldTable fields, LiberaFx.Services.Compilation.PointSetTable pointSets,
        List<GraphConnectionSnapshot> added)
    {
        var sourceName = route.SourceName;
        var producers = nodes.Where(node => (IsProducer(node.Kind) || IsParticleProducer(node.Kind) || IsGpuParticleProducer(node.Kind)) &&
            Text(node, ProducerParameter) == sourceName).ToArray();
        var fieldIndex = fields.Find(sourceName);
        var pointSetIndex = pointSets.IndexOf(sourceName);
        var rest = draw.Parameters!.Where(parameter => parameter.Id is not (DrawParameter or ParticleParameter)).ToList();
        ParticleRoute Filtered(ParticleRoute particle) => particle with { FilterLength = route.FilterLength };
        if (producers.Length == 0 && fieldIndex >= 0 && pointSetIndex >= 0)
            throw new InvalidDataException($"Topology '{name}' uses Source '{sourceName}', which names both a Field and a Point Set. Rename one of them.");
        if (producers.Length == 0 && pointSetIndex >= 0)
        {
            // #103: the Point Set topology — the set's points as of the last step, in the set's own space.
            if (route.Rule is not { } setRule)
                throw new InvalidDataException($"Topology '{name}' uses Point Set '{sourceName}': put a Chain, Spatial (or another topology rule) between its Source and Output.");
            var set = pointSets.Sets[pointSetIndex];
            var points = LIBERA_TOPOLOGY_MAX;
            if (set.ParticleSystem is { } systemName)
            {
                var system = nodes.FirstOrDefault(node => IsParticleProducer(node.Kind) && node.Name == systemName);
                if (system is not null) points = (int)Math.Clamp(Number(system, "capacity", 1024), 1, LIBERA_TOPOLOGY_MAX);
            }
            var setRoute = Rule(setRule, name, points) with { PointSet = pointSetIndex };
            rest.Add(new NodeParameterSnapshot(ParticleParameter, "string", JsonSerializer.SerializeToElement(Filtered(setRoute).Encode())));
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
                throw new InvalidDataException($"Topology '{name}' uses Field '{sourceName}': Ribbon Draw '{draw.Name}' needs a CPU particle system next to it (Fields run with the CPU particles).");
            if (field.MaxSources > LIBERA_TOPOLOGY_MAX)
                throw new InvalidDataException($"Topology '{name}': Field '{sourceName}' may hold up to {field.MaxSources} particles; a topology supports up to {LIBERA_TOPOLOGY_MAX}.");
            var fieldRoute = Rule(fieldRule, name, (int)field.MaxSources) with { Field = fieldIndex };
            if (fieldRoute.Rule == "radial")
                fieldRoute = fieldRoute with
                {
                    CenterX = fieldRoute.CenterX + field.Offset.X, CenterY = fieldRoute.CenterY + field.Offset.Y,
                    CenterZ = fieldRoute.CenterZ + field.Offset.Z
                };
            rest.Add(new NodeParameterSnapshot(ParticleParameter, "string", JsonSerializer.SerializeToElement(Filtered(fieldRoute).Encode())));
            return draw with { Parameters = rest };
        }
        if (producers.Length != 1)
            throw new InvalidDataException(producers.Length == 0
                ? $"Topology '{name}' uses Source '{sourceName}', but no Ribbon Point List, Point History, CPU / GPU particle system next to Ribbon Draw '{draw.Name}', Field or Point Set has that Source name."
                : $"More than one point source is named '{sourceName}'.");
        var producer = producers[0];
        if (IsGpuParticleProducer(producer.Kind))
        {
            // W6-2: the GPU program builds the strips from its particle buffer and draws them.
            if (route.Rule is not { } gpuRule)
                throw new InvalidDataException($"Topology '{name}' uses the GPU particles of '{sourceName}': put a Trail, Chain or Radial (or another topology rule) between its Source and Output.");
            rest.Add(new NodeParameterSnapshot(ParticleParameter, "string",
                JsonSerializer.SerializeToElement(Filtered(GpuParticle(producer, gpuRule, name)).Encode())));
        }
        else if (IsParticleProducer(producer.Kind))
        {
            // W3-2: particles are not wired; the draw carries the system and the rule for the engine.
            if (route.Rule is not { } rule)
                throw new InvalidDataException($"Topology '{name}' uses the particles of '{sourceName}': put a Trail, Chain or Radial (or another topology rule) between its Source and Output.");
            rest.Add(new NodeParameterSnapshot(ParticleParameter, "string",
                JsonSerializer.SerializeToElement(Filtered(Particle(producer, rule, name)).Encode())));
        }
        else
        {
            if (route.Rule is { } rule)
                throw new InvalidDataException($"Topology '{name}' has a {rule.Name}, but Ribbon Point List and Point History are already lines; connect their Source straight to the Output.");
            if (route.FilterLength > 0)
                throw new InvalidDataException($"Topology '{name}': a Filter needs particles or a Field; Ribbon Point List and Point History are drawn as they are.");
            added.Add(new GraphConnectionSnapshot(producer.Id, draw.Id, DrawPort));
        }
        // The lowered draw is exactly the legacy wired draw, so lowering again (a nested compile) changes nothing.
        return draw with { Parameters = rest.Count == 0 ? null : rest };
    }

    /// <summary>
    /// #103 Topology Points: the rule a Point Set built from topology <paramref name="topology"/> runs in Core, with the
    /// same Source lookup as a Ribbon Draw at the root (CPU particles, a remembering Field or another Point Set).
    /// </summary>
    public static ParticleRoute PointSetRoute(GraphSnapshot root, string topology, string pointSet,
        LiberaFx.Services.Compilation.PointSetTable pointSets)
    {
        root = HoistParticleTopologies(HoistParticleRibbons(root));
        if (!Resolve(root).TryGetValue(topology, out var routes))
            throw new InvalidDataException($"Point Set '{pointSet}' uses topology '{topology}', which is not in this effect's Topology graph.");
        if (routes.Count != 1)
            throw new InvalidDataException($"Point Set '{pointSet}': topology '{topology}' merges {routes.Count} branches. Topology Points take one branch.");
        var fields = GraphLayers.Find(root, GraphLayer.Field) is null
            ? LiberaFx.Services.Compilation.WorldFieldTable.Empty : LiberaFx.Services.Compilation.WorldFieldTable.Extract(root);
        var definition = GraphNodeDefinition.Find(DrawKind)!;
        var draw = new GraphNodeSnapshot(Guid.Empty, DrawKind, pointSet, 0, 0, definition.PortType, definition.PortCategory, Parameters: []);
        var lowered = LowerBranch(root.Nodes.ToList(), draw, topology, routes[0], fields, pointSets, []);
        var route = ParticleRoute.Decode(lowered)
            ?? throw new InvalidDataException($"Point Set '{pointSet}': topology '{topology}' draws a Ribbon Point List or Point History. Topology Points need particles, a Field or a Point Set as the Source.");
        if (route.Gpu) throw new InvalidDataException($"Point Set '{pointSet}': topology '{topology}' is built by GPU particles. Topology Points read CPU particles, a Field or a Point Set.");
        if (route.PointSet >= 0 && pointSets.Sets[route.PointSet].Name == pointSet)
            throw new InvalidDataException($"Point Set '{pointSet}' is built from its own topology.");
        return route;
    }

    /// <summary>GPU neighbour rules search every particle slot: their systems hold at most this many particles.</summary>
    public const int GpuNeighbourMaxCapacity = 8192;
    /// <summary>Shortest Path relaxation passes per simulation step on the GPU.</summary>
    public const int GpuShortestPathPasses = 32;

    private const int LIBERA_TOPOLOGY_MAX = 65536;

    private static ParticleRoute Particle(GraphNodeSnapshot system, GraphNodeSnapshot rule, string name)
    {
        var capacity = Number(system, "capacity", 1024);
        if (capacity is < 1 or > LIBERA_TOPOLOGY_MAX || capacity != Math.Floor(capacity))
            throw new InvalidDataException($"Topology '{name}': a ribbon of particles supports systems with a capacity of 1 to 65536.");
        return Rule(rule, name, (int)capacity) with { System = system.Id };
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
                GpuProgram = LiberaFx.Services.Compilation.CustomTopologyCompilation.CompileGpu(rule, state.Program.Attributes)
            };
        }
        var route = Rule(rule, name, capacity) with { System = system.Id, Gpu = true };
        if (route.Rule is "spatial" or "shortestPath" or "propagation" && capacity > GpuNeighbourMaxCapacity)
            throw new InvalidDataException($"Topology '{name}': {rule.Name} of GPU particles supports systems with a capacity of up to {GpuNeighbourMaxCapacity} ({capacity}).");
        if (route.Rule == "trail" && (long)capacity * route.TrailPoints > GpuTopologyMaxTrailPoints)
            throw new InvalidDataException($"Topology '{name}': capacity × Trail points must be at most {GpuTopologyMaxTrailPoints} on the GPU ({capacity} × {route.TrailPoints}).");
        return route;
    }

    // The rule's settings for up to `capacity` points (System and Field are set by the caller).
    private static ParticleRoute Rule(GraphNodeSnapshot rule, string name, int capacity)
    {
        var trailRule = rule.Kind == TrailKind;
        var tailWidth = Number(rule, "tailWidth", trailRule ? 0 : 1);
        var tailAlpha = Number(rule, "tailAlpha", trailRule ? 0 : 1);
        var smoothing = Number(rule, "smoothing", 1);
        if (!double.IsFinite(tailWidth) || tailWidth is < 0 or > 1e6 || !double.IsFinite(tailAlpha) || tailAlpha is < 0 or > 1 ||
            smoothing is < 1 or > 16 || smoothing != Math.Floor(smoothing))
            throw new InvalidDataException($"The {rule.Name} of topology '{name}' needs a tail width of 0 or more, a tail opacity of 0 to 1 and smoothing 1 to 16.");
        if (trailRule)
        {
            var points = Number(rule, "points", 32);
            var age = Number(rule, "maxAge", 0.5);
            var spacing = Number(rule, "minDistance", 0);
            if (points is < 2 or > 4096 || points != Math.Floor(points) || !double.IsFinite(age) || age <= 0 || age > 1e6 ||
                !double.IsFinite(spacing) || spacing is < 0 or > 1e6)
                throw new InvalidDataException($"The Trail of topology '{name}' needs 2 to 4096 points, a positive length and a point spacing of 0 or more.");
            return new ParticleRoute(Guid.Empty, "trail", (int)points, age, 0, capacity, tailWidth, tailAlpha, spacing, (int)smoothing);
        }
        if (rule.Kind == RadialKind)
        {
            var center = Vector(rule, "center");
            if (center.Any(value => !double.IsFinite(value) || Math.Abs(value) > float.MaxValue))
                throw new InvalidDataException($"The Radial of topology '{name}' needs a finite center.");
            return new ParticleRoute(Guid.Empty, "radial", 0, 0, 0, capacity, tailWidth, tailAlpha, 0, (int)smoothing,
                CenterX: center[0], CenterY: center[1], CenterZ: center[2]);
        }
        if (rule.Kind == CustomKind)
            return new ParticleRoute(Guid.Empty, "custom", 0, 0, 0, capacity, 1, 1, 0, 1)
            {
                Program = Convert.ToBase64String(LiberaFx.Services.Compilation.CustomTopologyCompilation.Compile(rule))
            };
        if (rule.Kind == SequentialKind)
            return new ParticleRoute(Guid.Empty, "sequential", 0, 0, 0, capacity, tailWidth, tailAlpha, 0, (int)smoothing);
        if (rule.Kind == SpatialKind || rule.Kind == ShortestPathKind || rule.Kind == PropagationKind)
        {
            var radius = Number(rule, "radius", 100);
            var neighbours = Number(rule, "maxNeighbors", 4);
            if (!double.IsFinite(radius) || radius <= 0 || radius > 1e15 || neighbours is < 1 or > 64 || neighbours != Math.Floor(neighbours))
                throw new InvalidDataException($"The {rule.Name} of topology '{name}' needs a positive radius and 1 to 64 neighbours.");
            var neighbourRoute = new ParticleRoute(Guid.Empty, rule.Kind == SpatialKind ? "spatial" : rule.Kind == ShortestPathKind ? "shortestPath" : "propagation",
                0, 0, 0, capacity, tailWidth, tailAlpha, 0, (int)smoothing) { Radius = radius, MaxNeighbors = (int)neighbours };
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
        return new ParticleRoute(Guid.Empty, "chain", 0, 0, segment, capacity, tailWidth, tailAlpha, 0, (int)smoothing);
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

    /// <summary>
    /// Opens older projects: each wired producer → Ribbon Draw becomes a Source
    /// name, a Source + Topology Output in the World Topology graph and a ◆ name on
    /// the draw. Group-asset contents keep their wires (they still compile).
    /// </summary>
    /// <summary>
    /// Opening a document: an early CPU particle's Trail / Chain draft becomes a named topology.
    /// A Ribbon Point List / Point History wired to a Ribbon Draw stays wired: that is a first-class
    /// way to draw a line that particles do not make (a rope, a beam).
    /// </summary>
    public static GraphSnapshot Migrate(GraphSnapshot root) => MigrateParticleDrafts(root);

    // ---- W3-2: the experimental per-system CPU ribbon (topology draft + bound sprite renderer) ----

    public const string MigratedRibbonTexture = "/Engine/EngineResources/WhiteSquareTexture.WhiteSquareTexture";

    private sealed record DraftRoute(string Name, GraphNodeSnapshot Rule);

    /// <summary>
    /// A CPU particle system's Trail / Chain draft becomes a Source name, Source → Trail/Chain →
    /// Output in the World Topology graph and a Ribbon Draw ◆ next to the system; its bound ribbon
    /// renderer is removed. Other draft modes (Spatial, ShortestPath, diagnostics) are dropped.
    /// </summary>
    public static GraphSnapshot MigrateParticleDrafts(GraphSnapshot root)
    {
        if (!HasCpuDraft(root)) return root;
        var used = new HashSet<string>(Names(root), StringComparer.Ordinal);
        foreach (var name in AllProducerNames(root)) used.Add(name);
        var routes = new List<DraftRoute>();
        var topologyNames = new HashSet<string>(Names(root), StringComparer.Ordinal);
        var migrated = MigrateDraftScope(root, routes, used, topologyNames);
        if (routes.Count == 0) return migrated;
        if (GraphLayers.Find(migrated, GraphLayer.Topology) is not { } container)
        {
            var layer = GraphNodeDefinition.Find(GraphLayers.TopologyKind)!;
            container = new GraphNodeSnapshot(StableId("topology-layer"), layer.Kind, layer.Name, 0, 0, layer.PortType, layer.PortCategory,
                ChildGraph: new GraphSnapshot([], []));
            migrated = migrated with { Nodes = [.. migrated.Nodes, container] };
        }
        var graph = container.ChildGraph ?? new GraphSnapshot([], []);
        var nodes = graph.Nodes.ToList();
        var connections = graph.Connections.ToList();
        var row = nodes.Count / 2;
        foreach (var route in routes)
        {
            var source = Create(SourceKind, StableId("draft-source:" + route.Name), 0, row * 160, (SourceParameter, route.Name));
            var rule = route.Rule with { X = 260, Y = row * 160 };
            var output = Create(OutputKind, StableId("draft-output:" + route.Name), 520, row * 160, (OutputParameter, route.Name));
            nodes.AddRange([source, rule, output]);
            connections.Add(new GraphConnectionSnapshot(source.Id, rule.Id, DrawPort));
            connections.Add(new GraphConnectionSnapshot(rule.Id, output.Id, DrawPort));
            row++;
        }
        var updated = container with { ChildGraph = graph with { Nodes = nodes, Connections = connections } };
        return migrated with { Nodes = migrated.Nodes.Select(node => node.Id == container.Id ? updated : node).ToArray() };
    }

    public static bool HasCpuDraft(GraphSnapshot scope) => scope.Nodes.Any(node =>
        CpuParticleSchema.IsContainer(node.Kind) && node.Parameters?.Any(parameter =>
            parameter.Id is ParticleTopology.ParameterId or ParticleTopologyGraph.ParameterId &&
            parameter.Value.ValueKind is not (JsonValueKind.Null or JsonValueKind.Undefined)) == true ||
        DraftScope(node) && node.ChildGraph is { } child && HasCpuDraft(child));

    // Drafts migrate in the document and its Spawnable Groups; group assets keep their own contents.
    private static bool DraftScope(GraphNodeSnapshot node) =>
        node.GroupAsset is null && !GraphLayers.IsLayer(node.Kind) && !CpuParticleSchema.IsContainer(node.Kind);

    private static GraphSnapshot MigrateDraftScope(GraphSnapshot scope, List<DraftRoute> routes, HashSet<string> used,
        HashSet<string> topologyNames)
    {
        var nodes = scope.Nodes.Select(node => DraftScope(node) && node.ChildGraph is { } child
            ? node with { ChildGraph = MigrateDraftScope(child, routes, used, topologyNames) } : node).ToList();
        var connections = scope.Connections.ToList();
        foreach (var system in nodes.Where(node => CpuParticleSchema.IsContainer(node.Kind)).ToArray())
        {
            ParticleTopologySettings? draft;
            try { draft = ParticleTopology.Read(system.Parameters); }
            catch (InvalidDataException) { draft = null; }
            var rest = (system.Parameters ?? []).Where(parameter => parameter.Id is not (ParticleTopology.ParameterId or ParticleTopologyGraph.ParameterId)).ToList();
            var child = system.ChildGraph;
            if (draft is { Topology: ParticleTopologyMode.Trail or ParticleTopologyMode.Chain } && child is not null)
            {
                var name = Text(system, ProducerParameter);
                if (name.Length == 0)
                {
                    var stem = string.IsNullOrWhiteSpace(system.Name) ? "Particles" : system.Name.Trim();
                    name = stem;
                    for (var index = 2; used.Contains(name); index++) name = $"{stem} {index}";
                    used.Add(name);
                    rest = [.. rest.Where(parameter => parameter.Id != ProducerParameter),
                        new NodeParameterSnapshot(ProducerParameter, "string", JsonSerializer.SerializeToElement(name))];
                }
                // The renderer bound to the draft drew the ribbon; Ribbon Draw replaces it.
                var bound = child.Nodes.Where(node => CpuParticleSchema.IsRenderer(node.Kind) && draft.TopologyId != Guid.Empty &&
                    ParticleTopology.ReadRendererTopologyId(node.Parameters) == draft.TopologyId).Select(node => node.Id).ToHashSet();
                if (draft.RibbonRendererId is { } rendererId) bound.Add(rendererId);
                child = child with
                {
                    Nodes = child.Nodes.Where(node => !bound.Contains(node.Id)).ToArray(),
                    Connections = child.Connections.Where(edge => !bound.Contains(edge.SourceNodeId) && !bound.Contains(edge.TargetNodeId)).ToArray()
                };
                var topologyName = name;
                for (var index = 2; !topologyNames.Add(topologyName); index++) topologyName = $"{name} {index}";
                routes.Add(new DraftRoute(topologyName, DraftRule(draft, topologyName)));
                nodes.Add(DraftDraw(draft, topologyName, system));
            }
            // Renderers keep no topology binding.
            child = child is null ? null : child with { Nodes = child.Nodes.Select(node =>
                node.Parameters?.Any(parameter => parameter.Id == ParticleTopology.RendererTopologyParameterId) == true
                    ? node with { Parameters = node.Parameters.Where(parameter => parameter.Id != ParticleTopology.RendererTopologyParameterId).ToArray() }
                    : node).ToArray() };
            nodes[nodes.FindIndex(node => node.Id == system.Id)] = system with { Parameters = rest.Count == 0 ? null : rest, ChildGraph = child };
        }
        return scope with { Nodes = nodes, Connections = connections };
    }

    private static GraphNodeSnapshot DraftRule(ParticleTopologySettings draft, string name)
    {
        var subdivisions = draft.CurveSettings is { Enabled: true } curve ? Math.Clamp(curve.Subdivisions, 1, 16) : 1;
        var (headWidth, tailWidth) = draft.WidthCurve is { Keys.Count: > 0 } widths
            ? (FCurve.Evaluate(widths, 0), FCurve.Evaluate(widths, 1)) : (1d, 1d);
        var taper = headWidth > 0 ? Math.Clamp(tailWidth / headWidth, 0, 1e6) : 1;
        if (draft.Topology == ParticleTopologyMode.Trail)
        {
            var trail = draft.TrailSettings ?? CpuRibbonTrailSettings.Default;
            return Create(TrailKind, StableId("draft-rule:" + name), 0, 0,
                ("points", "int", Math.Clamp(trail.MaxPoints, 2, 4096)), ("maxAge", "float", 1.0),
                ("tailWidth", "float", taper), ("tailAlpha", "float", 1.0), ("minDistance", "float", trail.MinDistance),
                ("smoothing", "int", subdivisions));
        }
        return Create(ChainKind, StableId("draft-rule:" + name), 0, 0,
            ("maxSegment", "float", 0.0), ("tailWidth", "float", taper), ("tailAlpha", "float", 1.0), ("smoothing", "int", subdivisions));
    }

    private static GraphNodeSnapshot DraftDraw(ParticleTopologySettings draft, string name, GraphNodeSnapshot system)
    {
        // #89: the draft's UV settings map onto Ribbon Draw's uvMode (same numbering) and its 3-Slice values.
        var uv = draft.UvSettings ?? ParticleRibbonUvSettings.Default;
        var ratio = uv.Mode == ParticleRibbonUvMode.ThreeSliceRatio;
        var uvModeType = GraphNodeDefinition.Find(DrawKind)?.Parameters.FirstOrDefault(item => item.Id == "uvMode")?.Type
            ?? throw new InvalidDataException("Ribbon Draw has no uvMode parameter.");
        var headRatio = ratio ? Math.Clamp(uv.HeadLength, 0, 1) : 0.25;
        var tailRatio = ratio ? Math.Clamp(uv.TailLength, 0, 1 - headRatio) : 0.25;
        return Create(DrawKind, StableId("draft-draw:" + name), system.X + 320, system.Y,
            (DrawParameter, "string", name), ("assetPath", "string", MigratedRibbonTexture),
            ("width", "float", Math.Max(0, draft.Width)), ("crossRibbon", "bool", draft.Ribbon == ParticleRibbonMode.Cross),
            ("uvMode", uvModeType, (int)uv.Mode), ("repeatLength", "float", uv.TileLength),
            ("headLength", "float", ratio ? 1.0 : uv.HeadLength), ("tailLength", "float", ratio ? 1.0 : uv.TailLength),
            ("headRatio", "float", headRatio), ("tailRatio", "float", tailRatio),
            ("headU", "float", uv.HeadUvEnd), ("tailU", "float", 1 - uv.TailUvStart));
    }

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
