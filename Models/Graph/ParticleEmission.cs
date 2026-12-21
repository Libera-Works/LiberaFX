using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using LiberaFx.Services.Gpu;

namespace LiberaFx.Models.Graph;

/// <summary>Host-side emission graphs belong to emitter instances, independently of the particle backend.</summary>
public static class ParticleEmission
{
    public static bool IsStage(GraphNodeKind kind) => kind.Value == "ParticleEmission";
    public static bool IsContainer(GraphNodeKind kind) => CpuParticleSchema.IsContainer(kind) || GpuParticleEditorService.IsGpu(kind);
    public static GraphNodeSnapshot? Stage(GraphSnapshot? child) => child?.Nodes.SingleOrDefault(n => IsStage(n.Kind));
    public static string PortId(Guid id) => "emission:" + id.ToString("D");
    public static bool Contains(GraphSnapshot graph) => graph.Nodes.Any(n => IsStage(n.Kind) || n.ChildGraph is { } child && Contains(child));
    public static Guid DerivedId(Guid owner, string role) => new(SHA256.HashData(Encoding.UTF8.GetBytes($"LiberaFx.Emission.v1:{owner:D}:{role}")).AsSpan(0, 16), true);
    private static Guid Id(Guid owner, string role) => DerivedId(owner, role);

    public static string? RemapPort(GraphNodeSnapshot original, GraphSnapshot? clone, string? port)
    {
        if (!IsContainer(original.Kind) || clone is null || port?.StartsWith("emission:", StringComparison.Ordinal) != true) return port;
        var oldInputs = Inputs(original.ChildGraph).ToArray();
        var newInputs = Inputs(clone).ToArray();
        if (oldInputs.Length != newInputs.Length) throw new InvalidDataException("Cloned emission inputs must preserve their order.");
        var index = Array.FindIndex(oldInputs, n => PortId(n.Id) == port);
        return index < 0 ? port : PortId(newInputs[index].Id);
    }

    public static GraphNodeSnapshot Node(string kind, Guid id, double x, double y, params (string Id, double Value)[] values)
    {
        var def = GraphNodeDefinition.All.Single(d => d.TypeName == kind);
        return new(id, def.Kind, def.Name, x, y, def.PortType, def.PortCategory,
            Parameters: values.Select(p => new NodeParameterSnapshot(p.Id, "float", JsonSerializer.SerializeToElement(p.Value))).ToArray());
    }

    public static GraphNodeSnapshot Create(Guid owner, double rate, double initialBurst, double burstCount = 0, bool externalBurst = false)
    {
        var start = Node("EmissionStart", Id(owner, "start"), 40, 320);
        var initial = Node("EmissionBurst", Id(owner, "initial"), 520, 300, ("value", initialBurst)) with { Name = "Initial Burst" };
        var continuous = Node("EmitterRate", Id(owner, "rate"), 520, 40, ("rate", rate));
        var sum = Node("Add", Id(owner, "sum"), 1100, 100);
        var output = Node("GroupOutputFloat", Id(owner, "output"), 1600, 100) with { Name = "Spawn requests" };
        var nodes = new List<GraphNodeSnapshot> { start, initial, continuous, sum, output };
        var edges = new List<GraphConnectionSnapshot>
        {
            new(start.Id, initial.Id, "signal", "then"), new(continuous.Id, sum.Id, "a", "value"),
            new(initial.Id, sum.Id, "b", "value"), new(sum.Id, output.Id)
        };
        if (externalBurst)
        {
            var signal = Node("GroupInputSignal", Id(owner, "burstSignal"), 40, 620) with { Name = "Burst" };
            var count = Node("GroupInputFloat", Id(owner, "burstCount"), 40, 820, ("value", burstCount)) with { Name = "Burst count" };
            var burst = Node("EmissionBurst", Id(owner, "burst"), 520, 620);
            var add = Node("Add", Id(owner, "externalSum"), 1100, 620);
            nodes.AddRange([signal, count, burst, add]);
            edges.RemoveAll(e => e.TargetNodeId == output.Id);
            edges.AddRange([new(signal.Id, burst.Id, "signal"), new(count.Id, burst.Id, "value"),
                new(sum.Id, add.Id, "a"), new(burst.Id, add.Id, "b", "value"), new(add.Id, output.Id)]);
        }
        return Node("ParticleEmission", Id(owner, "stage"), 40, 20) with { ChildGraph = new(nodes, edges) };
    }

