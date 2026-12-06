using System.Text.Json;

namespace LiberaFx.Models.Graph;

/// <summary>
/// Root Topology graph (world-layers.md §6, W3). Point producers stay in the
/// Effect graph and carry a Source name (Ribbon Point List / Point History);
/// the Topology graph picks them with Source nodes and names the result with a
/// Topology Output; Ribbon Draw in the Effect graph draws a ◆ topology by name.
///
/// Compilation lowers the name back to the internal producer → Ribbon Draw
/// "points" wire, so packages and engines are unchanged. Projects saved with
/// that wire are migrated when they are opened.
/// </summary>
public static class TopologyLayer
{
    public static readonly GraphNodeKind SourceKind = new("TopologySource");
    public static readonly GraphNodeKind OutputKind = new("TopologyOutput");
    public static readonly GraphNodeKind DrawKind = new("RibbonDraw");
    public const string DrawParameter = "topology";
    public const string SourceParameter = "source";
    public const string OutputParameter = "name";
    public const string ProducerParameter = "sourceName";
    public const string DrawPort = "points";
    public const int ProjectFormatVersion = 31;

    public static bool IsProducer(GraphNodeKind kind) => kind.Value is "RibbonPointList" or "RibbonPointHistory";

    public static string Text(GraphNodeSnapshot node, string id) =>
        node.Parameters?.FirstOrDefault(parameter => parameter.Id == id)?.Value is { ValueKind: JsonValueKind.String } value
            ? value.GetString()?.Trim() ?? "" : "";

    /// <summary>Topology names of this document, in order.</summary>
    public static IReadOnlyList<string> Names(GraphSnapshot root) =>
        (GraphLayers.Find(root, GraphLayer.Topology)?.ChildGraph?.Nodes ?? [])
            .Where(node => node.Kind == OutputKind).Select(node => Text(node, OutputParameter))
            .Where(name => name.Length > 0).Distinct(StringComparer.Ordinal).OrderBy(name => name, StringComparer.Ordinal).ToArray();

    /// <summary>Files that use named topologies need project format 31.</summary>
    public static bool Contains(GraphSnapshot graph) => graph.Nodes.Any(node =>
        node.Kind == SourceKind || node.Kind == OutputKind ||
        (node.Kind == DrawKind || IsProducer(node.Kind)) && (Text(node, DrawParameter).Length > 0 || Text(node, ProducerParameter).Length > 0) ||
        node.ChildGraph is { } child && Contains(child));

