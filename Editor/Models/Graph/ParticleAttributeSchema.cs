using System.Text.Json;

namespace LiberaFx.Models.Graph;

/// <summary>A custom attribute of a CPU particle. The type is one of <see cref="VariableSchema.Types"/>.</summary>
public sealed record ParticleAttribute(string Name, string Type);

/// <summary>
/// #359: the custom attributes of a CPU particle, chosen by name everywhere (docs/design/particle-attributes.md). The particle card
/// holds the list. Particle Stage Input, Particle Stage Output and Read Particle By ID hold a copy, and the cards that name one
/// attribute hold its type, because a node's pins depend on its own parameters only; <see cref="Synchronize"/> keeps them right and
/// Converter/Cpu/ParticleAttributeLowering.cs checks them.
/// </summary>
public static class ParticleAttributeSchema
{
    /// <summary>The list, on the particle card and on the stage cards.</summary>
    public const string List = "attributes";
    public const string ReadKind = "CpuParticleReadAttribute", SetKind = "CpuParticleSetAttribute";
    public const string Attribute = RenderParticleCustomSchema.Attribute, Type = RenderParticleCustomSchema.Type, Value = "value";
    /// <summary>Before the name in the id of a stage card's pin, and in a material link.</summary>
    public const string Prefix = "attribute:";
    /// <summary>Numbered Float pins "custom0", "custom1", ...: only in compiled graphs, and in projects of older previews.</summary>
    public const string NumberedCount = "customCount", NumberedPrefix = "custom";
    public const int MaxNameLength = 64;

    public static bool IsStageCard(GraphNodeKind kind) => kind.Value is "CpuParticleAttributesInput" or "CpuParticleAttributesOutput" or "CpuParticleReadById" ||
        CpuParticleSchema.Name(kind) is "CpuParticleAttributesInput" or "CpuParticleAttributesOutput" or "CpuParticleReadById";
    public static bool IsRead(GraphNodeKind kind) => CpuParticleSchema.Name(kind) == ReadKind;
    public static bool IsSet(GraphNodeKind kind) => CpuParticleSchema.Name(kind) == SetKind;
    /// <summary>Particle Custom Attribute and Set Particle Custom Attribute.</summary>
    public static bool IsUse(GraphNodeKind kind) => IsRead(kind) || IsSet(kind);

    public static IReadOnlyList<ParticleAttribute> Read(IReadOnlyList<NodeParameterSnapshot>? parameters)
    {
        if (parameters?.FirstOrDefault(parameter => parameter.Id == List)?.Value is not { ValueKind: JsonValueKind.String } value ||
            value.GetString() is not { Length: > 0 } text) return [];
        try { return JsonSerializer.Deserialize<ParticleAttribute[]>(text, JsonSerializerOptions.Web) ?? []; }
        catch (JsonException error) { throw new InvalidDataException("The list of custom attributes of a CPU particle cannot be read.", error); }
    }

    public static NodeParameterSnapshot Write(IReadOnlyList<ParticleAttribute> attributes) =>
        new(List, "string", JsonSerializer.SerializeToElement(attributes.Count == 0 ? "" : JsonSerializer.Serialize(attributes, JsonSerializerOptions.Web)));

    private static IReadOnlyList<NodeParameterSnapshot> With(IReadOnlyList<NodeParameterSnapshot>? parameters, NodeParameterSnapshot value) =>
        [.. (parameters ?? []).Where(parameter => parameter.Id != value.Id), value];

    /// <summary>What is wrong with a list, or null.</summary>
    public static string? Problem(IReadOnlyList<ParticleAttribute> attributes)
    {
        var names = new HashSet<string>(StringComparer.Ordinal);
        foreach (var (name, type) in attributes)
        {
            if (string.IsNullOrWhiteSpace(name) || name != name.Trim() || name.Length > MaxNameLength || name.Any(char.IsControl))
                return $"A custom attribute needs a name of 1 to {MaxNameLength} characters.";
            if (!names.Add(name)) return $"Two custom attributes are named '{name}'.";
            if (!VariableSchema.Types.Contains(type)) return $"The custom attribute '{name}' has the unknown type '{type}'.";
        }
        return null;
    }

    /// <summary>Where each attribute's numbers are among the particle's custom channels, in the order of the list; a Bool is the number 0 or 1.</summary>
    public static (IReadOnlyDictionary<string, (string Type, int Slot)> Places, int Count) Layout(IReadOnlyList<ParticleAttribute> attributes)
    {
        var places = new Dictionary<string, (string, int)>(StringComparer.Ordinal);
        var count = 0;
        foreach (var (name, type) in attributes)
        {
            places.Add(name, (type, count));
            count += VariableSchema.Width(type);
        }
        return (places, count);
    }

