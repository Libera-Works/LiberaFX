using System.Security.Cryptography;
using System.Text;
using LiberaFx.Conversion;
using LiberaFx.Converter.Gpu;

namespace LiberaFx.Models.Graph;

/// <summary>
/// #117: a node whose definition is missing (a custom node that is not installed, a removed type) is kept as an
/// "unknown node" instead of refusing the project. Its kind, name, parameters (JSON as saved), wiring and child graph
/// stay untouched, so saving loses nothing. Its ports are rebuilt from the wiring, typed from the known node on the other
/// end. It can be inspected and replaced, but an effect that still contains one cannot be compiled.
/// </summary>
public static class UnknownNodes
{
    public const string Namespace = "Unknown";

    public static bool IsUnknown(GraphNodeKind kind) => GraphNodeDefinition.Find(kind)?.Namespace == Namespace;
    public static bool IsUnknown(GraphNodeDefinition definition) => definition.Namespace == Namespace;

    /// <summary>#564: a node that could not be converted from an earlier version. It is an unknown node with the raw one inside.</summary>
    public static bool IsSealed(GraphNodeKind kind) => SealedNode.Is(kind.Value);

    /// <summary>The version and the kind of the node in a sealed card, and why it could not be converted.</summary>
    public static (int Version, string Reason, string Kind) AboutSealed(IReadOnlyList<NodeParameterSnapshot>? parameters) =>
        parameters?.FirstOrDefault(item => item.Id == SealedNode.ParameterId) is { } content && SealedNode.About(content.Value) is { } about ? about : (0, "?", "?");

    /// <summary>#395: a line of the file that could not be read. The card has its text, and saving writes it back as it was.</summary>
    public static bool IsUnreadLine(GraphNodeKind kind) => LiberaFx.Converter.Language.EffectReader.IsClosed(kind);

    /// <summary>The graph without what stands inside such lines: nobody knows what it is part of. The same graph when there is none.</summary>
    internal static GraphSnapshot WithoutUnread(GraphSnapshot graph)
    {
        GraphNodeSnapshot[]? nodes = null;
        for (var index = 0; index < graph.Nodes?.Count; index++)
        {
            var node = graph.Nodes[index];
            if (node?.ChildGraph is not { } child) continue;
            var inside = IsUnreadLine(node.Kind) ? null : WithoutUnread(child);
            if (!ReferenceEquals(inside, child)) (nodes ??= graph.Nodes.ToArray())[index] = node with { ChildGraph = inside };
        }
        return nodes is null ? graph : graph with { Nodes = nodes };
    }

    /// <summary>Whether this graph itself has a line that could not be read: nothing is added in place of what seems to be missing then.</summary>
    internal static bool HasUnread(GraphSnapshot? graph) => graph?.Nodes.Any(node => IsUnreadLine(node.Kind)) == true;

    /// <summary>The text of such a line, and why it could not be read.</summary>
    public static (string Text, string Reason) AboutUnreadLine(IReadOnlyList<NodeParameterSnapshot>? parameters)
    {
        string Word(string id) => parameters?.FirstOrDefault(item => item.Id == id)?.Value is { ValueKind: System.Text.Json.JsonValueKind.String } value ? value.GetString()! : "?";
        return (Word(LiberaFx.Converter.Language.EffectReader.ClosedText).Trim(), Word(LiberaFx.Converter.Language.EffectReader.ClosedReason));
    }

    /// <summary>What is wrong with the node pack when such a line is of a node of one; null for a line that is wrong itself.</summary>
    public static string? UnreadPack(IReadOnlyList<NodeParameterSnapshot>? parameters) =>
        parameters?.FirstOrDefault(item => item.Id == LiberaFx.Converter.Language.EffectReader.ClosedPack)?.Value is { ValueKind: System.Text.Json.JsonValueKind.String } value && value.GetString() is { } kind
            ? PackProblem(kind) ?? $"'{kind}' was not there when the effect was opened. Open the effect again." : null;