    public static IEnumerable<GraphNodeSnapshot> Inputs(GraphSnapshot? child) =>
        Stage(child)?.ChildGraph?.Nodes.Where(n => GroupBoundarySchema.IsInput(n.Kind)) ?? [];

    public static bool TryStaticDefaults(GraphSnapshot? child, out double rate, out uint burst)
    {
        rate = 0; burst = 0;
        if (Stage(child)?.ChildGraph is not { Nodes.Count: 5, Connections.Count: 4 } graph) return false;
        GraphNodeSnapshot? Find(string name) => graph.Nodes.FirstOrDefault(n => CpuParticleSchema.Name(n.Kind) == name);
        var start = Find("EmissionStart"); var initial = Find("EmissionBurst");
        var continuous = Find("EmitterRate"); var sum = Find("Add"); var output = Find("GroupOutputFloat");
        if (start is null || initial is null || continuous is null || sum is null || output is null) return false;
        var expected = new[] { new GraphConnectionSnapshot(start.Id, initial.Id, "signal", "then"),
            new GraphConnectionSnapshot(continuous.Id, sum.Id, "a", "value"),
            new GraphConnectionSnapshot(initial.Id, sum.Id, "b", "value"), new GraphConnectionSnapshot(sum.Id, output.Id) };
        if (!expected.All(graph.Connections.Contains)) return false;
        rate = continuous.Parameters?.SingleOrDefault(p => p.Id == "rate")?.Value.GetDouble() ?? 30;
        var value = initial.Parameters?.SingleOrDefault(p => p.Id == "value")?.Value.GetDouble() ?? 0;
        if (!double.IsFinite(rate) || rate < 0 || rate > 1_000_000 || !double.IsFinite(value) || value < 0 || value > uint.MaxValue || Math.Truncate(value) != value) return false;
        burst = (uint)value;
        return true;
    }

    /// <summary>
    /// #290: the emission is over once no event comes any more: the Requested total adds and multiplies only the burst of
    /// Emission Start, a rate of 0, constants and Point Set Count (Events so far). False: it may go on (a rate, a Signal,
    /// a wired value), so an effect with End automatically when idle stays.
    /// </summary>
    public static bool EndsWithItsEvents(GraphSnapshot? child)
    {
        if (TryStaticDefaults(child, out var rate, out _)) return rate == 0;
        if (Stage(child)?.ChildGraph is not { } graph) return false;
        var nodes = graph.Nodes.ToDictionary(n => n.Id);
        var inputs = graph.Connections.ToLookup(e => e.TargetNodeId);
        if (graph.Nodes.Where(n => CpuParticleSchema.Name(n.Kind) == "GroupOutputFloat").ToArray() is not [var output]) return false;
        var path = new HashSet<Guid>();
        return inputs[output.Id].Any() && Bounded(output);

        bool Bounded(GraphNodeSnapshot node)
        {
            double? Number(string id) => node.Parameters?.FirstOrDefault(p => p.Id == id)?.Value is { ValueKind: JsonValueKind.Number } value ? value.GetDouble() : null;
            string? Text(string id) => node.Parameters?.FirstOrDefault(p => p.Id == id)?.Value is { ValueKind: JsonValueKind.String } value ? value.GetString() : null;
            var edges = inputs[node.Id].ToArray();
            switch (CpuParticleSchema.Name(node.Kind))
            {
                case "Float": return edges.Length == 0;
                case "EmitterRate": return edges.Length == 0 && Number("rate") is 0;
                case "EmissionBurst":
                    return edges is [{ TargetPortId: "signal" } edge] && CpuParticleSchema.Name(nodes[edge.SourceNodeId].Kind) == "EmissionStart";
                case "PointSetCount": return edges.Length == 0 && Text("domain") == "events";
                case "GroupOutputFloat" or "Add" or "Multiply":
                    if (!path.Add(node.Id)) return false;
                    var bounded = edges.All(e => nodes.TryGetValue(e.SourceNodeId, out var source) && Bounded(source));
                    path.Remove(node.Id);
                    return bounded;
                default: return false;
            }
        }
    }

