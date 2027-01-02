using System.Security.Cryptography;
using System.Text;
using LiberaFx.Converter.Cpu;
using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Graph;

namespace LiberaFx.Services.Gpu;

/// <summary>
/// #360 (docs/design/graph-group-inputs.md, part A): Graph Groups in the kernels of a GPU Particle. The group itself is a node of the
/// GPU Particle's graph, as its renderers are, so opening, linking, locking and the settings of each use work as everywhere; a card in the
/// kernel (GpuGroupCards) holds the wires. Before anything else reads a program, <see cref="Expand(GraphSnapshot)"/> puts the operators of
/// the group in the place of its card, with the translations of the GPU Render Graph.
/// </summary>
public static partial class GpuKernelGroups
{
    private static readonly IReadOnlyDictionary<Guid, NodePlace> None = new Dictionary<Guid, NodePlace>();

    /// <summary>The Graph Groups of a GPU Particle's kernels, each with the place of its kernel.</summary>
    public static IReadOnlyDictionary<Guid, NodePlace> Stages(GraphNodeSnapshot node)
    {
        if (node.Kind != GpuParticleEditorService.Kind || node.ChildGraph?.Nodes.Any(IsGroup) != true) return None;
        var result = new Dictionary<Guid, NodePlace>();
        foreach (var kernel in GpuParticleEditorService.ReadState(node).Program.Kernels)
            foreach (var (_, group) in GpuGroupCards.Cards(kernel))
                result.TryAdd(group, Place(kernel));
        return result;
    }

    public static NodePlace Place(KernelGraph kernel) => kernel.Stage == KernelStage.Spawn ? NodePlace.GpuSpawn : NodePlace.GpuUpdate;

    /// <summary>The graph of <paramref name="node"/> without the groups of its kernels.</summary>
    internal static GraphSnapshot WithoutGroups(GraphNodeSnapshot node) => node.Kind != GpuParticleEditorService.Kind || !node.ChildGraph!.Nodes.Any(IsGroup)
        ? node.ChildGraph! : node.ChildGraph with { Nodes = node.ChildGraph.Nodes.Where(item => !IsGroup(item)).ToArray() };

    internal static bool IsGroup(GraphNodeSnapshot node) => node.Kind == GraphNodeKind.GraphGroup;

    /// <summary>The input pins of a group that a kernel can wire: numbers, vectors, colours and Bools.</summary>
    public static IReadOnlyList<GraphInputPortDefinition> Inputs(GraphNodeSnapshot group) => Effective(group).InputPorts!.Where(port => Type(port.PortType) is not null).ToArray();
    public static IReadOnlyList<GraphOutputPortDefinition> Outputs(GraphNodeSnapshot group) => Effective(group).OutputPorts!.Where(port => Type(port.PortType) is not null).ToArray();
    private static GraphNodeDefinition Effective(GraphNodeSnapshot group) => GroupBoundarySchema.Effective(GraphNodeDefinition.Find(GraphNodeKind.GraphGroup)!, group.ChildGraph);

    public static GpuType? Type(string? portType) => portType switch
    {
        "Float" => GpuType.Float, "FloatX2" => GpuType.Float2, "FloatX3" => GpuType.Float3, "FloatX4" or "Color" => GpuType.Float4, "Bool" => GpuType.Bool,
        "Int32" => GpuType.Float, _ => null // #562: a whole number is a Float in a kernel
    };

    internal static bool Fits(GpuType source, GpuType pin) => source == pin || source == GpuType.Float && pin is GpuType.Float2 or GpuType.Float3 or GpuType.Float4;

    public static GraphSnapshot Expand(GraphSnapshot graph)
    {
        GraphNodeSnapshot[]? changed = null;
        for (var index = 0; index < graph.Nodes.Count; index++)
        {
            var node = graph.Nodes[index];
            var next = node.ChildGraph is { } child && Expand(child) is var inner && !ReferenceEquals(inner, child) ? node with { ChildGraph = inner } : node;
            next = Expand(next);
            if (!ReferenceEquals(next, node)) (changed ??= [.. graph.Nodes])[index] = next;
        }
        return changed is null ? graph : graph with { Nodes = changed };
    }

