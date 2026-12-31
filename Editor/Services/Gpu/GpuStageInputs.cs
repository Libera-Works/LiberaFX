using System.Security.Cryptography;
using System.Text;
using LiberaFx.Converter.Cpu;
using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Graph;

namespace LiberaFx.Services.Gpu;

/// <summary>
/// #561, #562 (docs/design/cpu-gpu-parity.md §3): the values of the Effect Graph that the Spawn and Update of a Particle card on the GPU read.
/// They travel in the six rows of an Owner Discontinuity (<see cref="GpuDiscontinuityLowering"/>), which an engine already uploads for each
/// instance and each step: a card of its own has no other use for them. So this needs nothing of an engine. A pin without a wire is a constant.
/// The ages of the effect and of its scope, the phase and its time come the same way, from a node beside the card. A phase is its number in the kernel.
/// </summary>
internal sealed class GpuStageInputs
{
    public const int MostNumbers = 22;

    private static readonly HashSet<string> Clocks = new(StringComparer.Ordinal) { "EffectAge", "InstanceAge", "InstanceNormalizedAge", "PhaseTime", "CurrentPhase" };

    /// <summary>Where a number travels: a uniform of the kernel and its component, or null for a uniform that is a number.</summary>
    private readonly record struct Lane(int Row, string Uniform, GpuType Type, int? Component);

    private static readonly Lane[][] Rows =
    [
        .. Enumerable.Range(0, 4).Select(row => Enumerable.Range(0, 4).Select(lane => new Lane(row, "discontinuityDeltaRow" + row, GpuType.Float4, lane)).ToArray()),
        Enumerable.Range(0, 3).Select(lane => new Lane(4, "discontinuityOffset", GpuType.Float3, lane)).ToArray(),
        [new(5, "discontinuity", GpuType.Float, null), new(5, "discontinuityKind", GpuType.Float, null), new(5, "discontinuityDistance", GpuType.Float, null)]
    ];

    private readonly Dictionary<(Guid Node, string? Port), Lane[]> _places = [];
    private readonly IReadOnlyDictionary<Guid, GraphConnectionSnapshot> _wires;
    private readonly Dictionary<Guid, GraphNodeSnapshot> _clocks = [];

    /// <param name="wires">Each pin of the card that has a wire, by the input node inside.</param>
    /// <param name="stages">The Spawn and the Update, without groups. A clock in them becomes an input.</param>
    public GpuStageInputs(IReadOnlyDictionary<Guid, GraphConnectionSnapshot> wires, GraphSnapshot[] stages)
    {
        var all = new Dictionary<Guid, GraphConnectionSnapshot>(wires);
        for (var index = 0; index < stages.Length; index++) stages[index] = WithClocks(stages[index], all);
        _wires = wires = all;
        // The widest first, each in one row. A value that goes to both stages travels once.
        var free = Rows.Select(row => row.ToList()).ToArray();
        var needed = stages.SelectMany(stage => stage.Nodes.Where(node => Is(node) && wires.ContainsKey(node.Id) && stage.Connections.Any(edge => edge.SourceNodeId == node.Id)))
            .Select(node => (Source: Source(wires[node.Id]), Width: Width(node))).Distinct().OrderByDescending(item => item.Width).ToArray();
        foreach (var (source, width) in needed)
        {
            if (_places.ContainsKey(source)) continue;
            var row = free.Where(row => row.Count >= width).MinBy(row => row.Count) ??
                throw new InvalidDataException($"its Spawn and Update read more numbers of the Effect Graph than the {MostNumbers} that fit. Put values that belong together in one Vector 4, or run the card on the CPU.");
            _places.Add(source, row.Take(width).ToArray());
            row.RemoveRange(0, width);
        }
    }

    private GraphSnapshot WithClocks(GraphSnapshot stage, Dictionary<Guid, GraphConnectionSnapshot> wires)
    {
        var clocks = stage.Nodes.Where(node => Clocks.Contains(CpuParticleSchema.Name(node.Kind))).ToDictionary(node => node.Id);
        if (clocks.Count == 0) return stage;
        var definition = GraphNodeDefinition.Find(new("CpuParticleInputFloat"))!;
        var nodes = stage.Nodes.Where(node => !clocks.ContainsKey(node.Id)).ToList();
        var edges = stage.Connections.Select(edge =>
        {
            if (!clocks.TryGetValue(edge.SourceNodeId, out var clock)) return edge;
            var input = Id(clock.Id, edge.SourcePortId ?? "");
            if (wires.TryAdd(input, new(Beside(clock), Guid.Empty, null, edge.SourcePortId)))
                nodes.Add(clock with { Id = input, Kind = definition.Kind, PortType = definition.PortType, PortCategory = definition.PortCategory, Parameters = null });
            return edge with { SourceNodeId = input, SourcePortId = null };
        }).ToArray();
        return stage with { Nodes = nodes, Connections = edges };
    }

