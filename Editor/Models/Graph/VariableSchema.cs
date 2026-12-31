using System.Text.Json;
using LiberaFx.Converter.Ir;

namespace LiberaFx.Models.Graph;

/// <summary>
/// #359 variables (docs/design/variables.md): Variable declares a value that a particle remembers, Read Variable and Set
/// Variable name one of the Variable cards of their own graph. The two keep the variable's type beside its name, because a
/// node's pins depend on its own parameters only; the editor keeps it right and <see cref="Require"/> checks it.
/// </summary>
public static class VariableSchema
{
    public const string DeclarationKind = "Variable", ReadKind = "ReadVariable", SetKind = "SetVariable";
    public const string Name = "name", Type = "type", Initial = "initial", Value = "value";
    /// <summary>The port types a variable can have.</summary>
    public static readonly string[] Types = ["Float", "FloatX2", "FloatX3", "FloatX4", "Color", "Bool"];

    public static bool IsDeclaration(GraphNodeKind kind) => kind.Value == DeclarationKind;
    public static bool IsRead(GraphNodeKind kind) => kind.Value == ReadKind;
    public static bool IsSet(GraphNodeKind kind) => kind.Value == SetKind;
    public static bool IsUse(GraphNodeKind kind) => IsRead(kind) || IsSet(kind);
    /// <summary>The logical nodes a variable outside a particle stage becomes (Converter/Cpu/VariableLowering.cs).</summary>
    public static bool IsRuntimeValue(GraphNodeKind kind) => kind.Value == "VariableRuntimeValue";
    public static bool IsRuntimeSet(GraphNodeKind kind) => kind.Value == "VariableRuntimeSet";
    public static bool IsRuntime(GraphNodeKind kind) => IsRuntimeValue(kind) || IsRuntimeSet(kind);
    public static bool Is(GraphNodeKind kind) => IsDeclaration(kind) || IsUse(kind);

    public static string NameOf(IReadOnlyList<NodeParameterSnapshot>? parameters, GraphNodeKind kind) =>
        parameters?.FirstOrDefault(parameter => parameter.Id == Name)?.Value is { ValueKind: JsonValueKind.String } value
            ? value.GetString()!.Trim() : IsDeclaration(kind) ? "Variable" : "";

    public static string TypeOf(IReadOnlyList<NodeParameterSnapshot>? parameters) =>
        parameters?.FirstOrDefault(parameter => parameter.Id == Type)?.Value is { ValueKind: JsonValueKind.String } value &&
        Types.Contains(value.GetString()) ? value.GetString()! : "Float";

    // As the Type choices of the card (Assets/Nodes/Variable.json).
    internal static string TypeName(string type) => type.StartsWith("FloatX", StringComparison.Ordinal) ? "Vector " + type[^1] : type;

    /// <summary>Numbers per particle; a Bool is the number 0 or 1.</summary>
    public static int Width(string type) => type switch { "FloatX2" => 2, "FloatX3" => 3, "FloatX4" or "Color" => 4, _ => 1 };

    /// <summary>The bytes one particle needs: <see cref="Width"/> numbers of 4 bytes.</summary>
    public static int Bytes(string type) => Width(type) * sizeof(float);

    public static string ParameterType(string type) => type switch
    {
        "FloatX2" => "vector2", "FloatX3" => "vector3", "FloatX4" => "vector4", "Color" => "color", "Bool" => "bool", _ => "float"
    };

    private static JsonElement Default(string type) => type switch
    {
        "Bool" => JsonSerializer.SerializeToElement(false),
        "Color" => JsonSerializer.SerializeToElement(new[] { 1d, 1, 1, 1 }),
        "Float" => JsonSerializer.SerializeToElement(0d),
        _ => JsonSerializer.SerializeToElement(new double[Width(type)])
    };

    /// <summary>The initial value, or the number on the Value pin of a Set, as numbers.</summary>
    public static double[] Numbers(GraphNodeSnapshot node, string parameter)
    {
        var type = TypeOf(node.Parameters);
        var value = node.Parameters?.FirstOrDefault(item => item.Id == parameter && item.Type == ParameterType(type))?.Value ?? Default(type);
        return value.ValueKind switch
        {
            JsonValueKind.True => [1],
            JsonValueKind.False => [0],
            JsonValueKind.Number => [value.GetDouble()],
            _ => value.EnumerateArray().Select(item => item.GetDouble()).ToArray()
        };
    }

    public static string SchemaKey(IReadOnlyList<NodeParameterSnapshot>? parameters) => TypeOf(parameters);

    public static GraphNodeDefinition Effective(GraphNodeDefinition definition, IReadOnlyList<NodeParameterSnapshot>? parameters)
    {
        return Is(definition.Kind) ? WithType(definition, TypeOf(parameters)) : definition;
    }

    /// <summary>A card made for Float, with its value pins and value in another type.</summary>
    internal static GraphNodeDefinition WithType(GraphNodeDefinition definition, string type) => type == "Float" ? definition
        : Typed.GetOrCreateValue(definition).GetOrAdd(type, static (type, definition) => Retype(definition, type), definition);

