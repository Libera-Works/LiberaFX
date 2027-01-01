using System.Globalization;
using System.Text.Json;
using LiberaFx.Models.Graph;

namespace LiberaFx.Converter.Language;

/// <summary>One number of a vector: its own formula, or a plain number.</summary>
internal readonly record struct FormulaPart(string? Text, double Number)
{
    /// <summary>What stands for it in the formula of the whole vector.</summary>
    public string Written => Text ?? Number.ToString("R", CultureInfo.InvariantCulture);
}

/// <summary>
/// #621: a formula in the field of a value, and the ones in the boxes of its numbers. <c>vector3(time(), 1, 0)</c> is a formula in the first box beside two numbers: nothing
/// else says that, so the two ways to write it are one.
/// </summary>
internal static class FormulaText
{
    // The pins of Compose Vector2, Vector3 and Vector4.
    private static readonly string[] Lanes = ["xy", "xyz", "rgba"];

    public static int Width(string type) => type switch { "vector2" => 2, "vector3" => 3, "vector4" => 4, _ => 1 };
    public static string Lane(int width, int index) => Lanes[width - 2][index].ToString();

    public static string Whole(IReadOnlyList<FormulaPart> parts) => $"vector{parts.Count}({string.Join(", ", parts.Select(part => part.Written))})";

    /// <summary>The boxes of a formula; null when it is not made of one part for each number. Throws <see cref="LineSyntaxException"/>.</summary>
    public static FormulaPart[]? Parts(string text, int width)
    {
        if (width < 2) return null;
        var expression = Read(text);
        if (expression.Result is not WireOperand { Pin: null } result) return Tuple(expression.Result, width);
        var lines = expression.Lines.ToDictionary(line => line.Name!);
        if (!lines.TryGetValue(result.Name, out var line) || line.Form != LineForm.Call || line.Word != "vector" + width) return null;
        var parts = new FormulaPart[width];
        var index = 0;
        foreach (var argument in line.Arguments)
        {
            var lane = argument.Pin is null ? index++ : argument.Pin.Length == 1 ? Lanes[width - 2].IndexOf(argument.Pin[0]) : -1;
            if (lane < 0 || lane >= width) return null;
            if (argument.Value is LiteralOperand { Kind: LiteralKind.Number } number) parts[lane] = new(null, double.Parse(number.Json, CultureInfo.InvariantCulture));
            else if (argument.Value is WireOperand) parts[lane] = new(EffectExpression.Write(argument.Value, wire => lines.GetValueOrDefault(wire.Name)), 0);
            else return null;
        }
        return parts;
    }

    private static FormulaPart[]? Tuple(Operand value, int width) => value is LiteralOperand { Kind: LiteralKind.Tuple } tuple && tuple.Count == width
        ? JsonSerializer.Deserialize<double[]>(tuple.Json)!.Select(number => new FormulaPart(null, number)).ToArray() : null;

    /// <summary>The value of a text that is only a number (or true, or a vector of numbers), for a field of this type; null for a real formula.</summary>
    public static JsonElement? Number(string text, string type)
    {
        if (Parts(text, Width(type)) is { } parts) return parts.All(part => part.Text is null) ? JsonSerializer.SerializeToElement(parts.Select(part => part.Number)) : null;
        if (Read(text).Result is not LiteralOperand literal) return null;
        using var json = JsonDocument.Parse(literal.Kind is LiteralKind.Number or LiteralKind.Bool or LiteralKind.Tuple ? literal.Json : "null");
        var value = json.RootElement.Clone();
        return NodeParameter.IsValidValue(type, value) ? value : null;
    }

    // Names that no line can have.
    private static EffectExpression Read(string text) => EffectExpression.Read(text, index => "\0" + index);
}

/// <summary>
/// #621: a constant card (Vector3, Scalar …) with a formula. It has no input that the formula could go to, so the card becomes the node that has one: with a formula in one box
/// the vector is composed of its numbers, and with one in the whole field it is a value with a name. The card, its id and its wires stay, and numbers make it the constant again.
/// </summary>
internal static class ConstantFormula
{
    private const string ComposeOut = "value";

    /// <summary>A constant without inputs whose value a formula can take the place of.</summary>
    public static GraphNodeKind? Of(GraphNodeSnapshot node) => node.ConstantKind ?? (node.ReadsParameter is null && Is(node.Kind) ? node.Kind : null);
    public static bool Is(GraphNodeKind kind) => GraphNodeDefinition.Find(kind) is { InputPorts: null, Parameters: [{ Id: ParameterReads.Value } value] } && value.Type != "color" && ParameterReads.Constant(value.Type)?.Kind == kind;
    public static string TypeOf(GraphNodeKind constant) => GraphNodeDefinition.Find(constant)!.Parameters[0].Type;

    /// <summary>The numbers and formulas in the boxes of a card that is composed; null for another one.</summary>
    public static FormulaPart[]? Parts(GraphNodeSnapshot node, Func<string, string?> formula)
    {
        if (node.ConstantKind is not { } constant || node.Kind == NamedValues.Declaration) return null;
        var width = FormulaText.Width(TypeOf(constant));
        return [.. Enumerable.Range(0, width).Select(index => FormulaText.Lane(width, index)).Select(lane => new FormulaPart(formula(lane),
            node.Parameters?.FirstOrDefault(item => item.Id == lane)?.Value is { ValueKind: JsonValueKind.Number } number ? number.GetDouble() : 0))];
    }

    /// <summary>The graph with a plain value on the card again.</summary>
    public static GraphSnapshot WithNumber(GraphSnapshot graph, Guid id, JsonElement value)
    {
        var (bare, node, constant) = Bare(graph, id);
        var definition = GraphNodeDefinition.Find(constant)!;
        return Put(bare, node with
        {
            Kind = constant, PortType = definition.PortType, PortCategory = definition.PortCategory, IsPolymorphic = false, ConstantKind = null,
            Parameters = [new(ParameterReads.Value, definition.Parameters[0].Type, value.Clone())]
        }, null);
    }