    /// <summary>A GPU Particle whose program has the operators of its groups instead of their cards, and the Constraints of its Connect.</summary>
    public static GraphNodeSnapshot Expand(GraphNodeSnapshot particle)
    {
        if (particle.Kind != GpuParticleEditorService.Kind) return particle;
        var state = GpuParticleEditorService.ReadState(particle);
        var constrained = GpuConstraintLinks.WithCards(state, particle.ChildGraph, particle.Name);
        if (!GpuGroupCards.HasAny(state.Program)) return ReferenceEquals(constrained, state) ? particle : GpuParticleEditorService.WithState(particle, constrained);
        try { return GpuParticleEditorService.WithState(particle, Expand(constrained, particle.ChildGraph)) with { ChildGraph = WithoutGroups(particle) }; }
        catch (InvalidDataException error) when (!NodeAvailability.TryGetNode(error, out _, out _)) { throw new InvalidDataException($"'{particle.Name}': {error.Message}", error); }
    }

    /// <summary>The state with the operators of the groups in <paramref name="child"/>, the graph of its GPU Particle, instead of their cards,
    /// and with the Constraints of its Connect.</summary>
    public static GpuEditorState Expand(GpuEditorState state, GraphSnapshot? child)
    {
        if (child is not null) child = EventBurstLowering.LowerParticle(child, "GPU Particle"); // #347, as a package does it first of all
        state = GpuConstraintLinks.WithCards(state, child, "GPU Particle");
        return state.IsFluid || !GpuGroupCards.HasAny(state.Program) ? state : state with { Program = Expand(child, state.Program) };
    }

    /// <summary>What is wrong with the groups in the kernels, each at its card.</summary>
    public static IReadOnlyList<GpuDiagnostic> Problems(GpuEditorState state, GraphSnapshot? child)
    {
        if (state.IsFluid || !GpuGroupCards.HasAny(state.Program) || GpuCompiler.Validate(state.Program).Any(problem => problem.Code == "Group")) return [];
        var problems = new List<GpuDiagnostic>();
        foreach (var kernel in state.Program.Kernels)
            foreach (var (card, id) in GpuGroupCards.Cards(kernel))
            {
                var owners = new Dictionary<Guid, NodeContent.Owner>();
                try
                {
                    // As a package does it: a card with a content is its lines. Only this group is looked at.
                    var group = child is null ? null : NodeContent.Expand(child with { Nodes = [.. child.Nodes.Where(node => node.Id == id)], Connections = [] }, owners);
                    _ = Nodes(group, state.Program, kernel, card, id, Types(kernel), new Dictionary<string, string>(StringComparer.Ordinal));
                }
                catch (Exception error) when (error is InvalidDataException or GpuValidationException) { problems.Add(new("Group", (NodeContent.Said(error, owners) ?? error).Message, kernel.Id, card.Id)); }
            }
        return problems;
    }

    private static GpuProgram Expand(GraphSnapshot? child, GpuProgram program)
    {
        var problems = GpuCompiler.Validate(program).Where(problem => problem.Code == "Group").ToArray();
        if (problems.Length > 0) throw new GpuValidationException(problems);
        var kernels = program.Kernels.Select(kernel => GpuGroupCards.HasAny(kernel) ? Expand(child, program, kernel) : kernel).ToList();
        var made = program with { Kernels = kernels, Attributes = [.. program.Attributes, .. Goals(program, kernels)] };
        var known = made.Attributes.Select(attribute => attribute.Id).ToHashSet(StringComparer.Ordinal);
        foreach (var node in kernels.SelectMany(kernel => kernel.Nodes))
            if (node is { Op: GpuOp.ReadAttribute, Attribute: { } name } && node.Id.StartsWith(GroupPrefix, StringComparison.Ordinal) && !known.Contains(name))
                throw new InvalidDataException($"A Graph Group reads the attribute '{name}', which this particle does not have. Add it to the attributes of the particle.");
        return made;
    }

