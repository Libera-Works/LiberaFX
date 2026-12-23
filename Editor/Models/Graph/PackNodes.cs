using System.Text.Json;
using LiberaFx.Converter.Gpu;

namespace LiberaFx.Models.Graph;

/// <summary>
/// #328: a project's node definition that is an operator of a node pack: the pack names it in <c>renderNodes</c>
/// (docs/design/node-pack-contract.md, section 1.2). Says which operator, whether the CPU can play it, and fits its ports to the inputs.
/// </summary>
public static class PackNodes
{
    public static PackNodeLink? Link(GraphNodeKind kind) => GraphNodeDefinition.Find(kind) is { } definition ? Link(definition) : null;

    /// <summary>The operator the node is; null for LIBERA FX's nodes and a project's own ones. Reads the packs only for a project's node.</summary>
    public static PackNodeLink? Link(GraphNodeDefinition definition) =>
        definition.Namespace == "LiberaFx" || UnknownNodes.IsUnknown(definition) ? null : ProjectNodePacks.Node(definition.QualifiedName);

    /// <summary>The places where the GPU computes. Everywhere else the CPU does.</summary>
    public static bool IsGpu(NodePlace place) => place is NodePlace.GpuSpawn or NodePlace.GpuUpdate or NodePlace.GpuRender;

    /// <summary>A project's node that runs C++ of the game when it is used at <paramref name="place"/>. The editor does not have that code.</summary>
    public static bool RunsGameCode(GraphNodeDefinition definition, NodePlace place)
    {
        if (definition.Runtime?.Kind != "custom" || definition.Namespace == "LiberaFx" || UnknownNodes.IsUnknown(definition)) return false;
        // On the GPU a pack's node is the operator, not its C++ version. A pack with a mistake has a message of its own.
        try { return Link(definition) is not { } link || !IsGpu(place) && CpuProblem(definition, link) is null; }
        catch (InvalidDataException) { return false; }
    }

    /// <summary>Why the CPU cannot play this node, with what to do about it; null when it can, or when the node is not a pack's.</summary>
    public static string? CpuProblem(GraphNodeDefinition definition)
    {
        try { return Link(definition) is { } link ? CpuProblem(definition, link) : null; }
        catch (InvalidDataException error) { return error.Message; } // two packs name the node
    }

    internal static string? CpuProblem(GraphNodeDefinition definition, PackNodeLink link)
    {
        var runs = definition.Runtime is not null;
        var file = Path.GetFileName(definition.SourceFile) ?? definition.QualifiedName;
        var pack = link.File;
        var id = definition.TypeId.ToString("D");
        if (link.IsFormulaOnCpu)
            return runs ? $"'{link.Name}' plays its formula on the CPU, but {file} also says that the node is C++ (\"runtime\"). Remove one of the two." : null;
        if (link.Operator.Cpu is { } type)
            return !type.Equals(id, StringComparison.OrdinalIgnoreCase)
                ? $"the C++ version of '{link.Name}' is the node type {type}, not this one ({id}). Give \"cpu\" in {pack} this node's \"typeId\"."
                : runs ? null : $"'{link.Name}' has a C++ version, but {file} has no \"runtime\". Add \"runtime\": {{ \"kind\": \"custom\", \"abiVersion\": 1, \"execution\": \"parameter\" }}.";
        var problem = $"'{link.Name}' is GPU only: its pack gives it no CPU version. Use it in a GPU Particle, or ";
        return problem + (runs ? $"add \"cpu\": \"{id}\" to the operator in {pack}, because {file} says that the node is C++."
            : link.Operator is { Lsl: null, Handler: false } ? $"add \"cpu\": \"graph\" to the operator in {pack} to play its formula on the CPU."
            : $"write a C++ version as a custom node and name its type id in \"cpu\" of the operator in {pack}.");
    }

    /// <summary>The input ports in the operator's order with their types, and the output. Throws when the node does not fit the operator.</summary>
    internal static (IReadOnlyList<(string Port, GpuType Type)> Inputs, (string Port, GpuType Type) Output) Ports(GraphNodeDefinition definition, PackNodeLink link)
    {
        InvalidDataException Wrong(string what) => new($"The node '{definition.QualifiedName}' ({Path.GetFileName(definition.SourceFile)}) does not fit '{link.Name}' in {link.File}: {what}");
        GpuType Type(string port, string? type) => (type ?? definition.PortType) switch
        {
            "Float" => GpuType.Float, "FloatX2" => GpuType.Float2, "FloatX3" => GpuType.Float3, "FloatX4" => GpuType.Float4,
            var other => throw Wrong($"its port '{port}' is {other}. An operator's node has Float, FloatX2, FloatX3 or FloatX4.")
        };
        var ports = definition.InputPorts ?? [];
        var names = link.Node.Inputs ?? [.. ports.Select(port => port.Id)];
        if (names.Distinct(StringComparer.Ordinal).Count() != names.Count || names.FirstOrDefault(name => ports.All(port => port.Id != name)) is not null)
            throw Wrong($"\"inputs\" must name different ones of its input ports: {string.Join(", ", ports.Select(port => port.Id))}.");
        if (ports.FirstOrDefault(port => !names.Contains(port.Id)) is { } unused) throw Wrong($"its input port '{unused.Id}' is not an input of the operator.");
        var (least, most) = (link.Operator.Descriptor.MinInputs, link.Operator.Descriptor.MaxInputs);
        if (names.Count < least || names.Count > most)
            throw Wrong($"it has {names.Count} input ports, and the operator takes {(least == most ? $"{most}" : $"{least} to {most}")}.");
        var inputs = names.Select(name => (name, Type(name, ports.First(port => port.Id == name).PortType))).ToArray();
        if (definition.OutputPorts is not [{ } single]) throw Wrong("it needs one output port.");
        var output = Type(single.Id, single.PortType);
        var result = link.Result([.. inputs.Select(input => input.Item2)]);
        if (result != output)
            throw Wrong($"with {string.Join(", ", inputs.Select(input => $"{input.name} = {input.Item2}"))} the operator gives {result?.ToString() ?? "nothing"}, and the output port is {output}.");
        return (inputs, (single.Id, output));
    }

    /// <summary>What an input that nothing is wired to reads.</summary>
    internal static double[] Default(GraphNodeSnapshot node, GraphNodeDefinition definition, string port, int width)
    {
        var value = node.Parameters?.FirstOrDefault(parameter => parameter.Id == port)?.Value is { ValueKind: not JsonValueKind.Undefined } own ? own
            : definition.Parameters.FirstOrDefault(parameter => parameter.Id == port)?.DefaultValue;
        double[] numbers = value switch
        {
            { ValueKind: JsonValueKind.Number } one => [.. Enumerable.Repeat(one.GetDouble(), width)],
            { ValueKind: JsonValueKind.Array } many => [.. many.EnumerateArray().Select(item => item.GetDouble())],
            _ => new double[width]
        };
        return numbers.Length == width && numbers.All(double.IsFinite) ? numbers
            : throw new InvalidDataException($"'{node.Name}': '{port}' must be {width} finite number{(width == 1 ? "" : "s")}.");
    }
}
