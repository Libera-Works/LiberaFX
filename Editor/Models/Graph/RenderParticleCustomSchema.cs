using System.Text.Json;
using LiberaFx.Converter.Gpu;
using LiberaFx.Services.Gpu;

namespace LiberaFx.Models.Graph;

/// <summary>
/// Render Particle Custom reads a named attribute of its CPU (#359) or GPU (#225) particle and its Value pin has that attribute's type. The type is kept in the node beside the name,
/// because a node's pins depend on its own parameters only; <see cref="Synchronize"/> keeps it right.
/// </summary>
public static class RenderParticleCustomSchema
{
    /// <summary>A number of the attribute in a compiled CPU graph (ParticleAttributeLowering). Never in a document.</summary>
    public const string Slot = "slot";
    public const string Attribute = "attribute", Type = "type";
    /// <summary>What an older preview saved: a slot number instead of a name.</summary>
    public const string OldNumber = "A project saved by an older preview has a number here: choose the attribute by its name.";

    public static bool Is(GraphNodeKind kind) => kind.Value == RenderGraphSchema.ParticleCustomKind;

    public static string Name(IReadOnlyList<NodeParameterSnapshot>? parameters) => Text(parameters, Attribute);

    public static GpuType TypeOf(IReadOnlyList<NodeParameterSnapshot>? parameters) =>
        Enum.TryParse<GpuType>(Text(parameters, Type), out var type) && PortType(type) is not null ? type : GpuType.Float;

    /// <summary>The pin type of an attribute: its own, and a Float of 1 or 0 for a Bool (no node of a GPU Render Graph takes a Bool). Null
    /// for whole numbers, which the GPU evaluator cannot turn into a Float.</summary>
    public static string? PortType(GpuType type) => type switch
    {
        GpuType.Float => "Float", GpuType.Float2 => "FloatX2", GpuType.Float3 => "FloatX3", GpuType.Float4 => "FloatX4",
        GpuType.Bool => "Float",
        _ => null
    };

    /// <summary>The same for the type names of CPU particles (<see cref="ParticleAttribute"/>).</summary>
    public static string PortType(string cpuType) => cpuType == "Bool" ? "Float" : cpuType;

    // "Float" and "Bool" are the same words on CPU and GPU; "Float3" is a GPU type, "FloatX3" and "Color" are CPU types.
    public static string SchemaKey(IReadOnlyList<NodeParameterSnapshot>? parameters) =>
        VariableSchema.Types.Contains(Text(parameters, Type)) ? PortType(Text(parameters, Type)) : PortType(TypeOf(parameters))!;

    public static GraphNodeDefinition Effective(GraphNodeDefinition definition, IReadOnlyList<NodeParameterSnapshot>? parameters)
    {
        if (!Is(definition.Kind) || SchemaKey(parameters) is var type && type == definition.PortType) return definition;
        return definition with { PortType = type, OutputPorts = definition.OutputPorts?.Select(port => port with { PortType = type }).ToArray() };
    }

    /// <summary>The attributes of a GPU Particle that the node can read: the named ones, without whole numbers.</summary>
    public static IEnumerable<AttributeDeclaration> Choices(GpuProgram program) =>
        program.Attributes.Where(attribute => IsNamed(attribute.Id) && PortType(attribute.Type) is not null);

    /// <summary>Custom0 to Custom2 are still in the fixed list, but an author uses them as named attributes.</summary>
    public static bool IsNamed(string id) => !ParticleAbi.IsBuiltinAttribute(id) || id is "Custom0" or "Custom1" or "Custom2";

    public static IReadOnlyList<NodeParameterSnapshot> Choose(IReadOnlyList<NodeParameterSnapshot>? parameters, string name, GpuType type) =>
    [
        .. (parameters ?? []).Where(parameter => parameter.Id is not (Slot or Attribute or Type)),
        new(Attribute, "string", JsonSerializer.SerializeToElement(name)), new(Type, "string", JsonSerializer.SerializeToElement(type.ToString()))
    ];

    /// <summary>
    /// The renderer graphs of a GPU Particle after an edit of its program: a node follows its attribute's new name
    /// (<paramref name="before"/> has the old one) and type; the wires of a pin whose type changed go. Returns the same graph when nothing changes.
    /// </summary>
    public static GraphSnapshot Synchronize(GraphSnapshot child, GpuProgram program, GpuProgram? before = null)
    {
        var declared = program.Attributes.GroupBy(attribute => attribute.Id, StringComparer.Ordinal)
            .ToDictionary(group => group.Key, group => group.First(), StringComparer.Ordinal);
        var renamed = new Dictionary<string, string>(StringComparer.Ordinal);
        foreach (var old in before?.Attributes ?? [])
            if (!declared.ContainsKey(old.Id) && program.Attributes.FirstOrDefault(item => ParticleAbi.AttributeKey(item) == ParticleAbi.AttributeKey(old)) is { } now)
                renamed[old.Id] = now.Id;
        GraphSnapshot Visit(GraphSnapshot graph)
        {
            GraphNodeSnapshot[]? nodes = null;
            var retyped = new HashSet<Guid>();
            for (var index = 0; index < graph.Nodes.Count; ++index)
            {
                var node = graph.Nodes[index];
                var next = node;
                if (Is(node.Kind))
                {
                    var name = Name(node.Parameters);
                    var current = renamed.GetValueOrDefault(name, name);
                    if (declared.TryGetValue(current, out var attribute) && PortType(attribute.Type) is { } type &&
                        (current != name || attribute.Type != TypeOf(node.Parameters)))
                    {
                        next = node with { Parameters = Choose(node.Parameters, current, attribute.Type) };
                        if (type != PortType(TypeOf(node.Parameters))) retyped.Add(node.Id);
                    }
                }
                else if (node.ChildGraph is { } inner && Visit(inner) is var visited && !ReferenceEquals(visited, inner))
                    next = node with { ChildGraph = visited };
                if (ReferenceEquals(next, node)) continue;
                nodes ??= graph.Nodes.ToArray();
                nodes[index] = next;
            }
            return nodes is null ? graph : graph with
                { Nodes = nodes, Connections = retyped.Count == 0 ? graph.Connections : graph.Connections.Where(edge => !retyped.Contains(edge.SourceNodeId)).ToArray() };
        }
        return Visit(child);
    }

    /// <summary>The program of the GPU Particle whose renderer graph is open, or null.</summary>
    public static GpuProgram? Program(GraphSnapshot root, IReadOnlyList<Guid> path)
    {
        GraphNodeSnapshot? particle = null;
        GraphSnapshot? graph = root;
        foreach (var id in path)
        {
            if (graph?.Nodes.FirstOrDefault(node => node.Id == id) is not { } owner) return null;
            if (GpuParticleEditorService.IsGpu(owner.Kind)) particle = owner;
            graph = owner.ChildGraph;
        }
        return particle is null || NodeAvailability.PlaceOf(root, path) != NodePlace.GpuRender ? null : GpuParticleEditorService.ReadState(particle).Program;
    }

    private static string Text(IReadOnlyList<NodeParameterSnapshot>? parameters, string id) =>
        parameters?.FirstOrDefault(parameter => parameter.Id == id)?.Value is { ValueKind: JsonValueKind.String } value ? value.GetString() ?? "" : "";
}
