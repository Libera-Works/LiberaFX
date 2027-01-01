using LiberaFx.Models.Graph;

namespace LiberaFx.Converter.Language;

/// <summary>
/// #612: the signs and words that only the text of a Code node has: <c>a &gt; b</c>, <c>not a</c>, <c>a and b</c>, <c>c ? a : b</c>. Each is a call of an ordinary node: Compare, Not, And, Or and Select.
/// This file knows both ways, so that reading and writing cannot differ.
/// </summary>
internal static class CodeSigns
{
    private const string Compare = "compare", Operation = "operation", Select = "select", Choose = "index";
    private static readonly (string Sign, string Choice)[] Comparisons = [("<", "Less"), ("<=", "LessOrEqual"), ("==", "Equal"), ("!=", "NotEqual"), (">=", "GreaterOrEqual"), (">", "Greater")];

    /// <summary>How tightly a sign binds: what has a higher number is calculated first. 0 for what is no sign.</summary>
    public static int Rank(string word) => word switch { "?" => 1, "or" => 2, "and" => 3, "not" => 4, "+" or "-" => 6, "*" or "/" => 7, _ => IsComparison(word) ? 5 : 0 };
    public static bool IsComparison(string word) => Comparisons.Any(item => item.Sign == word);

    /// <summary>The sign of a Compare card.</summary>
    public static string SignOf(GraphNodeSnapshot compare)
    {
        var said = compare.Parameters?.FirstOrDefault(item => item.Id == GraphLogicalSchema.OperationParameterId)?.Value;
        var choices = GraphNodeDefinition.Find(compare.Kind)!.Parameters.First(item => item.Id == GraphLogicalSchema.OperationParameterId) is var parameter && GraphEnumDefinition.TryGetTypeId(parameter.Type, out var type)
            ? GraphEnumDefinition.All[type].Values : throw new InvalidOperationException("Compare has no operation.");
        var value = (said ?? parameter.DefaultValue).GetInt64();
        return Comparisons.First(item => item.Choice == choices.First(choice => choice.Value == value).Name).Sign;
    }

    /// <summary>The call that a sign is, with its arguments in the order of the text.</summary>
    public static (string Word, List<LineArgument> Arguments) Call(string sign, int column, IReadOnlyList<Operand> values)
    {
        LineArgument Argument(string? pin, Operand value) => new(pin, value, value.Column);
        if (sign == "?") return (Select, [Argument(Choose, values[0]), Argument("in1", values[1]), Argument("in0", values[2])]);
        List<LineArgument> arguments = [.. values.Select((value, index) => Argument(IsComparison(sign) ? null : "in" + index, value))];
        if (!IsComparison(sign)) return (sign, arguments);
        arguments.Add(new(Operation, new LiteralOperand(LiteralKind.Choice, Comparisons.First(item => item.Sign == sign).Choice, 1, null, column), column));
        return (Compare, arguments);
    }

    /// <summary>A call as its sign, or the same line when no sign says all of it.</summary>
    /// <param name="isCondition">Whether a value is true or false: a Select by a number is no choice between two.</param>
    public static EffectLine Written(EffectLine line, Func<WireOperand, bool> isCondition)
    {
        if (line.Form != LineForm.Call || EffectCalls.Find(line.Word) is not { } definition) return line;
        EffectLine Sign(string sign, params LineArgument[] values) => line with { Form = LineForm.Infix, Word = sign, Arguments = [.. values.Select(item => item with { Pin = null })] };
        var pins = NodePins.Of(definition, null, static _ => null);
        var byPin = new Dictionary<string, LineArgument>(StringComparer.Ordinal);
        for (var index = 0; index < line.Arguments.Count; index++)
            if ((line.Arguments[index].Pin is { } pin ? pins.Input(pin) ?? Words.Raw(pin) : pins.Positional(index)) is not { } port || !byPin.TryAdd(port, line.Arguments[index])) return line;
        LineArgument? At(string pin) => byPin.GetValueOrDefault(pin);
        switch (definition.TypeName)
        {
            case "Not" when byPin.Count == 1 && At("in0") is { } only: return Sign("not", only);
            case "And" or "Or" when byPin.Count == 2 && At("in0") is { } first && At("in1") is { } second: return Sign(definition.TypeName == "And" ? "and" : "or", first, second);
            case "Select" when byPin.Count == 3 && At(Choose) is { Value: WireOperand asked } condition && isCondition(asked) && At("in1") is { } yes && At("in0") is { } no: return Sign("?", condition, yes, no);
            case "Compare" when At("a") is { } left && At("b") is { } right && byPin.Count == (At(Operation) is null ? 2 : 3):
                var choice = At(Operation)?.Value is LiteralOperand { Kind: LiteralKind.Choice } said ? said.Json : At(Operation) is null ? Comparisons[0].Choice : "";
                return Comparisons.FirstOrDefault(item => item.Choice == choice).Sign is { } sign ? Sign(sign, left, right) : line;
            default: return line;
        }
    }

    /// <summary>The same for the calculations of one text, where a line that was read knows whether it was a choice.</summary>
    public static EffectLine Written(EffectLine line) => Written(line, _ => line.IsChoice);

    /// <summary>The choices of a graph whose condition is a number, by the node.</summary>
    public static IReadOnlyList<Guid> WithoutCondition(GraphSnapshot graph, IReadOnlySet<Guid> choices)
    {
        try
        {
            var types = GraphPolymorphism.Resolve(graph);
            return [.. graph.Connections.Where(wire => wire.TargetPortId == Choose && choices.Contains(wire.TargetNodeId) && types[wire.SourceNodeId].GetOutputPortType(wire.SourcePortId) is { } type && type != "Bool").Select(wire => wire.TargetNodeId)];
        }
        // Something else is wrong with the types, and is said by itself.
        catch (Exception error) when (error is InvalidDataException or InvalidOperationException or ArgumentException or KeyNotFoundException) { return []; }
    }

    /// <summary>Whether the value of a node is true or false.</summary>
    public static Func<Guid, string?, bool> Conditions(GraphSnapshot graph)
    {
        try
        {
            var types = GraphPolymorphism.Resolve(graph);
            return (node, port) => types.GetValueOrDefault(node) is { } type && type.GetOutputPortType(port ?? type.OutputPorts?.FirstOrDefault()?.Id) == "Bool";
        }
        catch (Exception error) when (error is InvalidDataException or InvalidOperationException or ArgumentException or KeyNotFoundException) { return static (_, _) => false; }
    }
}