    // Restricted standalone Ribbon profiles accept only a fixed rate and initial burst.
    // Preserve that contract when the editable graph is exactly the default static graph.
    public static GraphSnapshot StaticCpuExport(GraphSnapshot graph) => graph with
    {
        Nodes = graph.Nodes.Select(n =>
        {
            if (!CpuParticleSchema.IsContainer(n.Kind) || Stage(n.ChildGraph) is not { } stage)
                return n.ChildGraph is { } nested ? n with { ChildGraph = StaticCpuExport(nested) } : n;
            if (!TryStaticDefaults(n.ChildGraph, out var rate, out var burst))
                throw new InvalidDataException("This restricted CPU Ribbon export requires a static Emission graph. Custom emission requires whole-effect playback.");
            return n with
            {
                ChildGraph = n.ChildGraph! with { Nodes = n.ChildGraph.Nodes.Where(item => item.Id != stage.Id).ToArray() },
                Parameters = [.. n.Parameters?.Where(p => p.Id is not "rate" and not "burst") ?? [],
                    new("rate", "float", JsonSerializer.SerializeToElement(rate)), new("burst", "int", JsonSerializer.SerializeToElement(burst))]
            };
        }).ToArray()
    };

    public static GraphNodeDefinition Effective(GraphNodeDefinition definition, GraphSnapshot? child)
    {
        if (!IsContainer(definition.Kind)) return definition;
        return definition with
        {
            InputPorts = [.. definition.InputPorts ?? [], .. Inputs(child).Select(n =>
                new GraphInputPortDefinition(PortId(n.Id), n.Name, n.PortType, n.PortCategory,
                    n.Parameters?.FirstOrDefault(p => p.Id == "value")?.Value))]
        };
    }