    /// <summary>One node for all clocks of a kind; <see cref="Wire"/> puts it beside the card.</summary>
    private Guid Beside(GraphNodeSnapshot clock)
    {
        var known = _clocks.FirstOrDefault(item => item.Value.Kind == clock.Kind).Key;
        if (known != Guid.Empty) return known;
        var id = Id(clock.Id, "beside the card");
        _clocks.Add(id, clock with { Id = id });
        return id;
    }

    private static Guid Id(Guid clock, string role) => new(SHA256.HashData(Encoding.UTF8.GetBytes($"LiberaFx.GpuStageInputs.v1:{clock:D}:{role}")).AsSpan(0, 16), true);

    public static bool Is(GraphNodeSnapshot node) => CpuParticleSchema.IsInput(node.Kind) && !CpuParticleSchema.IsRendererInput(node.Kind) && node.PortCategory != GraphPortCategory.Signal;

    private static (Guid, string?) Source(GraphConnectionSnapshot wire) => (wire.SourceNodeId, wire.SourcePortId);
    private static int Width(GraphNodeSnapshot node) => SpawnableGroupSchema.InputWidth(node.PortType);
    private static GpuType Vector(int width) => width switch { 1 => GpuType.Float, 3 => GpuType.Float3, 4 => GpuType.Float4, _ => throw new InvalidDataException($"an input of {width} numbers cannot go to the GPU.") };

    /// <summary>The operators that read the inputs of one kernel; <paramref name="sources"/> gets the one that stands for each input node.</summary>
    public void Read(GraphSnapshot stage, string prefix, Dictionary<Guid, (string, GpuType)> sources, List<GpuNode> nodes)
    {
        var uniforms = new Dictionary<string, string>(StringComparer.Ordinal);
        string Add(GpuNode node) { nodes.Add(node); return node.Id; }
        foreach (var input in stage.Nodes.Where(Is))
        {
            var (id, type) = (prefix + "input_" + input.Id.ToString("N"), Vector(Width(input)));
            if (!_wires.TryGetValue(input.Id, out var wire) || !_places.TryGetValue(Source(wire), out var lanes))
            {
                sources.Add(input.Id, (Add(new() { Id = id, Op = GpuOp.Constant, Type = type, Value = [.. Default(input)] }), type));
                continue;
            }
            var numbers = lanes.Select((lane, index) =>
            {
                if (!uniforms.TryGetValue(lane.Uniform, out var read)) uniforms.Add(lane.Uniform, read = Add(new() { Id = prefix + lane.Uniform, Op = GpuOp.ReadUniform, Type = lane.Type, Uniform = lane.Uniform }));
                return lane.Component is not { } component || Whole(lanes, type) ? read : Add(new() { Id = $"{id}_{index}", Op = GpuOp.Component, Type = GpuType.Float, Inputs = [read], ComponentIndex = component });
            }).ToList();
            sources.Add(input.Id, (Whole(lanes, type) || numbers.Count == 1 ? numbers[0] : Add(new() { Id = id, Op = GpuOp.Compose, Type = type, Inputs = numbers }), type));
        }
    }

    private static bool Whole(Lane[] lanes, GpuType type) => lanes[0].Type == type && lanes[0].Component is 0;

    private static double[] Default(GraphNodeSnapshot input)
    {
        var value = input.Parameters?.FirstOrDefault(item => item.Id == "value")?.Value ?? GraphNodeDefinition.Find(input.Kind)!.Parameters.Single(item => item.Id == "value").DefaultValue;
        return value.ValueKind == System.Text.Json.JsonValueKind.Array ? value.EnumerateArray().Select(item => item.GetDouble()).ToArray()
            : [value.ValueKind switch { System.Text.Json.JsonValueKind.True => 1, System.Text.Json.JsonValueKind.False => 0, _ => value.GetDouble() }];
    }