    /// <summary>What is wrong with the node pack that a missing node is of (its type is &lt;owner&gt;.nodes.&lt;area&gt;.&lt;operator&gt;); null for any other node.</summary>
    public static string? PackProblem(GraphNodeKind kind) => IsUnknown(kind) ? PackProblem(kind.Value) : null;

    internal static string? PackProblem(string name)
    {
        if (name.Split('.') is not [_, "nodes", _, _] words) return null;
        return GpuOperatorNames.TryParse($"{string.Join('.', words[..^1])}/{words[^1]}", out _, out var problem) ? null : problem;
    }

    /// <summary>The unknown nodes anywhere in a graph (depth first), for diagnostics and the replace dialog.</summary>
    public static IEnumerable<GraphNodeSnapshot> Find(GraphSnapshot graph)
    {
        foreach (var node in graph.Nodes)
        {
            if (IsUnknown(node.Kind)) yield return node;
            if (node.ChildGraph is { } child)
                foreach (var inner in Find(child)) yield return inner;
        }
    }

    private static IEnumerable<(string Name, string? Problem)> OfPacks(GraphSnapshot graph) => graph.Nodes.SelectMany(node =>
        (node.ChildGraph is { } child ? OfPacks(child) : []).Prepend((node.Name, GraphNodeDefinition.Find(node.Kind) is { NodePack: not null, Content: not null } own ? PackNodes.Unlinked(own) : null)));

    /// <summary>Throws the compile error that names every unknown node (#117: open, edit and save; only export is refused).</summary>
    public static void RequireNone(GraphSnapshot graph)
    {
        var unknown = Find(graph).ToArray();
        var closed = unknown.Where(node => IsSealed(node.Kind)).ToArray();
        if (closed.Length > 0)
            throw new InvalidDataException($"The effect contains {closed.Length} node(s) that could not be converted from an earlier version:" +
                string.Concat(closed.Take(8).Select(node => $"\n'{node.Name}' (version {AboutSealed(node.Parameters).Version}): {AboutSealed(node.Parameters).Reason}")) +
                (closed.Length > 8 ? "\n..." : "") + "\nReplace or delete these nodes before exporting.");
        var unread = unknown.Where(node => IsUnreadLine(node.Kind) && UnreadPack(node.Parameters) is null).ToArray();
        if (unread.Length > 0)
            throw new InvalidDataException($"The effect contains {unread.Length} line(s) that could not be read:" +
                string.Concat(unread.Take(8).Select(node => $"\n{AboutUnreadLine(node.Parameters).Text}\n    {AboutUnreadLine(node.Parameters).Reason}")) +
                (unread.Length > 8 ? "\n..." : "") + "\nCorrect these lines in the file, or replace or delete their cards, before exporting.");
        // #320: the same for operators inside a GPU Particle whose node pack is not installed.
        var operators = Services.Gpu.GpuParticleEditorService.MissingOperators(graph).ToArray();
        if (operators.Length > 0)
            throw new InvalidDataException((unknown.Length == 0 ? "" : $"The effect contains {unknown.Length} unknown node(s) whose definition is missing. ") +
                $"The effect contains {operators.Length} GPU node(s) whose operator is missing:" + string.Concat(operators.Take(8).Select(item =>
                    $"\nGPU Particle \"{item.Particle.Name}\", node \"{item.Node.Id}\": {GpuOperatorNames.MissingProblem(item.Node.Op)}")) +
                (operators.Length > 8 ? "\n..." : "") + "\nInstall the node pack, or replace these nodes, before exporting.");
        // #648: a node with a content is gone before a step asks whether its pack is still in use.
        var fromPacks = unknown.Select(node => (node.Name, Problem: PackProblem(node.Kind) ?? UnreadPack(node.Parameters))).Concat(OfPacks(graph)).Where(item => item.Problem is not null).ToArray();
        if (unknown.Length + fromPacks.Length == 0) return;
        if (fromPacks.Length > 0)
            throw new InvalidDataException($"The effect contains {fromPacks.Length} node(s) of a node pack that cannot be used:" +
                string.Concat(fromPacks.Take(8).Select(item => $"\n\"{item.Name}\": {item.Problem}")) + (fromPacks.Length > 8 ? "\n..." : "") +
                "\nInstall the node pack, or replace these nodes, before exporting.");
        var names = string.Join(", ", unknown.Take(8).Select(node => $"'{node.Name}' ({node.Kind.Value})"));
        throw new InvalidDataException(
            $"The effect contains {unknown.Length} unknown node(s) whose definition is missing: {names}" +
            (unknown.Length > 8 ? ", ..." : "") +
            ". Install the custom node definition, or replace these nodes, before exporting.");
    }

