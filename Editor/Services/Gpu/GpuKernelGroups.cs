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
public static class GpuKernelGroups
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

    private static bool IsGroup(GraphNodeSnapshot node) => node.Kind == GraphNodeKind.GraphGroup;

    /// <summary>The input pins of a group that a kernel can wire: numbers, vectors, colours and Bools.</summary>
    public static IReadOnlyList<GraphInputPortDefinition> Inputs(GraphNodeSnapshot group) => Effective(group).InputPorts!.Where(port => Type(port.PortType) is not null).ToArray();
    public static IReadOnlyList<GraphOutputPortDefinition> Outputs(GraphNodeSnapshot group) => Effective(group).OutputPorts!.Where(port => Type(port.PortType) is not null).ToArray();
    private static GraphNodeDefinition Effective(GraphNodeSnapshot group) => GroupBoundarySchema.Effective(GraphNodeDefinition.Find(GraphNodeKind.GraphGroup)!, group.ChildGraph);

    public static GpuType? Type(string? portType) => portType switch
    {
        "Float" => GpuType.Float, "FloatX2" => GpuType.Float2, "FloatX3" => GpuType.Float3, "FloatX4" or "Color" => GpuType.Float4, "Bool" => GpuType.Bool, _ => null
    };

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

    /// <summary>A GPU Particle whose program has the operators of its groups instead of their cards.</summary>
    public static GraphNodeSnapshot Expand(GraphNodeSnapshot particle)
    {
        if (particle.Kind != GpuParticleEditorService.Kind) return particle;
        var state = GpuParticleEditorService.ReadState(particle);
        if (!GpuGroupCards.HasAny(state.Program)) return particle;
        var program = Expand(particle, state.Program);
        return GpuParticleEditorService.WithState(particle, state with { Program = program }) with { ChildGraph = WithoutGroups(particle) };
    }

    private static GpuProgram Expand(GraphNodeSnapshot particle, GpuProgram program)
    {
        var problems = GpuCompiler.Validate(program).Where(problem => problem.Code == "Group").ToArray();
        if (problems.Length > 0) throw new GpuValidationException(problems);
        return program with { Kernels = program.Kernels.Select(kernel => GpuGroupCards.HasAny(kernel) ? Expand(particle, kernel) : kernel).ToList() };
    }

    private static KernelGraph Expand(GraphNodeSnapshot particle, KernelGraph kernel)
    {
        var types = kernel.Nodes.ToDictionary(node => node.Id, node => node.Type, StringComparer.Ordinal);
        var nodes = kernel.Nodes.Where(node => !GpuGroupCards.Is(node.Op)).ToList();
        var results = new Dictionary<string, string>(StringComparer.Ordinal);
        foreach (var (card, id) in GpuGroupCards.Cards(kernel))
        {
            var used = kernel.Nodes.Where(node => node.Op == GpuOp.GroupOutput && node.Inputs[0] == card.Id &&
                (kernel.Nodes.Any(reader => reader.Inputs.Contains(node.Id)) || kernel.Writes.Any(write => write.Value == node.Id))).ToArray();
            var group = particle.ChildGraph?.Nodes.FirstOrDefault(node => node.Id == id && IsGroup(node)) ??
                throw new InvalidDataException($"A card in the kernel '{kernel.Id}' of '{particle.Name}' shows a Graph Group that is gone. Delete the card.");
            if (used.Length == 0) continue;
            try { nodes.AddRange(Expand(group, card, used, types, Place(kernel), results)); }
            catch (InvalidDataException error) when (!NodeAvailability.TryGetNode(error, out _, out _))
            {
                throw new InvalidDataException($"Graph Group '{group.Name}' in the kernel '{kernel.Id}' of '{particle.Name}': {error.Message}", error);
            }
        }
        // An output pin of one group can feed another group.
        string Follow(string id) { while (results.TryGetValue(id, out var next)) id = next; return id; }
        return kernel with
        {
            Nodes = nodes.Select(node => node.Inputs.Any(results.ContainsKey) ? node with { Inputs = node.Inputs.Select(Follow).ToList() } : node).ToList(),
            Writes = kernel.Writes.Select(write => results.ContainsKey(write.Value) ? write with { Value = Follow(write.Value) } : write).ToList()
        };
    }

    private static IReadOnlyList<GpuNode> Expand(GraphNodeSnapshot group, GpuNode card, GpuNode[] used,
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
            if (type != Type(port.PortType) && !(type == GpuType.Float && Type(port.PortType) is GpuType.Float2 or GpuType.Float3 or GpuType.Float4))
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
        graph = Read(FixedChoiceLowering.Lower(graph with { Nodes = graph.Nodes.Where(node => node.Kind != GraphNodeKind.Comment).ToArray() }, running), sinks.Keys);
        graph = Read(GraphPolymorphism.Lower(ParticleRandomLowering.Lower(graph, place)), sinks.Keys);
        var (made, values) = GpuRenderGraph.TranslateKernelNodes(group, graph, $"__group_{card.Id}_", sources, sinks);
        foreach (var (output, stand) in ends) results[output] = values[stand];
        return made;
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
}