    public static string NameOf(IReadOnlyList<NodeParameterSnapshot>? parameters) => RenderParticleCustomSchema.Name(parameters);

    public static string TypeOf(IReadOnlyList<NodeParameterSnapshot>? parameters) =>
        VariableSchema.TypeOf(parameters); // the same parameter id and the same types

    public static string PinId(string name) => Prefix + name;

    /// <summary>The attribute a pin or a material link names, or null.</summary>
    public static string? NameIn(string? id) => id?.StartsWith(Prefix, StringComparison.Ordinal) == true ? id[Prefix.Length..] : null;

    /// <summary>The number in a numbered pin's id ("custom3"), or null.</summary>
    public static int? NumberIn(string? id) => id?.StartsWith(NumberedPrefix, StringComparison.Ordinal) == true &&
        int.TryParse(id.AsSpan(NumberedPrefix.Length), System.Globalization.NumberStyles.None, System.Globalization.CultureInfo.InvariantCulture, out var number) ? number : null;

    private static int Numbered(IReadOnlyList<NodeParameterSnapshot>? parameters) =>
        parameters?.FirstOrDefault(parameter => parameter.Id == NumberedCount)?.Value is { ValueKind: JsonValueKind.Number } value &&
        value.TryGetInt32(out var count) && count > 0 ? count : 0;

    public static string SchemaKey(GraphNodeKind kind, IReadOnlyList<NodeParameterSnapshot>? parameters) => IsUse(kind) ? TypeOf(parameters) :
        Numbered(parameters) + "|" + string.Join("|", Read(parameters).Select(attribute => attribute.Type + " " + attribute.Name));

    public static GraphNodeDefinition Effective(GraphNodeDefinition definition, IReadOnlyList<NodeParameterSnapshot>? parameters)
    {
        if (IsUse(definition.Kind)) return VariableSchema.WithType(definition, TypeOf(parameters));
        if (!IsStageCard(definition.Kind)) return definition;
        var pins = Read(parameters).Select(attribute => (Id: PinId(attribute.Name), attribute.Name, attribute.Type))
            .Concat(Enumerable.Range(0, Numbered(parameters)).Select(slot => (Id: NumberedPrefix + slot, Name: $"Custom {slot}", Type: "Float"))).ToArray();
        if (pins.Length == 0) return definition;
        return CpuParticleSchema.Name(definition.Kind) == "CpuParticleAttributesOutput"
            ? definition with { InputPorts = [.. definition.InputPorts ?? [], .. pins.Select(pin => new GraphInputPortDefinition(pin.Id, pin.Name, pin.Type, GraphPortCategory.Parameter))] }
            : definition with { OutputPorts = [.. definition.OutputPorts ?? [], .. pins.Select(pin => new GraphOutputPortDefinition(pin.Id, pin.Name, pin.Type, GraphPortCategory.Parameter))] };
    }

    /// <summary>The parameters of a card that names one attribute; a value of the old type goes, since it is no value of the new one.</summary>
    public static IReadOnlyList<NodeParameterSnapshot> Choose(IReadOnlyList<NodeParameterSnapshot>? parameters, string name, string type) =>
    [
        .. (parameters ?? []).Where(parameter => parameter.Id is not (Attribute or Type or RenderParticleCustomSchema.Slot) &&
            (parameter.Id != Value || parameter.Type == VariableSchema.ParameterType(type))),
        new(Attribute, "string", JsonSerializer.SerializeToElement(name)), new(Type, "string", JsonSerializer.SerializeToElement(type))
    ];

    /// <summary>A stage card with the list of its particle.</summary>
    public static IReadOnlyList<NodeParameterSnapshot>? WithList(IReadOnlyList<NodeParameterSnapshot>? parameters, IReadOnlyList<ParticleAttribute> attributes) =>
        attributes.Count == 0 && (parameters is null || parameters.All(parameter => parameter.Id != List)) ? parameters : With(parameters, Write(attributes));