    // #562: a CPU particle keeps its goals as soon as something reads one. A group that reads one adds the attribute, which records
    // the place and the colour of the birth (GpuGoalLowering).
    private static IEnumerable<AttributeDeclaration> Goals(GpuProgram program, IReadOnlyList<KernelGraph> kernels) =>
        new[] { new AttributeDeclaration(GpuGoalLowering.HomeAttribute, GpuType.Float3), new(GpuGoalLowering.TargetAttribute, GpuType.Float3),
            new(GpuGoalLowering.SourceColorAttribute, GpuType.Float4), new(GpuGoalLowering.TargetColorAttribute, GpuType.Float4) }
        .Where(goal => program.Attributes.All(known => known.Id != goal.Id) &&
            kernels.Any(kernel => kernel.Nodes.Any(node => node.Op == GpuOp.ReadAttribute && node.Attribute == goal.Id && node.Id.StartsWith(GroupPrefix, StringComparison.Ordinal))));

    private const string GroupPrefix = "__group_";

    private static Dictionary<string, GpuType> Types(KernelGraph kernel) => kernel.Nodes.ToDictionary(node => node.Id, node => node.Type, StringComparer.Ordinal);

    private static KernelGraph Expand(GraphSnapshot? child, GpuProgram program, KernelGraph kernel)
    {
        var types = Types(kernel);
        var nodes = kernel.Nodes.Where(node => !GpuGroupCards.Is(node.Op)).ToList();
        var results = new Dictionary<string, string>(StringComparer.Ordinal);
        foreach (var (card, id) in GpuGroupCards.Cards(kernel)) nodes.AddRange(Nodes(child, program, kernel, card, id, types, results));
        // An output pin of one group can feed another group.
        string Follow(string id) { while (results.TryGetValue(id, out var next)) id = next; return id; }
        return kernel with
        {
            Nodes = nodes.Select(node => node.Inputs.Any(results.ContainsKey) ? node with { Inputs = node.Inputs.Select(Follow).ToList() } : node).ToList(),
            Writes = kernel.Writes.Select(write => results.ContainsKey(write.Value) ? write with { Value = Follow(write.Value) } : write).ToList()
        };
    }

    /// <summary>The operators for one card; <paramref name="results"/> gets the one that has the value of each output pin.</summary>
    private static IReadOnlyList<GpuNode> Nodes(GraphSnapshot? child, GpuProgram program, KernelGraph kernel, GpuNode card, Guid id, IReadOnlyDictionary<string, GpuType> types, Dictionary<string, string> results)
    {
        var used = kernel.Nodes.Where(node => node.Op == GpuOp.GroupOutput && node.Inputs[0] == card.Id && IsRead(kernel, node.Id)).ToArray();
        var group = child?.Nodes.FirstOrDefault(node => node.Id == id && IsGroup(node)) ??
            throw new InvalidDataException($"A card in the kernel '{kernel.Id}' shows a Graph Group that is gone. Delete the card.");
        if (used.Length == 0) return [];
        try { return Expand(group, program, card, used, types, Place(kernel), results); }
        catch (InvalidDataException error) when (!NodeAvailability.TryGetNode(error, out _, out _))
        {
            throw new InvalidDataException($"Graph Group '{group.Name}' in the kernel '{kernel.Id}': {Converter.Language.CodeText.Where(child, error)}{error.Message}", error);
        }
    }

    private static bool IsRead(KernelGraph kernel, string id) => kernel.Nodes.Any(reader => reader.Inputs.Contains(id)) || kernel.Writes.Any(write => write.Value == id);

    /// <summary>#361: whether a wire of a kernel is on the pin that an input or output card of a group makes.</summary>
    public static bool IsWired(GraphNodeSnapshot particle, Guid boundary)
    {
        var pin = boundary.ToString("N");
        return GpuParticleEditorService.ReadState(particle).Program.Kernels.Any(kernel => kernel.Nodes.Any(node => node.Op == GpuOp.GroupOutput
            ? node.Attribute?.EndsWith(pin, StringComparison.Ordinal) == true && IsRead(kernel, node.Id)
            : (node.GroupPins ?? []).Zip(node.Inputs).Any(pair => pair.Second.Length > 0 && pair.First.EndsWith(pin, StringComparison.Ordinal))));
    }