    /// <summary>
    /// Registers a placeholder definition for every node kind in <paramref name="graphs"/> (and the loose root
    /// <paramref name="rootNodes"/>) that no definition knows. Ports come from the wiring of every scope.
    /// </summary>
    public static void Register(IEnumerable<(Guid Id, string Kind)> rootNodes,
        IEnumerable<GraphConnectionSnapshot> rootConnections, IEnumerable<GraphSnapshot?> graphs)
    {
        var kinds = new Dictionary<Guid, string>();
        var connections = new List<GraphConnectionSnapshot>();
        var all = new HashSet<string>(StringComparer.Ordinal); // a node can have had another kind in an older state
        foreach (var (id, kind) in rootNodes)
        {
            kinds[id] = kind;
            all.Add(kind);
        }
        connections.AddRange(rootConnections);
        // States of an undo history share what did not change (#417): each object is read once.
        var seen = new HashSet<object>(ReferenceEqualityComparer.Instance);
        void Collect(GraphSnapshot graph)
        {
            foreach (var node in graph.Nodes)
            {
                if (node is null || !seen.Add(node)) continue;
                kinds.TryAdd(node.Id, node.Kind.Value); // the graph itself comes first
                all.Add(node.Kind.Value);
                if (node.ChildGraph is { } child) Collect(child);
            }
            if (seen.Add(graph.Connections)) connections.AddRange(graph.Connections.Where(edge => edge is not null));
        }
        foreach (var graph in graphs)
            if (graph is not null) Collect(graph);

        var missing = all.Where(kind => !string.IsNullOrWhiteSpace(kind) && !GraphNodeDefinition.TryFind(kind, out _))
            .ToArray();
        if (missing.Length == 0) return;
        foreach (var kind in missing)
        {
            var inputs = new Dictionary<string, string>(StringComparer.Ordinal);
            var outputs = new Dictionary<string, string>(StringComparer.Ordinal);
            string? defaultInput = null, defaultOutput = null;
            foreach (var edge in connections)
            {
                if (kinds.GetValueOrDefault(edge.TargetNodeId) == kind)
                {
                    var type = PeerType(kinds.GetValueOrDefault(edge.SourceNodeId), edge.SourcePortId, output: true);
                    if (edge.TargetPortId is null) defaultInput ??= type;
                    else inputs.TryAdd(edge.TargetPortId, type);
                }
                if (kinds.GetValueOrDefault(edge.SourceNodeId) == kind)
                {
                    var type = PeerType(kinds.GetValueOrDefault(edge.TargetNodeId), edge.TargetPortId, output: false);
                    if (edge.SourcePortId is null) defaultOutput ??= type;
                    else outputs.TryAdd(edge.SourcePortId, type);
                }
            }
            var portType = defaultOutput ?? defaultInput ?? "Float";
            var hash = SHA256.HashData(Encoding.UTF8.GetBytes("LiberaFx.unknown:" + kind));
            var definition = new GraphNodeDefinition(new GraphNodeKind(kind),
                Guid.TryParse(kind, out var typeId) ? typeId : new Guid(hash.AsSpan(0, 16)),
                Namespace, kind, portType, GraphPortCategory.Parameter, "Unknown")
            {
                TypeName = kind,
                Places = NodePlaces.All,
                InputPorts = inputs.Count == 0 && defaultInput is not null ? null :
                    inputs.Select(port => new GraphInputPortDefinition(port.Key, port.Key, port.Value, Category(port.Value))).ToArray(),
                OutputPorts = outputs.Count == 0 && defaultOutput is not null ? null :
                    outputs.Select(port => new GraphOutputPortDefinition(port.Key, port.Key, port.Value, Category(port.Value))).ToArray()
            };
            GraphNodeDefinition.RegisterUnknown(definition);
        }
    }