    /// <summary>Topology name → Source name, validated (unique names, one Source per Output).</summary>
    public static IReadOnlyDictionary<string, string> Resolve(GraphSnapshot root)
    {
        var result = new Dictionary<string, string>(StringComparer.Ordinal);
        if (GraphLayers.Find(root, GraphLayer.Topology)?.ChildGraph is not { } graph) return result;
        var nodes = graph.Nodes.ToDictionary(node => node.Id);
        foreach (var output in graph.Nodes.Where(node => node.Kind == OutputKind))
        {
            var name = Text(output, OutputParameter);
            if (name.Length == 0) throw new InvalidDataException("A Topology Output needs a name.");
            if (result.ContainsKey(name)) throw new InvalidDataException($"Two Topology Outputs are named '{name}'.");
            var wires = graph.Connections.Where(edge => edge.TargetNodeId == output.Id && edge.TargetPortId == DrawPort).ToArray();
            if (wires.Length != 1 || !nodes.TryGetValue(wires[0].SourceNodeId, out var source) || source.Kind != SourceKind)
                throw new InvalidDataException($"Topology '{name}' needs one connected Source.");
            var sourceName = Text(source, SourceParameter);
            if (sourceName.Length == 0) throw new InvalidDataException($"The Source of topology '{name}' needs a Source name.");
            result[name] = sourceName;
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
        var topologies = Resolve(root);
        return LowerScope(root, topologies);
    }

    private static GraphSnapshot LowerScope(GraphSnapshot scope, IReadOnlyDictionary<string, string> topologies)
    {
        var nodes = scope.Nodes.Select(node => node.ChildGraph is { } child && !GraphLayers.IsLayer(node.Kind)
            ? node with { ChildGraph = LowerScope(child, topologies) } : node).ToArray();
        var added = new List<GraphConnectionSnapshot>();
        foreach (var draw in nodes.Where(node => node.Kind == DrawKind).ToArray())
        {
            var name = Text(draw, DrawParameter);
            var wired = scope.Connections.Any(edge => edge.TargetNodeId == draw.Id && edge.TargetPortId == DrawPort);
            if (name.Length == 0) continue; // a legacy wired draw (e.g. inside an unmigrated group asset) compiles as before
            if (wired) throw new InvalidDataException($"Ribbon Draw '{draw.Name}' both names topology '{name}' and has a wired point source.");
            if (!topologies.TryGetValue(name, out var sourceName))
                throw new InvalidDataException($"Ribbon Draw '{draw.Name}' draws topology '{name}', which is not in this effect's Topology graph.");
            var producers = nodes.Where(node => IsProducer(node.Kind) && Text(node, ProducerParameter) == sourceName).ToArray();
            if (producers.Length != 1)
                throw new InvalidDataException(producers.Length == 0
                    ? $"Topology '{name}' uses Source '{sourceName}', but no Ribbon Point List or Point History next to Ribbon Draw '{draw.Name}' has that Source name."
                    : $"More than one point source is named '{sourceName}'.");
            added.Add(new GraphConnectionSnapshot(producers[0].Id, draw.Id, DrawPort));
            // The lowered draw is exactly the legacy wired draw, so lowering again (a nested compile) changes nothing.
            var index = Array.IndexOf(nodes, draw);
            var rest = draw.Parameters!.Where(parameter => parameter.Id != DrawParameter).ToArray();
            nodes[index] = draw with { Parameters = rest.Length == 0 ? null : rest };
        }
        return added.Count == 0 && nodes.SequenceEqual(scope.Nodes) ? scope
            : scope with { Nodes = nodes, Connections = [.. scope.Connections, .. added] };
    }

    /// <summary>
    /// Opens older projects: each wired producer → Ribbon Draw becomes a Source
    /// name, a Source + Topology Output in the Topology graph and a ◆ name on
    /// the draw. Group-asset contents keep their wires (they still compile).
    /// </summary>
    public static GraphSnapshot Migrate(GraphSnapshot root)
    {
        if (!HasWiredDraw(root)) return root;
        var names = new Dictionary<Guid, string>(); // producer id → topology/source name
        var used = new HashSet<string>(Names(root), StringComparer.Ordinal);
        foreach (var name in AllProducerNames(root)) used.Add(name);
        var migrated = MigrateScope(root, names, used);
        if (names.Count == 0) return root;
        // Deterministic ids: the document and every migrated history state must agree.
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
        var row = 0;
        var existing = Names(root);
        foreach (var name in names.Values.Distinct(StringComparer.Ordinal).Except(existing, StringComparer.Ordinal).Order(StringComparer.Ordinal))
        {
            var source = Create(SourceKind, StableId("topology-source:" + name), 0, row * 140, (SourceParameter, name));
            var output = Create(OutputKind, StableId("topology-output:" + name), 320, row * 140, (OutputParameter, name));
            nodes.Add(source);
            nodes.Add(output);
            connections.Add(new GraphConnectionSnapshot(source.Id, output.Id, DrawPort));
            row++;
        }
        var updated = container with { ChildGraph = graph with { Nodes = nodes, Connections = connections } };
        return migrated with { Nodes = migrated.Nodes.Select(node => node.Id == container.Id ? updated : node).ToArray() };
    }

    private static bool HasWiredDraw(GraphSnapshot scope) =>
        scope.Connections.Any(edge => edge.TargetPortId == DrawPort && scope.Nodes.Any(node => node.Id == edge.TargetNodeId && node.Kind == DrawKind)) ||
        scope.Nodes.Any(node => Migratable(node) && node.ChildGraph is { } child && HasWiredDraw(child));

    // Plain subgraphs of the document migrate; group instances keep their own contents.
    private static bool Migratable(GraphNodeSnapshot node) => node.GroupAsset is null && node.Kind != GraphNodeKind.SpawnableGroup && !GraphLayers.IsLayer(node.Kind);

    private static IEnumerable<string> AllProducerNames(GraphSnapshot scope) =>
        scope.Nodes.Where(node => IsProducer(node.Kind)).Select(node => Text(node, ProducerParameter)).Where(name => name.Length > 0)
            .Concat(scope.Nodes.Where(node => node.ChildGraph is not null).SelectMany(node => AllProducerNames(node.ChildGraph!)));

    private static GraphSnapshot MigrateScope(GraphSnapshot scope, Dictionary<Guid, string> names, HashSet<string> used)
    {
        var nodes = scope.Nodes.Select(node => Migratable(node) && node.ChildGraph is { } child
            ? node with { ChildGraph = MigrateScope(child, names, used) } : node).ToList();
        var byId = nodes.ToDictionary(node => node.Id);
        var removed = new HashSet<GraphConnectionSnapshot>();
        foreach (var edge in scope.Connections)
        {
            if (edge.TargetPortId != DrawPort || !byId.TryGetValue(edge.TargetNodeId, out var draw) || draw.Kind != DrawKind ||
                !byId.TryGetValue(edge.SourceNodeId, out var producer) || !IsProducer(producer.Kind) || Text(draw, DrawParameter).Length > 0)
                continue;
            if (!names.TryGetValue(producer.Id, out var name))
            {
                name = Text(producer, ProducerParameter);
                if (name.Length == 0)
                {
                    var stem = string.IsNullOrWhiteSpace(producer.Name) ? "Ribbon" : producer.Name.Trim();
                    name = stem;
                    for (var index = 2; used.Contains(name); index++) name = $"{stem} {index}";
                    used.Add(name);
                    byId[producer.Id] = producer = producer with { Parameters = With(producer.Parameters, ProducerParameter, name) };
                }
                names[producer.Id] = name;
            }
            byId[draw.Id] = draw with { Parameters = With(draw.Parameters, DrawParameter, name) };
            removed.Add(edge);
        }
        if (removed.Count == 0 && nodes.SequenceEqual(scope.Nodes)) return scope;
        return scope with
        {
            Nodes = nodes.Select(node => byId[node.Id]).ToArray(),
            Connections = scope.Connections.Where(edge => !removed.Contains(edge)).ToArray()
        };
    }

    private static IReadOnlyList<NodeParameterSnapshot> With(IReadOnlyList<NodeParameterSnapshot>? parameters, string id, string value) =>
        [.. (parameters ?? []).Where(parameter => parameter.Id != id), new NodeParameterSnapshot(id, "string", JsonSerializer.SerializeToElement(value))];

    private static Guid StableId(string key) => new(System.Security.Cryptography.MD5.HashData(System.Text.Encoding.UTF8.GetBytes("liberafx-w3:" + key)));

    private static GraphNodeSnapshot Create(GraphNodeKind kind, Guid id, double x, double y, (string Id, string Value) parameter)
    {
        var definition = GraphNodeDefinition.Find(kind) ?? throw new InvalidDataException($"Node definition '{kind.Value}' is missing.");
        return new GraphNodeSnapshot(id, definition.Kind, definition.Name, x, y, definition.PortType, definition.PortCategory,
            Parameters: [new NodeParameterSnapshot(parameter.Id, "string", JsonSerializer.SerializeToElement(parameter.Value))]);
    }
}