    private static IReadOnlyList<GpuNode> Expand(GraphNodeSnapshot group, GpuProgram program, GpuNode card, GpuNode[] used,
        IReadOnlyDictionary<string, GpuType> types, NodePlace place, Dictionary<string, string> results)
    {
        // The group with a card for every wire around it: the values that come in, and those that are read.
        var inputs = Inputs(group).ToDictionary(port => port.Id);
        var outputs = Outputs(group).ToDictionary(port => port.Id);
        var nodes = new List<GraphNodeSnapshot> { group };
        var edges = new List<GraphConnectionSnapshot>();
        var sources = new Dictionary<Guid, (string, GpuType)>();
        var sinks = new Dictionary<Guid, GpuType>();
        var ends = new Dictionary<string, Guid>(StringComparer.Ordinal);
        for (var index = 0; index < card.Inputs.Count; index++)
        {
            if (card.Inputs[index] is not { Length: > 0 } wire) continue;
            if (!inputs.TryGetValue(card.GroupPins![index], out var port)) throw new InvalidDataException("a wire goes to an input pin that is gone.");
            var type = types[wire];
            if (!Fits(type, Type(port.PortType)!.Value))
                throw new InvalidDataException($"the pin '{port.Name}' takes {Type(port.PortType)}, not {type}.");
            var stand = Value(port.PortType!, group.Id, "in:" + port.Id);
            nodes.Add(stand);
            edges.Add(new(stand.Id, group.Id, port.Id, null));
            sources.Add(stand.Id, (wire, type));
        }
        foreach (var output in used)
        {
            if (!outputs.TryGetValue(output.Attribute!, out var port)) throw new InvalidDataException("a wire comes from an output pin that is gone.");
            if (Type(port.PortType) != output.Type) throw new InvalidDataException($"the pin '{port.Name}' gives {Type(port.PortType)}, not {output.Type}. Connect it again.");
            var stand = Value(port.PortType!, group.Id, "out:" + port.Id);
            nodes.Add(stand);
            edges.Add(new(group.Id, stand.Id, null, port.Id));
            sinks.Add(stand.Id, output.Type);
            ends.Add(output.Id, stand.Id);
        }
        var running = sources.Keys.ToHashSet();
        var graph = GroupExposedItems.Materialize(FixedChoiceLowering.Lower(new GraphSnapshot(nodes, edges), running));
        graph = GroupBoundaryLowering.Lower(RerouteLowering.Lower(graph));
        // Once more without the borders of groups, which hide that a branch only gives a value. Then only what is read.
        graph = Read(FixedChoiceLowering.Again(graph with { Nodes = graph.Nodes.Where(node => node.Kind != GraphNodeKind.Comment).ToArray() }, running), sinks.Keys);
        var emitter = new List<GpuNode>();
        graph = EmitterInputs(CurveNodes.Expand(graph), program, $"{GroupPrefix}{card.Id}_", sources, emitter);
        graph = Read(GraphPolymorphism.Lower(ParticleRandomLowering.Lower(graph, place)), sinks.Keys);
        var (made, values) = GpuRenderGraph.TranslateKernelNodes(group, graph, $"{GroupPrefix}{card.Id}_", sources, sinks);
        foreach (var (output, stand) in ends) results[output] = values[stand];
        return Spread([.. emitter, .. made], sinks.Keys.Select(sink => values[sink]), sources.Values.Where(source => source.Item2 == GpuType.Float).Select(source => source.Item1).ToHashSet(StringComparer.Ordinal));
    }

