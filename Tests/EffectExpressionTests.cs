using LiberaFx.Converter.Language;

/// <summary>#621: the expression of a number field becomes lines, one for each calculation, and the lines give the text again.</summary>
internal static class EffectExpressionTests
{
    public static void Run()
    {
        Lines("time() * 0.5 + 1", "v0 = time()", "v1 = v0 * 0.5", "v2 = v1 + 1");
        Lines("a + b * c", "v0 = b * c", "v1 = a + v0");
        Lines("(a + b) * c", "v0 = a + b", "v1 = v0 * c");
        Lines("a - b - c", "v0 = a - b", "v1 = v0 - c");
        Lines("a - (b - c)", "v0 = b - c", "v1 = a - v0");
        Lines("clamp(sin(time() * speed), min: -1, max: high.value)", "v0 = time()", "v1 = v0 * speed", "v2 = sin(v1)", "v3 = clamp(v2, min: -1, max: high.value)");
        Lines("vector3(a, 0, b).x", "v0 = vector3(a, 0, b)");
        Lines("a * (1, 2, -3)", "v0 = a * (1, 2, -3)");
        Lines("speed");
        Lines("1.5");
        Again("a / (b * c)", "a / (b * c)");
        Again("(a / b) * c", "a / b * c");
        Again("a + (b + c)", "a + (b + c)");
        Again("((a))-1", "a - 1");
        Again("-a", "a * (-1)");
        Again("2 * -3", "2 * (-3)");
        Again("`my value` + pick(mode: .add, on: true)", "`my value` + pick(mode: .add, on: true)");

        Wrong("", 1);
        Wrong("a +", 4);
        Wrong("(a + b", 7);
        Wrong("a b", 3);
        Wrong("sin(a", 6);
        Wrong("sin(x: a, b)", 11);
        Wrong("a ? b", 3);
        Wrong("a + 1e999", 5);
        Wrong(new string('(', 5000) + "a" + new string(')', 5000), EffectExpression.MaxDepth + 1);
        // Many calculations beside each other are no depth.
        Require(Read(string.Join(" + ", Enumerable.Repeat("a", 2000))).Lines.Count == 1999, "A long sum is refused.");
        // They are written again too, and so is what is really deep.
        Again(string.Join(" + ", Enumerable.Repeat("a", 2000)), string.Join(" + ", Enumerable.Repeat("a", 2000)));
        var deep = string.Concat(Enumerable.Repeat("a - b * (", 60)) + "a - b" + new string(')', 60);
        Again(deep, deep);
        Console.WriteLine("Expressions of number fields passed.");
    }

    private static EffectExpression Read(string text) => EffectExpression.Read(text, index => $"v{index}");

    private static void Lines(string text, params string[] expected)
    {
        var written = Read(text).Lines.Select(EffectExpression.Write).ToArray();
        Require(written.SequenceEqual(expected), $"'{text}' becomes\n{string.Join('\n', written)}");
        // Each is a line of the language as it is.
        foreach (var line in written) Require(EffectExpression.Write(LineParser.Parse(line)) == line, $"'{line}' is not a line of the language.");
        Again(text, text);
    }

    private static void Again(string text, string expected)
    {
        var read = Read(text);
        var lines = read.Lines.ToDictionary(line => line.Name!);
        string Text(EffectExpression expression) => EffectExpression.Write(expression.Result, wire => lines.GetValueOrDefault(wire.Name));
        Require(Text(read) == expected, $"'{text}' is written as '{Text(read)}'.");
        var again = Read(expected);
        Require(again.Lines.Select(EffectExpression.Write).SequenceEqual(read.Lines.Select(EffectExpression.Write)), $"'{expected}' is another calculation than '{text}'.");
    }

    private static void Wrong(string text, int column)
    {
        try { Read(text); }
        catch (LineSyntaxException wrong)
        {
            Require(wrong.Column == column, $"'{text[..Math.Min(text.Length, 40)]}': the mistake is at {wrong.Column}, not at {column}: {wrong.Message}");
            return;
        }
        throw new InvalidOperationException($"'{text}' is no expression, but it is read.");
    }

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }
}