    // One definition object per type: the editor compares them to see whether a card changed.
    private static readonly System.Runtime.CompilerServices.ConditionalWeakTable<GraphNodeDefinition,
        System.Collections.Concurrent.ConcurrentDictionary<string, GraphNodeDefinition>> Typed = new();

    private static GraphNodeDefinition Retype(GraphNodeDefinition definition, string type) =>
        definition with
        {
            PortType = definition.PortCategory == GraphPortCategory.Signal ? definition.PortType : type,
            InputPorts = definition.InputPorts?.Select(port => port.Id == Value ? port with { PortType = type } : port).ToArray(),
            OutputPorts = definition.OutputPorts?.Select(port => port.Id == Value ? port with { PortType = type } : port).ToArray(),
            Parameters = definition.Parameters.Select(parameter => parameter.Id is Initial or Value
                ? parameter with { Type = ParameterType(type), DefaultValue = Default(type) } : parameter).ToArray()
        };

    /// <summary>The parameters with another name or type; a value of the old type goes, since it is no value of the new one.</summary>
    public static IReadOnlyList<NodeParameterSnapshot> With(IReadOnlyList<NodeParameterSnapshot>? parameters, string name, string type) =>
    [
        .. (parameters ?? []).Where(parameter => parameter.Id is not (Name or Type) &&
            (parameter.Id is not (Initial or Value) || parameter.Type == ParameterType(type))),
        new(Name, "string", JsonSerializer.SerializeToElement(name)), new(Type, "string", JsonSerializer.SerializeToElement(type))
    ];

    /// <summary>A name no Variable card has yet: "Variable", "Variable 2", …</summary>
    public static string FreeName(IEnumerable<string> taken)
    {
        var names = taken.ToHashSet(StringComparer.Ordinal);
        for (var number = 1; ; ++number)
            if ((number == 1 ? "Variable" : $"Variable {number}") is var name && !names.Contains(name)) return name;
    }

    /// <summary>The variables of one graph, not of the graphs in it.</summary>
    internal static IReadOnlyList<IrVariable<GraphNodeSnapshot>> Of(GraphSnapshot graph) => IrVariables.Of(graph.Nodes, node =>
        !Is(node.Kind) ? null : NameOf(node.Parameters, node.Kind) is var name && IsDeclaration(node.Kind)
            ? new(IrVariableCardKind.Declares, name, Initial: Numbers(node, Initial))
            : IsSet(node.Kind) ? new(IrVariableCardKind.Sets, name, graph.Connections.Any(edge => edge.TargetNodeId == node.Id && edge.TargetPortId == "signal"))
            : new(IrVariableCardKind.Reads, name, graph.Connections.Any(edge => edge.SourceNodeId == node.Id && edge.SourcePortId == Value)));

    /// <summary>Compile check: names are unique in their graph, and every Read and Set names a variable of its own graph.</summary>
    public static void Require(GraphSnapshot root) => Require(root, root, []);

    private static void Require(GraphSnapshot root, GraphSnapshot graph, IReadOnlyList<Guid> path)
    {
        var declared = new Dictionary<string, GraphNodeSnapshot>(StringComparer.Ordinal);
        InvalidDataException Error(GraphNodeSnapshot node, string message) =>
            NodeAvailability.NodeError($"{message} Node {node.Id:D} in '{NodeAvailability.OwnerNames(root, path)}'.", node.Id, path);
        foreach (var node in graph.Nodes.Where(node => IsDeclaration(node.Kind)))
        {
            var name = NameOf(node.Parameters, node.Kind);
            if (name.Length == 0) throw Error(node, "A Variable needs a name.");
            if (!declared.TryAdd(name, node)) throw Error(node, $"Two Variable cards of one graph are named '{name}'. Give one another name.");
            if (Numbers(node, Initial).Any(number => !double.IsFinite(number))) throw Error(node, $"The initial value of the variable '{name}' is not a finite number.");
        }
        foreach (var node in graph.Nodes.Where(node => IsUse(node.Kind)))
        {
            var name = NameOf(node.Parameters, node.Kind);
            if (name.Length == 0) throw Error(node, $"'{node.Name}' names no variable. Choose one of the Variable cards of its graph.");
            if (!declared.TryGetValue(name, out var declaration))
                throw Error(node, Declares(root, name)
                    ? $"The variable '{name}' belongs to another graph. To read a value in another place, use an attribute."
                    : $"There is no variable '{name}' in this graph. Add a Variable card with that name.");
            if (TypeOf(declaration.Parameters) != TypeOf(node.Parameters))
                throw Error(node, $"The variable '{name}' is {TypeName(TypeOf(declaration.Parameters))}, but '{node.Name}' " +
                    $"was made for {TypeName(TypeOf(node.Parameters))}. Choose the variable again.");
        }
        foreach (var node in graph.Nodes)
            if (node.ChildGraph is { } child) Require(root, child, [.. path, node.Id]);
    }

    private static bool Declares(GraphSnapshot graph, string name) => graph.Nodes.Any(node =>
        IsDeclaration(node.Kind) && NameOf(node.Parameters, node.Kind) == name || node.ChildGraph is { } child && Declares(child, name));
}