    /// <summary>The graph with a formula on the card. Throws <see cref="LineSyntaxException"/> for a wrong one.</summary>
    public static GraphSnapshot WithFormula(GraphSnapshot graph, Guid id, string text, GraphNodeKind? owner, IReadOnlyDictionary<Guid, string>? names, OuterNames? outer = null)
    {
        var constant = Of(graph.Nodes.First(node => node.Id == id))!.Value;
        var type = TypeOf(constant);
        if (FormulaText.Number(text, type) is { } number) return WithNumber(graph, id, number);
        if (FormulaText.Parts(text, FormulaText.Width(type)) is not { } parts) return WithWhole(graph, id, text, owner, names, outer);
        try { return WithParts(graph, id, parts, owner, names, outer); }
        catch (LineSyntaxException)
        {
            // The mistake is in one part; said for the text as it was typed, its column is right.
            _ = WithWhole(graph, id, text, owner, names, outer);
            throw;
        }
    }

    public static GraphSnapshot WithParts(GraphSnapshot graph, Guid id, IReadOnlyList<FormulaPart> parts, GraphNodeKind? owner, IReadOnlyDictionary<Guid, string>? names, OuterNames? outer = null)
    {
        if (parts.All(part => part.Text is null)) return WithNumber(graph, id, JsonSerializer.SerializeToElement(parts.Select(part => part.Number)));
        var (bare, node, constant) = Bare(graph, id);
        var definition = GraphNodeDefinition.Find(new("ComposeVector" + parts.Count))!;
        var result = Put(bare, node with
        {
            Kind = definition.Kind, PortType = definition.PortType, PortCategory = definition.PortCategory, IsPolymorphic = false, ConstantKind = constant,
            Parameters = [.. parts.Select((part, index) => new NodeParameterSnapshot(FormulaText.Lane(parts.Count, index), "float", JsonSerializer.SerializeToElement(part.Number)))]
        }, ComposeOut);
        for (var index = 0; index < parts.Count; index++)
            if (parts[index].Text is { } text) result = With(result, id, FormulaText.Lane(parts.Count, index), text, owner, names, outer);
        return result;
    }

    private static GraphSnapshot WithWhole(GraphSnapshot graph, Guid id, string text, GraphNodeKind? owner, IReadOnlyDictionary<Guid, string>? names, OuterNames? outer)
    {
        var (bare, node, constant) = Bare(graph, id);
        var definition = GraphNodeDefinition.Find(NamedValues.Declaration)!;
        var taken = bare.Nodes.Where(item => item.Id != id && item.Kind == NamedValues.Declaration).Select(item => LineNames.Parameter(item, NamedValues.Name)).ToHashSet();
        var name = node.Name;
        for (var next = 2; taken.Contains(name); next++) name = node.Name + " " + next;
        var result = Put(bare, node with
        {
            Kind = definition.Kind, PortType = definition.PortType, PortCategory = definition.PortCategory, IsPolymorphic = GraphPolymorphism.TryFamily(definition.Kind, out _),
            ConstantKind = constant, Parameters = [new(NamedValues.Name, "string", JsonSerializer.SerializeToElement(name))]
        }, NamedValues.Out);
        result = With(result, id, NamedValues.In, text, owner, names, outer);
        var wanted = GraphNodeDefinition.Find(constant)!.PortType;
        var given = GraphPolymorphism.Resolve(result, outer)[id].GetOutputPortType(NamedValues.Out);
        return given == wanted ? result
            : throw LineParser.Error(1, $"This field takes {GraphNodeDefinition.DisplayPortType(wanted)}, and the formula gives {GraphNodeDefinition.DisplayPortType(given ?? "")}.");
    }

    private static GraphSnapshot With(GraphSnapshot graph, Guid id, string port, string text, GraphNodeKind? owner, IReadOnlyDictionary<Guid, string>? names, OuterNames? outer)
    {
        var made = ExpressionNodes.ToNodes(graph, id, port, text, owner, names, outer);
        return graph with { Nodes = [.. graph.Nodes, .. made.Nodes], Connections = [.. graph.Connections, .. made.Wires] };
    }

    // The graph without the formulas of the card and what they were calculated from.
    private static (GraphSnapshot Graph, GraphNodeSnapshot Node, GraphNodeKind Constant) Bare(GraphSnapshot graph, Guid id)
    {
        var node = graph.Nodes.First(item => item.Id == id);
        var constant = Of(node) ?? throw new InvalidOperationException($"'{node.Name}' is no constant.");
        var gone = graph.Nodes.Where(item => item.ExpressionOwner?.NodeId == id).SelectMany(item => ExpressionNodes.CollectOwnedExpressionIds(graph.Nodes, id, item.ExpressionOwner!.PortId)).ToHashSet();
        return (graph with
        {
            Nodes = [.. graph.Nodes.Where(item => !gone.Contains(item.Id))],
            Connections = [.. graph.Connections.Where(wire => wire.TargetNodeId != id && !gone.Contains(wire.SourceNodeId) && !gone.Contains(wire.TargetNodeId))]
        }, node, constant);
    }

    private static GraphSnapshot Put(GraphSnapshot graph, GraphNodeSnapshot node, string? output) => graph with
    {
        Nodes = [.. graph.Nodes.Select(item => item.Id == node.Id ? node : item)],
        Connections = [.. graph.Connections.Select(wire => wire.SourceNodeId == node.Id ? wire with { SourcePortId = output } : wire)]
    };
}