    /// <summary>
    /// Replaces node <paramref name="nodeId"/> of <paramref name="scope"/> with a node of <paramref name="replacement"/>,
    /// keeping its id, name, position and the parameters whose id and type the new definition shares. Wires follow ports
    /// with the same id, else the same name (case ignored); the wires that find no port are returned and removed.
    /// </summary>
    public static GraphSnapshot Replace(GraphSnapshot scope, Guid nodeId, GraphNodeDefinition replacement,
        out IReadOnlyList<GraphConnectionSnapshot> dropped)
    {
        var node = scope.Nodes.SingleOrDefault(item => item.Id == nodeId)
            ?? throw new InvalidDataException("The node is not in this graph.");
        if (IsUnknown(replacement)) throw new InvalidDataException("Replace with a node whose definition is installed.");
        if (replacement.Kind == GraphNodeKind.GraphGroup || replacement.Kind == GraphNodeKind.SpawnableGroup)
            throw new InvalidDataException("A node cannot be replaced by a group.");
        var defaults = replacement.Parameters.Select(parameter =>
            node.Parameters?.FirstOrDefault(item => item.Id == parameter.Id && item.Type == parameter.Type) is { } kept
                ? kept : new NodeParameterSnapshot(parameter.Id, parameter.Type, parameter.DefaultValue.Clone())).ToArray();
        var updated = node with
        {
            Kind = replacement.Kind, PortType = replacement.PortType, PortCategory = replacement.PortCategory,
            Parameters = defaults, ChildGraph = null, IsPolymorphic = false, GroupAsset = null, GroupOverrides = null
        };
        string? MapInput(string? port) => MapPort(port, replacement.InputPorts?.Select(item => (item.Id, item.Name)), replacement.InputPorts is null);
        string? MapOutput(string? port) => MapPort(port, replacement.OutputPorts?.Select(item => (item.Id, item.Name)), replacement.OutputPorts is null);
        var kept = new List<GraphConnectionSnapshot>();
        var lost = new List<GraphConnectionSnapshot>();
        foreach (var edge in scope.Connections)
        {
            var result = edge;
            var ok = true;
            if (edge.TargetNodeId == nodeId)
            {
                var port = MapInput(edge.TargetPortId);
                ok = port != "\0";
                result = result with { TargetPortId = port };
            }
            if (ok && edge.SourceNodeId == nodeId)
            {
                var port = MapOutput(edge.SourcePortId);
                ok = port != "\0";
                result = result with { SourcePortId = port };
            }
            (ok ? kept : lost).Add(ok ? result : edge);
        }
        dropped = lost.AsReadOnly();
        return scope with
        {
            Nodes = scope.Nodes.Select(item => item.Id == nodeId ? updated : item).ToArray(),
            Connections = kept.ToArray()
        };
    }

    // "\0" marks "no matching port". A definition without explicit ports has one default (null) port.
    private static string? MapPort(string? port, IEnumerable<(string Id, string Name)>? ports, bool single)
    {
        if (single) return null;
        var list = ports!.ToArray();
        if (port is null) return list.Length == 1 ? list[0].Id : "\0";
        return list.FirstOrDefault(item => item.Id == port).Id ??
               list.FirstOrDefault(item => string.Equals(item.Name, port, StringComparison.OrdinalIgnoreCase) ||
                                           string.Equals(item.Id, port, StringComparison.OrdinalIgnoreCase)).Id ?? "\0";
    }

    private static GraphPortCategory Category(string portType) =>
        portType == "Signal" ? GraphPortCategory.Signal : GraphPortCategory.Parameter;

    private static string PeerType(string? kind, string? portId, bool output)
    {
        if (kind is null || !GraphNodeDefinition.TryFind(kind, out var definition) || IsUnknown(definition!)) return "Float";
        return (output ? definition!.GetOutputPortType(portId) : definition!.GetInputPortType(portId)) ?? definition!.PortType;
    }
}