    /// <summary>
    /// A number that becomes a vector only to scale one goes in as the number: the GPU's arithmetic does that itself, the CPU's needs a
    /// card for it. Then the operators that something reads.
    /// <paramref name="numbers"/>: the numbers that come in from outside the group.
    /// </summary>
    private static IReadOnlyList<GpuNode> Spread(List<GpuNode> nodes, IEnumerable<string> ends, IReadOnlySet<string> numbers)
    {
        var byId = nodes.ToDictionary(node => node.Id, StringComparer.Ordinal);
        string? Number(string id) => byId.GetValueOrDefault(id) is { Op: GpuOp.Compose, Inputs: [var first, ..] all } && (numbers.Contains(first) || byId.GetValueOrDefault(first) is { Type: GpuType.Float }) && all.All(input => input == first) ? first : null;
        for (var index = 0; index < nodes.Count; index++)
        {
            var node = nodes[index];
            if (GpuOperationRegistry.Operations[node.Op].Policy is not (TypePolicy.ArithmeticBroadcast or TypePolicy.FloatBroadcast)) continue;
            var narrow = node.Inputs.Select(Number).ToArray();
            if (narrow.All(number => number is not null)) continue; // the result keeps its type from one of them
            nodes[index] = byId[node.Id] = node with { Inputs = node.Inputs.Select((input, at) => narrow[at] ?? input).ToList() };
        }
        var read = new HashSet<string>(StringComparer.Ordinal);
        var waiting = new Stack<string>(ends);
        while (waiting.TryPop(out var id))
            if (byId.TryGetValue(id, out var node) && read.Add(id)) foreach (var input in node.Inputs) waiting.Push(input);
        return nodes.Where(node => read.Contains(node.Id)).ToArray();
    }

