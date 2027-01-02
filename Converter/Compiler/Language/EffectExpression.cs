using System.Text.Json;

namespace LiberaFx.Converter.Language;

/// <summary>
/// The expression of a number field, as <c>time() * 0.5 + 1</c> (#621). It is the language of the lines with calculations inside others, and it is
/// taken apart into such lines: each calculation is a line, so each is a node. No two become one, and nothing is calculated here.
/// </summary>
/// <param name="Lines">In the order in which they are calculated. Their names are made by the caller.</param>
/// <param name="Result">The value of the whole: the last line, or what stands alone (<c>speed</c>, <c>1.5</c>).</param>
internal sealed record EffectExpression(IReadOnlyList<EffectLine> Lines, Operand Result)
{
    /// <summary>Brackets and calls inside each other. A text from a file or an AI must not end the editor.</summary>
    public const int MaxDepth = 64;

    /// <summary>Throws <see cref="LineSyntaxException"/> with the column of the mistake. <paramref name="nameOf"/> gives the name of the line with that number, from 0.</summary>
    public static EffectExpression Read(string text, Func<int, string> nameOf) => LineParser.ParseExpression(text, nameOf);

    /// <summary>The text of a value that <paramref name="lineOf"/> gives the lines for: null for a name that stays a name.</summary>
    /// <remarks>A line whose word is a sign of a Code text (<see cref="CodeSigns.Written(EffectLine)"/>) is written with that sign.</remarks>
    public static string Write(Operand result, Func<WireOperand, EffectLine?> lineOf) => Value(result, lineOf, 0, false, 0);

    // rank: of the calculation around it, 0 for none. right: it stands on the right side there, where a - (b - c) needs its brackets.
    private static string Value(Operand operand, Func<WireOperand, EffectLine?> lineOf, int rank, bool right, int depth)
    {
        // A pair of brackets can hold a sum of products of calls.
        if (depth > MaxDepth * 4) throw new InvalidOperationException("The lines of an expression read each other.");
        if (operand is not WireOperand wire) return Operand(operand, rank > CodeSigns.Rank("<"));
        if (lineOf(wire) is not { } line) return Operand(operand, false);
        string Part(int index, int around, bool side) => Value(line.Arguments[index].Value, lineOf, around, side, depth + 1);
        switch (line.Form)
        {
            case LineForm.Infix when line.Word == "not":
                return Inside($"not {Part(0, CodeSigns.Rank("not"), false)}", CodeSigns.Rank("not"));
            case LineForm.Infix when line.Word == "?":
                // A choice as condition or as the first value is easier to read in brackets.
                return Inside($"{Part(0, CodeSigns.Rank("?"), true)} ? {Part(1, CodeSigns.Rank("?"), true)} : {Part(2, CodeSigns.Rank("?"), false)}", CodeSigns.Rank("?"));
            case LineForm.Infix:
            {
                var own = CodeSigns.Rank(line.Word);
                // a + b + c + … is as deep as it is long, so its left side is followed without going into it.
                var parts = new List<string>();
                var left = line;
                while (true)
                {
                    parts.Add($" {left.Word} {Value(left.Arguments[1].Value, lineOf, CodeSigns.Rank(left.Word), true, depth + 1)}");
                    if (parts.Count > 100_000) throw new InvalidOperationException("The lines of an expression read each other.");
                    if (left.Arguments[0].Value is not WireOperand next || lineOf(next) is not { Form: LineForm.Infix, Arguments.Count: 2 } further || CodeSigns.Rank(further.Word) < CodeSigns.Rank(left.Word)) break;
                    left = further;
                }
                parts.Add(Value(left.Arguments[0].Value, lineOf, CodeSigns.Rank(left.Word), false, depth + 1));
                parts.Reverse();
                var text = string.Concat(parts);
                // Always for the right side: a + (b + c) is another calculation than a + b + c, and its last bits can differ.
                return Inside(text, own);
            }
            case LineForm.Call:
                var arguments = line.Arguments.Select((argument, index) => (argument.Pin is null ? "" : argument.Pin + ": ") + Part(index, 0, false));
                return $"{line.Word}({string.Join(", ", arguments)})" + (wire.Pin is null ? "" : "." + wire.Pin);
            case LineForm.Value or LineForm.Named:
                return Value(line.Arguments[0].Value, lineOf, rank, right, depth + 1);
            default: throw new InvalidOperationException($"A line '{line.Form}' has no place in an expression.");
        }
        string Inside(string text, int own) => rank > own || right && rank == own ? $"({text})" : text;
    }

    /// <summary>One line as the text of an effect has it.</summary>
    public static string Write(EffectLine line)
    {
        var name = line.Name is null ? "" : Words.Name(line.Name) + " = ";
        string Argument(LineArgument argument) => (argument.Pin is null ? "" : argument.Pin + ": ") + Operand(argument.Value, false);
        return name + line.Form switch
        {
            LineForm.Infix => $"{Argument(line.Arguments[0])} {line.Word} {Argument(line.Arguments[1])}",
            LineForm.Call => $"{line.Word}({string.Join(", ", line.Arguments.Select(Argument))})",
            LineForm.Value or LineForm.Named => Argument(line.Arguments[0]),
            _ => throw new InvalidOperationException($"A line '{line.Form}' is not part of an expression.")
        };
    }

    // inside: beside a sign, where a minus is easier to read in brackets.
    private static string Operand(Operand operand, bool inside)
    {
        if (operand is WireOperand wire) return Words.Name(wire.Name) + (wire.Pin is null ? "" : "." + wire.Pin);
        var literal = (LiteralOperand)operand;
        string Typed(string constant) => literal.Type is { } type ? Words.Typed(Words.TypeWord(type), constant) : constant;
        return literal.Kind switch
        {
            LiteralKind.Number => literal.Type is null && inside && literal.Json[0] == '-' ? $"({literal.Json})" : Typed(literal.Json),
            LiteralKind.Bool => Typed(literal.Json),
            LiteralKind.Text => Typed(Words.Text(JsonSerializer.Deserialize<string>(literal.Json)!)),
            LiteralKind.Tuple => Typed("(" + literal.Json[1..^1].Replace(",", ", ") + ")"),
            LiteralKind.Choice => "." + (literal.Json[0] == '#' ? literal.Json : Words.Pin(literal.Json)),
            _ => "@"
        };
    }
}