    /// <summary>
    /// A CPU particle with another list: every card in its stages and renderers follows, with the wires that still fit.
    /// <paramref name="renamed"/> is the attribute that has another name now. Contents of library groups are left as they are.
    /// </summary>
    public static GraphNodeSnapshot Synchronize(GraphNodeSnapshot particle, IReadOnlyList<ParticleAttribute> attributes, (string Before, string Now)? renamed = null)
    {
        if (Problem(attributes) is { } problem) throw new ArgumentException(problem);
        var types = attributes.ToDictionary(attribute => attribute.Name, attribute => attribute.Type, StringComparer.Ordinal);
        string Current(string name) => renamed is { } change && change.Before == name ? change.Now : name;
        GraphNodeSnapshot Card(GraphNodeSnapshot node, HashSet<Guid> retyped)
        {
            if (IsStageCard(node.Kind)) return node with { Parameters = WithList(node.Parameters, attributes) };
            var render = RenderParticleCustomSchema.Is(node.Kind);
            if (render || IsUse(node.Kind))
            {
                var before = NameOf(node.Parameters);
                var name = Current(before);
                if (!types.TryGetValue(name, out var type) || name == before && type == TypeOf(node.Parameters)) return node;
                if (render ? RenderParticleCustomSchema.PortType(type) != RenderParticleCustomSchema.SchemaKey(node.Parameters) : type != TypeOf(node.Parameters)) retyped.Add(node.Id);
                return node with { Parameters = Choose(node.Parameters, name, type) };
            }
            if (renamed is not null && ParticleMaterialBindings.ReadAll(node.Parameters) is { Count: > 0 } links && links.Any(link => NameIn(link.Attribute) == renamed.Value.Before))
                return node with { Parameters = With(node.Parameters, new(ParticleMaterialBindings.ParameterId, "string", ParticleMaterialBindings.WriteAll(
                    [.. links.Select(link => NameIn(link.Attribute) is { } name ? link with { Attribute = PinId(Current(name)) } : link)]))) };
            return node;
        }
        GraphSnapshot Visit(GraphSnapshot graph)
        {
            var retyped = new HashSet<Guid>();
            var old = graph.Nodes.Where(node => IsStageCard(node.Kind)).ToDictionary(node => node.Id,
                node => Read(node.Parameters).ToDictionary(attribute => attribute.Name, attribute => attribute.Type, StringComparer.Ordinal));
            var nodes = graph.Nodes.Select(node => Card(node.ChildGraph is { } child && node.GroupAsset is null ? node with { ChildGraph = Visit(child) } : node, retyped)).ToArray();
            string? Pin(Guid card, string port) // the pin's id now, or null when the wire does not fit any more
            {
                if (!old.TryGetValue(card, out var had) || NameIn(port) is not { } name) return port;
                return types.TryGetValue(Current(name), out var type) && had.GetValueOrDefault(name) == type ? PinId(Current(name)) : null;
            }
            var edges = new List<GraphConnectionSnapshot>();
            foreach (var edge in graph.Connections)
            {
                var (source, target) = (Pin(edge.SourceNodeId, edge.SourcePortId ?? ""), Pin(edge.TargetNodeId, edge.TargetPortId ?? ""));
                if (source is null || target is null || retyped.Contains(edge.SourceNodeId) && edge.SourcePortId == Value || retyped.Contains(edge.TargetNodeId) && edge.TargetPortId == Value) continue;
                edges.Add(source == (edge.SourcePortId ?? "") && target == (edge.TargetPortId ?? "") ? edge
                    : edge with { SourcePortId = edge.SourcePortId is null ? null : source, TargetPortId = edge.TargetPortId is null ? null : target });
            }
            return graph with { Nodes = nodes, Connections = edges.ToArray() };
        }
        return particle with { Parameters = With(particle.Parameters, Write(attributes)), ChildGraph = particle.ChildGraph is { } inside ? Visit(inside) : null };
    }

    /// <summary>The CPU particle whose stage or renderer graph is open at <paramref name="path"/>, and the path to it; null outside one.</summary>
    public static (GraphNodeSnapshot Particle, IReadOnlyList<Guid> Path)? Around(GraphSnapshot root, IReadOnlyList<Guid> path)
    {
        (GraphNodeSnapshot, IReadOnlyList<Guid>)? found = null;
        GraphSnapshot? graph = root;
        for (var depth = 0; depth < path.Count; ++depth)
        {
            if (graph?.Nodes.FirstOrDefault(node => node.Id == path[depth]) is not { } owner) return null;
            if (CpuParticleSchema.IsContainer(owner.Kind)) found = (owner, [.. path.Take(depth + 1)]);
            graph = owner.ChildGraph;
        }
        return found;
    }

    /// <summary>Whether something in the stages writes the attribute; until then it is 0.</summary>
    public static bool IsWritten(GraphNodeSnapshot particle, string name)
    {
        bool Visit(GraphSnapshot graph) => graph.Connections.Any(edge => edge.TargetPortId == PinId(name)) ||
            graph.Nodes.Any(node => IsSet(node.Kind) && NameOf(node.Parameters) == name && graph.Connections.Any(edge => edge.TargetNodeId == node.Id && edge.TargetPortId == "signal") ||
                node.ChildGraph is { } child && Visit(child));
        return particle.ChildGraph is { } inside && Visit(inside);
    }
}