    /// <summary>Emitter Input: its matrices as rows, which the kernel has as uniforms, the time, and the numbers of the card.</summary>
    private static GraphSnapshot EmitterInputs(GraphSnapshot graph, GpuProgram program, string prefix, Dictionary<Guid, (string, GpuType)> sources, List<GpuNode> reads)
    {
        var inputs = graph.Nodes.Where(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleEmitterInput").Select(node => node.Id).ToHashSet();
        if (inputs.Count == 0) return graph;
        var nodes = graph.Nodes.Where(node => !inputs.Contains(node.Id)).ToList();
        var edges = new List<GraphConnectionSnapshot>();
        var made = new Dictionary<string, Guid>(StringComparer.Ordinal);
        Guid Read(string uniform, string portType, GpuType type)
        {
            var stand = Value(portType, Guid.Empty, "emitter:" + uniform);
            nodes.Add(stand);
            reads.Add(new() { Id = prefix + uniform, Op = GpuOp.ReadUniform, Type = type, Uniform = uniform });
            sources.Add(stand.Id, (prefix + uniform, type));
            return stand.Id;
        }
        Guid Number(uint value)
        {
            var stand = Value("Float", Guid.Empty, $"emitter:{value}");
            stand = stand with { Parameters = [new("value", "float", System.Text.Json.JsonSerializer.SerializeToElement((double)value))] };
            if (nodes.All(node => node.Id != stand.Id)) nodes.Add(stand);
            return stand.Id;
        }
        Guid Matrix(string uniform)
        {
            var definition = GraphNodeDefinition.Find(new("MatrixCompose"))!;
            var matrix = Value("FloatX4", Guid.Empty, "emitter:" + uniform) with { Kind = definition.Kind, Name = definition.Name, PortType = definition.PortType, PortCategory = definition.PortCategory, Parameters = null };
            nodes.Add(matrix);
            foreach (var (row, index) in ParticleAbi.MatrixRows[uniform].Select((row, index) => (row, index)))
                edges.Add(new(Read(row, "FloatX4", GpuType.Float4), matrix.Id, $"row{index}"));
            return matrix.Id;
        }
        foreach (var edge in graph.Connections)
        {
            if (!inputs.Contains(edge.SourceNodeId)) { edges.Add(edge); continue; }
            var port = edge.SourcePortId ?? "matrix";
            if (!made.TryGetValue(port, out var source))
                made[port] = source = port switch
                {
                    "matrix" => Matrix("emitterMatrix"),
                    "deltaMatrix" => Matrix("emitterDeltaMatrix"),
                    "time" => Read("time", "Float", GpuType.Float),
                    "seed" => Number(program.Seed ?? 1),
                    "capacity" => Number(program.Capacity),
                    _ => throw new InvalidDataException($"Emitter Input has no '{port}' in a GPU kernel.")
                };
            edges.Add(edge with { SourceNodeId = source, SourcePortId = port is "matrix" or "deltaMatrix" ? "value" : null });
        }
        return graph with { Nodes = nodes, Connections = edges };
    }

    /// <summary>The nodes that one of <paramref name="ends"/> needs.</summary>
    private static GraphSnapshot Read(GraphSnapshot graph, IEnumerable<Guid> ends)
    {
        var incoming = graph.Connections.ToLookup(edge => edge.TargetNodeId, edge => edge.SourceNodeId);
        var read = new HashSet<Guid>();
        var waiting = new Stack<Guid>(ends);
        while (waiting.TryPop(out var id))
            if (read.Add(id)) foreach (var source in incoming[id]) waiting.Push(source);
        return graph with { Nodes = graph.Nodes.Where(node => read.Contains(node.Id)).ToArray(), Connections = graph.Connections.Where(edge => read.Contains(edge.TargetNodeId)).ToArray() };
    }

    private static GraphNodeSnapshot Value(string portType, Guid group, string role)
    {
        var definition = GraphNodeDefinition.All.Single(item => item.Namespace == "LiberaFx" && item.TypeName == portType);
        return new GraphNodeSnapshot(new Guid(SHA256.HashData(Encoding.UTF8.GetBytes($"LiberaFx.GpuKernelGroup.v1:{group:D}:{role}")).AsSpan(0, 16), true),
            definition.Kind, definition.Name, 0, 0, definition.PortType, definition.PortCategory,
            Parameters: definition.Parameters.Where(item => item.Id == "value").Select(item => new NodeParameterSnapshot(item.Id, item.Type, item.DefaultValue.Clone())).ToArray());
    }

    /// <summary>
    /// The program with every pin that the groups have now: a card has all its inputs, and each output is a Group Output. A pin that is
    /// gone stays while a wire uses it, so the wire is not lost without a word.
    /// </summary>
    public static GpuEditorState WithPins(GpuEditorState state, GraphSnapshot? child) => state.IsFluid || !GpuGroupCards.HasAny(state.Program) ? state :
        state with { Program = state.Program with { Kernels = state.Program.Kernels.Select(kernel => GpuGroupCards.HasAny(kernel) ? WithPins(kernel, child) : kernel).ToList() } };

    private static KernelGraph WithPins(KernelGraph kernel, GraphSnapshot? child)
    {
        var cards = GpuGroupCards.Cards(kernel).ToDictionary(item => item.Card.Id, item => (item.Card, Group: child?.Nodes.FirstOrDefault(node => node.Id == item.Group && IsGroup(node))), StringComparer.Ordinal);
        var nodes = new List<GpuNode>();
        foreach (var node in kernel.Nodes)
        {
            if (node.Op == GpuOp.GroupOutput && cards.ContainsKey(node.Inputs.FirstOrDefault() ?? "")) continue; // after its card
            if (!cards.TryGetValue(node.Id, out var item)) { nodes.Add(node); continue; }
            var wires = (node.GroupPins ?? []).Zip(node.Inputs).ToDictionary(pair => pair.First, pair => pair.Second, StringComparer.Ordinal);
            var outputs = kernel.Nodes.Where(one => one.Op == GpuOp.GroupOutput && one.Inputs.FirstOrDefault() == node.Id).ToArray();
            if (item.Group is not { } group) { nodes.Add(node); nodes.AddRange(outputs); continue; }
            var pins = Inputs(group).Select(port => port.Id).ToList();
            pins.AddRange(wires.Where(wire => wire.Value.Length > 0 && !pins.Contains(wire.Key)).Select(wire => wire.Key).ToArray());
            nodes.Add(node with { GroupPins = pins, Inputs = pins.Select(pin => wires.GetValueOrDefault(pin, "")).ToList() });
            var ports = Outputs(group);
            nodes.AddRange(ports.Select(port => (outputs.FirstOrDefault(one => one.Attribute == port.Id) ??
                new GpuNode { Id = node.Id + "." + port.Id, Op = GpuOp.GroupOutput, Attribute = port.Id, Inputs = [node.Id] }) with { Type = Type(port.PortType)!.Value }));
            nodes.AddRange(outputs.Where(one => ports.All(port => port.Id != one.Attribute) && IsRead(kernel, one.Id)));
        }
        return kernel with { Nodes = nodes };
    }

    /// <summary>The graph of a GPU Particle without the groups that no card shows any more.</summary>
    internal static GraphSnapshot Synchronize(GraphSnapshot child, GpuProgram program)
    {
        if (!child.Nodes.Any(IsGroup)) return child;
        var shown = program.Kernels.SelectMany(GpuGroupCards.Cards).Select(item => item.Group).ToHashSet();
        return child.Nodes.All(node => !IsGroup(node) || shown.Contains(node.Id)) ? child : child with { Nodes = child.Nodes.Where(node => !IsGroup(node) || shown.Contains(node.Id)).ToArray() };
    }

    /// <summary>The program of a copied GPU Particle: the cards show the copied groups, by the copied pins.</summary>
    internal static GpuProgram MapGroups(GpuProgram program, IReadOnlyDictionary<Guid, Guid> ids)
    {
        if (!GpuGroupCards.HasAny(program)) return program;
        string? Pin(string? pin) => pin is { Length: > 2 } && Guid.TryParseExact(pin[2..], "N", out var id) && ids.TryGetValue(id, out var copy) ? pin[..2] + copy.ToString("N") : pin;
        return program with { Kernels = program.Kernels.Select(kernel => !GpuGroupCards.HasAny(kernel) ? kernel : kernel with { Nodes = kernel.Nodes.Select(node =>
            GpuGroupCards.GroupOf(node) is { } group ? node with { Attribute = (ids.TryGetValue(group, out var copy) ? copy : group).ToString("D"), GroupPins = node.GroupPins?.Select(pin => Pin(pin)!).ToList() } :
            node.Op == GpuOp.GroupOutput ? node with { Attribute = Pin(node.Attribute) } : node).ToList() }).ToList() };
    }

    /// <summary>
    /// A GPU Particle whose groups were replaced by another revision of their asset: the wires of its cards follow to the new pins.
    /// <paramref name="map"/> gets the group, the old pin and whether it is an output; a pin without a new one stays, and compiling names it.
    /// </summary>
    internal static GraphNodeSnapshot MapPins(GraphNodeSnapshot node, Func<Guid, string, bool, string?> map)
    {
        if (node.Kind != GpuParticleEditorService.Kind || node.ChildGraph?.Nodes.Any(IsGroup) != true) return node;
        var state = GpuParticleEditorService.ReadState(node);
        if (!GpuGroupCards.HasAny(state.Program)) return node;
        KernelGraph Map(KernelGraph kernel)
        {
            var groups = GpuGroupCards.Cards(kernel).ToDictionary(item => item.Card.Id, item => item.Group, StringComparer.Ordinal);
            return kernel with { Nodes = kernel.Nodes.Select(item =>
                groups.TryGetValue(item.Id, out var group) && item.GroupPins is { } pins
                    ? item with { GroupPins = pins.Select((pin, index) => item.Inputs[index].Length > 0 ? map(group, pin, false) ?? pin : pin).ToList() } :
                item.Op == GpuOp.GroupOutput && groups.TryGetValue(item.Inputs[0], out var owner) && IsRead(kernel, item.Id)
                    ? item with { Attribute = map(owner, item.Attribute!, true) ?? item.Attribute } : item).ToList() };
        }
        return GpuParticleEditorService.WithState(node, state with { Program = state.Program with { Kernels = state.Program.Kernels.Select(Map).ToList() } });
    }
}