    /// <summary>Beside the particle in the Effect Graph: the values go into its rows, and its other rows are 0. Then nothing else wires them.</summary>
    public void Wire(GraphNodeSnapshot particle, List<GraphNodeSnapshot> nodes, List<GraphConnectionSnapshot> edges)
    {
        if (_places.Count == 0) return;
        var b = new CameraLoweringBuilder("GpuStageInputs", particle, nodes, edges);
        var rows = Rows.Select((lanes, row) => b.Node("ComposeVector4", "row" + row, ("r", "float", 0d), ("g", "float", 0d), ("b", "float", 0d), ("a", "float", 0d))).ToArray();
        nodes.AddRange(_clocks.Where(clock => _places.Keys.Any(source => source.Node == clock.Key)).Select(clock => clock.Value));
        var index = 0;
        var types = nodes.ToDictionary(node => node.Id);
        foreach (var (source, lanes) in _places)
        {
            var from = new CameraLoweringBuilder.Source(source.Node, source.Port);
            var part = index++;
            CameraLoweringBuilder.Source[] numbers;
            if (lanes.Length == 1)
            {
                var type = OutputType(types[source.Node], source.Port);
                numbers = [type == "Bool" ? b.Op("BoolToFloat", "number" + part, ("a", from)) : GraphEnumDefinition.TryGetTypeId(type ?? "", out var choices) ? Number(b, from, choices, "number" + part) : from];
            }
            else
            {
                var split = b.Node(lanes.Length == 3 ? "BreakVector3" : "BreakVector4", "split" + part);
                b.Wire(from, split, "a");
                numbers = new[] { "x", "y", "z", "w" }.Take(lanes.Length).Select(port => new CameraLoweringBuilder.Source(split, port)).ToArray();
            }
            for (var at = 0; at < lanes.Length; at++)
                b.Wire(numbers[at], rows[lanes[at].Row], new[] { "r", "g", "b", "a" }[Array.IndexOf(Rows[lanes[at].Row], lanes[at])]);
        }
        var output = CameraLoweringBuilder.OutputPort("ComposeVector4");
        var delta = b.Node("MatrixCompose", "delta");
        for (var row = 0; row < 4; row++) b.Wire(new(rows[row], output), delta, "row" + row);
        b.Wire(new(delta, "value"), particle.Id, GpuDiscontinuityLowering.DeltaPort);
        var offset = b.Node("BreakVector4", "offset");
        b.Wire(new(rows[4], output), offset, "a");
        var vector = b.Node("ComposeVector3", "offsetVector");
        foreach (var port in new[] { "x", "y", "z" }) b.Wire(new(offset, port), vector, port);
        b.Wire(new(vector, CameraLoweringBuilder.OutputPort("ComposeVector3")), particle.Id, GpuDiscontinuityLowering.OffsetPort);
        var number = b.Node("BreakVector4", "numbers");
        b.Wire(new(rows[5], output), number, "a");
        foreach (var (port, lane) in new[] { (GpuDiscontinuityLowering.HappenedPort, "x"), (GpuDiscontinuityLowering.KindPort, "y"), (GpuDiscontinuityLowering.DistancePort, "z") })
            b.Wire(new(number, lane), particle.Id, port);
    }

    /// <summary>A choice as its number: no wire takes an Enum for a number, so an Enum Select gives it.</summary>
    private static CameraLoweringBuilder.Source Number(CameraLoweringBuilder b, CameraLoweringBuilder.Source choice, Guid choices, string role)
    {
        var select = GraphEnumBranchSchema.NodeDefinitions.First(item => item.PortType == "Float" && GraphEnumBranchSchema.TryGetSelector(item.Kind, out var type, out _, out _) && type == choices);
        _ = GraphEnumBranchSchema.TryGetSelector(select.Kind, out _, out _, out var cases);
        return b.Op(select.Kind.Value, role, [("selector", choice), .. cases.Select(item => (GraphEnumBranchSchema.CasePortId(item.Value), b.Float($"{role}.{item.Value}", item.Value)))]);
    }

    private static string? OutputType(GraphNodeSnapshot node, string? port) =>
        (GraphNodeDefinition.Find(node.Kind)?.OutputPorts?.FirstOrDefault(item => item.Id == port)?.PortType) ?? node.PortType;
}