    /// <summary>Deterministic identities preserve connections and every undo-history branch during migration.</summary>
    public static GraphSnapshot Migrate(GraphSnapshot graph)
    {
        graph = ProceduralGraph.Complete(graph);
        var ports = new Dictionary<(Guid, string), string>();
        var nodes = graph.Nodes.Select(original =>
        {
            var node = original;
            if (IsContainer(node.Kind) && Stage(node.ChildGraph) is null &&
                (!GpuParticleEditorService.IsGpu(node.Kind) || !GpuParticleEditorService.ReadState(node).IsFluid))
            {
                double Value(string id, double fallback) => node.Parameters?.FirstOrDefault(p => p.Id == id)?.Value.GetDouble() ?? fallback;
                var gpu = GpuParticleEditorService.IsGpu(node.Kind) ? GpuParticleEditorService.ReadState(node).Program : null;
                var external = graph.Connections.Any(e => e.TargetNodeId == node.Id && e.TargetPortId is "burstTrigger" or "burstCount");
                var stage = Create(node.Id, gpu is null ? Value("rate", 30) : gpu.SpawnRate ?? 100,
                    gpu is null ? Value("burst", 0) : gpu.InitialBurst ?? 0, Value("burstCount", 0), external);
                // Above the cards that are there already, when its usual place is taken (#358).
                if (node.ChildGraph?.Nodes is { Count: > 0 } others && others.Any(n => Math.Abs(n.X - stage.X) < 300 && Math.Abs(n.Y - stage.Y) < 124))
                    stage = stage with { X = others.Min(n => n.X), Y = others.Min(n => n.Y) - 148 };
                node = node with { ChildGraph = (node.ChildGraph ?? new([], [])) with
                    { Nodes = [stage, .. node.ChildGraph?.Nodes ?? []] } };
                if (external)
                {
                    ports[(node.Id, "burstTrigger")] = PortId(Id(node.Id, "burstSignal"));
                    ports[(node.Id, "burstCount")] = PortId(Id(node.Id, "burstCount"));
                }
            }
            if (IsContainer(node.Kind) && node.ChildGraph is { } container && Stage(container) is { ChildGraph: { } contents } existing)
            {
                var layout = new (string Role, double X, double Y, double NewX, double NewY)[]
                {
                    ("start", 40, 180, 40, 320), ("initial", 300, 180, 520, 300),
                    ("rate", 300, 40, 520, 40), ("sum", 580, 70, 1100, 100), ("output", 850, 70, 1600, 100),
                    ("burstSignal", 40, 360, 40, 620), ("burstCount", 40, 480, 40, 820),
                    ("burst", 300, 360, 520, 620), ("externalSum", 690, 270, 1100, 620)
                };
                var defaults = layout.Select(p => (Node: contents.Nodes.FirstOrDefault(n => n.Id == Id(node.Id, p.Role)), Position: p))
                    .Where(p => p.Node is not null).ToArray();
                if (defaults.Length >= 5 && defaults.All(p => p.Node!.X == p.Position.X && p.Node.Y == p.Position.Y))
                {
                    var positions = defaults.ToDictionary(p => p.Node!.Id, p => p.Position);
                    var updated = existing with { ChildGraph = contents with { Nodes = contents.Nodes.Select(n =>
                        positions.TryGetValue(n.Id, out var position) ? n with { X = position.NewX, Y = position.NewY } : n).ToArray() } };
                    node = node with { ChildGraph = container with { Nodes = container.Nodes.Select(n => n.Id == existing.Id ? updated : n).ToArray() } };
                }
            }
            if (node.ChildGraph is { } child)
            {
                var migrated = Migrate(child);
                if (!ReferenceEquals(child, migrated)) node = node with { ChildGraph = migrated };
            }
            return node;
        }).ToArray();
        var connections = graph.Connections.Select(e =>
            e.TargetPortId is { } port && ports.TryGetValue((e.TargetNodeId, port), out var mapped)
                ? e with { TargetPortId = mapped } : e).ToArray();
        return nodes.Zip(graph.Nodes).All(pair => ReferenceEquals(pair.First, pair.Second)) && connections.SequenceEqual(graph.Connections)
            ? graph : graph with { Nodes = nodes, Connections = connections };
    }

    public static void Validate(GraphSnapshot graph, GraphNodeKind? parent = null)
    {
        foreach (var node in graph.Nodes)
        {
            if (IsStage(node.Kind))
            {
                if (parent is null || !IsContainer(parent.Value))
                    throw new InvalidDataException("Emission must belong directly to a CPU or GPU Particle.");
                if (node.ChildGraph?.Nodes.Count(n => GroupBoundarySchema.IsOutput(n.Kind)) != 1 ||
                    node.ChildGraph.Nodes.Single(n => GroupBoundarySchema.IsOutput(n.Kind)).PortType != "Float")
                    throw new InvalidDataException("Emission requires exactly one Float output containing the cumulative requested particle count.");
            }
            if (IsContainer(node.Kind) && node.ChildGraph?.Nodes.Count(n => IsStage(n.Kind)) > 1)
                throw new InvalidDataException("A Particle can have only one Emission stage.");
            if (node.ChildGraph is { } child) Validate(child, node.Kind);
        }
    }
}
