using LiberaFx.Converter.Language;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Language;
using LiberaFx.Services.Settings;

namespace LiberaFx.Tests;

/// <summary>#612 (docs/design/code-node.md section 2.2): sum, average, min and max with their turns in the text of a Code node: what they become, their types, ids and mistakes, and what the Inspector does with their lines.</summary>
internal static class CodeTurnsTests
{
    private static readonly Guid Card = CodeTextTests.Card;

    private const string Waves = """
        Age  : input Scalar = 0
        Life : input Scalar = 1

        // Four waves, each weaker than the one before
        waves = sum 4 {
            n = index + 1     // from 1 on
            sin(Age * n) / n
        }

        output Brightness = clamp(waves * Life)
        """;

    // Up, down, left and right of a pixel, as the page for users has it.
    internal const string Neighbours = """
        step : input Scalar = 0.01

        here   = image.uv
        around = average 4 {
            angle = index * 1.5708
            image.textureSample(uv: here + vector2(cos(angle), sin(angle)) * step)
        }

        output Blurred = around
        """;

    public static void Run()
    {
        WhatTheyBecome();
        Types();
        IdsStay();
        Names();
        Mistakes();
        SamePackage();
        Cards();
        Pins();
        InPictures();
        Damaged();
        Console.WriteLine("PASS: the turns in the text of a Code node.");
    }

    private static CodeRead Good(string text, GraphSnapshot? before = null)
    {
        var read = CodeText.Read(text, Card, before);
        Require(read.Problems.Count == 0, $"'{text}' has mistakes: {string.Join("; ", read.Problems)}");
        return read;
    }

    private static string Kinds(GraphSnapshot graph) => string.Join(' ', graph.Nodes.Where(node => node.Kind != GraphNodeKind.Comment).Select(node => node.Kind.Value).Order(StringComparer.Ordinal));
    private static int Count(CodeRead read, string kind) => read.Graph.Nodes.Count(node => node.Kind.Value == kind);

    // The same nodes as the lines that somebody writes by hand.
    private static void WhatTheyBecome()
    {
        foreach (var (turns, hand) in new[]
        {
            ("y = sum 3 { sin(a * index) }", "y = sin(a * 0) + sin(a * 1) + sin(a * 2)"),
            ("y = average 2 { sin(a * index) }", "y = (sin(a * 0) + sin(a * 1)) / 2"),
            ("y = min 3 { cos(a + index) }", "y = min(min(cos(a + 0), cos(a + 1)), cos(a + 2))"),
            ("y = max 2 { cos(a + index) } - a", "y = max(cos(a + 0), cos(a + 1)) - a"),
            ("y = average 1 { sin(a) }", "y = sin(a)"),
            ("y = sum 2 { k = index + 1; sin(a * k) / k }", "k = 0 + 1\nl = 1 + 1\ny = sin(a * k) / k + sin(a * l) / l"),
            ("y = sum 2 { a * b }\nb = max 2 { sin(a + index) }", "b = max(sin(a + 0), sin(a + 1))\ny = a * b + a * b"),
            ("y = max(a, 1) + max 2 { a * index }", "y = max(a, 1) + max(a * 0, a * 1)"),
            ("y = sum 2 { vector2(a, index) }", "y = vector2(a, 0) + vector2(a, 1)")
        })
        {
            var (one, other) = (Good($"a : input Scalar\n{turns}\noutput o = y").Graph, Good($"a : input Scalar\n{hand}\noutput o = y").Graph);
            Require(Kinds(one) == Kinds(other) && one.Connections.Count == other.Connections.Count, $"'{turns}' is\n  {Kinds(one)}\nand by hand\n  {Kinds(other)}");
        }
        // The words stay free as names.
        Good("max = 3\nsum = max + max(1, max)\noutput o = sum");
        Good("index = 3\noutput o = index");
    }

    private static void Types()
    {
        foreach (var (type, value, result, colours) in new[]
        {
            ("Scalar", "a * index", "Float", 0), ("Vector2", "a * 2", "FloatX2", 0), ("Vector3", "a + index", "FloatX3", 0), ("Vector4", "a", "FloatX4", 0), ("Color", "a", "Color", 3), ("Int", "a", "Float", 0)
        })
            foreach (var word in CodeTurns.Words)
            {
                var read = Good($"a : input {type}\ny = {word} 3 {{ {value} }}\noutput o = y");
                var output = read.Graph.Nodes.Single(node => node.Name == "o");
                Require(output.PortType == result, $"{word} of {type} gives {output.PortType}.");
                Require(Count(read, "ColorToVector4") == colours && Count(read, "Vector4ToColor") == (colours > 0 ? 1 : 0), $"{word} of {type}: {Kinds(read.Graph)}");
            }
        // The number of a turn fits a whole number too.
        var random = Good("output o = sum 3 { randomScalar(sampleIndex: index) }").Graph;
        Require(random.Nodes.Count(node => node.Kind.Value.Contains("Random", StringComparison.Ordinal)) == 3, "index does not fit a whole number: " + Kinds(random));
    }

    // Another number of turns adds or takes the nodes of those turns only.
    private static void IdsStay()
    {
        var four = Good(Waves);
        var five = Good(Waves.Replace("sum 4", "sum 5", StringComparison.Ordinal), four.Graph);
        var ids = five.Graph.Nodes.Select(node => node.Id).ToHashSet();
        foreach (var node in four.Graph.Nodes.Where(node => node.Name.Contains("#1.", StringComparison.Ordinal) || !node.Name.Contains('#'))) Require(ids.Contains(node.Id), $"{node.Name} has another id with one turn more.");
        Require(four.Graph.Nodes.Select(node => node.Id).Distinct().Count() == four.Graph.Nodes.Count, "Two nodes have one id.");
        // Every calculation says its line, also those of the later turns, and belongs to the line that it ends in.
        foreach (var node in four.Graph.Nodes.Where(node => CodeTurns.Of(node.Name) is not null))
            Require(four.Places[node.Id].Line is 6 or 7 && node.ExpressionOwner is not null, $"{node.Name} stands in line {four.Places[node.Id].Line}.");
        Require(four.Places[four.Graph.Nodes.Single(node => node.Name == "waves").Id].Line == 5, "The line of the turns has another place.");
    }

    private static void Names()
    {
        // Two blocks can have the same names, the order of the lines means nothing, and one block reads the other.
        Good("a : input Scalar\none = sum 3 {\n  turned = sin(offset)\n  offset = a * index\n  turned + offset\n}\ntwo = max 2 {\n  offset = a + index\n  offset * one\n}\noutput o = two");
        // Comments, empty lines and a line behind the bracket.
        Good("a : input Scalar\nx = sum 2 { // { two of them }\n\n  // a * b }\n  a * index\n} / 2\noutput o = x");
        // One channel of a line in the brackets.
        Require(Good("a : input Scalar\nx = sum 2 {\n  v = breakVector3(vector3(a, index, 1))\n  v.y\n}\noutput o = x").Graph.Nodes.Single(node => node.Name == "o").PortType == "Float", "A part of a vector in the brackets.");
    }

    private static readonly List<string> Other = [];
    private static void Wrong(string text, params (int Line, int Column, string Says)[] expected)
    {
        var read = CodeText.Read(text, Card);
        var found = read.Problems.Where(problem => problem.Kind != EffectProblemKind.Note).ToArray();
        if (!(found.Length == expected.Length && found.Zip(expected).All(pair => pair.First.Line == pair.Second.Line && pair.First.Column == pair.Second.Column && pair.First.Message.Contains(pair.Second.Says, StringComparison.Ordinal))))
            Other.Add($"'{text}' says:\n  {string.Join("\n  ", found.Select(problem => problem.ToString()))}");
        Require(read.HasMistakes && read.Graph.Code == text, "A wrong text is not kept.");
        foreach (var problem in found) Said.Add(problem.Message);
    }

    private static readonly HashSet<string> Said = [];

    private static void Mistakes()
    {
        Wrong("a = max 8 (1, 2)", (1, 11, "stand in curly brackets: 'max 8 { … }'"));
        Wrong("a = sum { 1 }", (1, 9, "How many turns? Write 'sum 8 { … }'."));
        Wrong("n = 3\na = sum n { 1 }", (2, 9, "a plain number from 1 to 64"));
        Wrong("a = sum 2.5 { 1 }", (1, 9, "a plain number from 1 to 64"));
        Wrong("a = sum 100 { 1 }", (1, 9, "a plain number from 1 to 64"));
        Wrong("a = sum 0 { 1 }", (1, 9, "a plain number from 1 to 64"));
        Wrong("a = sum(1, 2)", (1, 5, "'a + b' adds two values"));
        Wrong("a = sum 2 {\n  d = 3\n}", (2, 3, "Write 'd' below it"));
        Wrong("a = sum 2 {\n}", (1, 11, "are empty"));
        Wrong("a = sum 2 {\n  3\n\nb : input Scalar\noutput o = b", (1, 11, "its '}' is missing"));
        Wrong("a = sum 2 {\n  b : input Scalar\n  3\n}", (2, 3, "stand outside"));
        Wrong("a = sum 2 {\n  sin(1)\n  3\n}", (2, 3, "has no name"));
        Wrong("a = sum 2 {\n  offset = index\n  offset\n}\nb = offset", (5, 5, "stands in the curly brackets of line 1"));
        Wrong("offset = 1\na = sum 2 {\n  offset = index\n  offset\n}", (3, 3, "is taken by line 1"));
        Wrong("a = sum 2 {\n  b = 1\n  b = 2\n  b\n}", (3, 3, "stands twice"));
        Wrong("a = index + 1", (1, 5, "counts only in the curly brackets"));
        Wrong("a = sum 2 {\n  index = 3\n  index\n}", (2, 3, "Take another name"));
        Wrong("index = 3\na = sum 2 { index }", (2, 13, "is taken by line 1"));
        Wrong("a = sum 2 { index.x }", (1, 13, "has no parts"));
        Wrong("a = sum 2 {\n  b = 3\n  b.x\n}", (3, 3, "has no parts"));
        Wrong("a = sum 2 {\n  max 2 { index }\n}", (2, 3, "inside another"));
        Wrong("x : input Scalar\na = sum 2 { x > index }", (2, 13, "true or false"));
        Wrong("x : input Matrix\na = sum 2 { x }", (2, 13, "takes numbers, vectors and colours, not Matrix"));
        Wrong("a = sum 2 {\n  b = c\n  c = b\n  c\n}", (3, 7, "need each other's values"));
        // A mistake is said once, in its own line, and not for each turn.
        Wrong("x : input Scalar\na = sum 8 {\n  n = index + 1\n  clmp(x * n)\n}", (4, 3, "There is no call 'clmp'"));
        Wrong("x : input Scalar\na = sum 8 {\n  n = index + 1\n  sin(x * n) + bleu\n}", (4, 16, "There is no line 'bleu'"));
        Wrong("x : input Vector3\na = sum 8 { sin(x) }", (2, 17, "'x' gives"));
        // Each of 64 turns has room for 16 calculations.
        var long17 = string.Join(" + ", Enumerable.Repeat("x", 18));
        Good($"x : input Scalar\noutput o = sum 50 {{ {long17} }}");
        Wrong($"x : input Scalar\noutput o = sum 64 {{ {long17} }}", (2, 12, "at most 1024 calculations"));
        Require(Other.Count == 0, string.Join('\n', Other));
    }

    /// <summary>Each message has its words in both languages. The words are there when the editor is (<see cref="CodeNodeTests"/>).</summary>
    internal static void Messages()
    {
        Mistakes();
        var texts = LocalizationService.Shared;
        foreach (var language in new[] { "ja", "en" })
        {
            texts.SelectedLanguage = texts.Languages.Single(item => item.Id == language);
            foreach (var message in Said.Where(message => message.Contains("turn", StringComparison.OrdinalIgnoreCase) || message.Contains("curly", StringComparison.Ordinal) || message.Contains("'index'", StringComparison.Ordinal)))
            {
                var words = FormulaMessages.InCode(message);
                Require(words.Length > 0 && !words.Contains("Code.Mistake", StringComparison.Ordinal) && !words.Contains("{0}", StringComparison.Ordinal) && (language == "en" || words.Any(letter => letter > 0x3000)), $"{language}: '{message}' is '{words}'.");
            }
            Require(FormulaMessages.InCode("Turn 3: A value is missing behind it.").Contains('3'), "The turn of a mistake is not said.");
        }
        texts.SelectedLanguage = texts.Languages.Single(item => item.Id == "en");
    }

    // ---- What it converts to

    private static void SamePackage()
    {
        foreach (var gpu in new[] { false, true })
        {
            var side = gpu ? "GPU" : "CPU";
            var read = EffectReader.Read(CodeTextTests.Fountain(gpu, CodeTextTests.Code(Waves)));
            Require(read.Problems.Count == 0, string.Join("; ", read.Problems));
            // The same nodes as cards of an ordinary group.
            var cards = CodeTextTests.With(read.Graph, node => node with { ChildGraph = node.ChildGraph! with { Code = null, Nodes = [.. node.ChildGraph.Nodes.Select(item => item with { ExpressionOwner = null })] } });
            var (one, other) = (CodeTextTests.Compile(read.Graph), CodeTextTests.Compile(cards));
            Require(one.Count > 0 && one.Keys.SequenceEqual(other.Keys) && one.All(item => item.Value.AsSpan().SequenceEqual(other[item.Key])), $"{side}: the turns and the cards give other packages.");
            // The lines by hand are as many instructions.
            var hand = Waves[..Waves.IndexOf("waves = ", StringComparison.Ordinal)] + "a = 0 + 1\nb = 1 + 1\nc = 2 + 1\nd = 3 + 1\nwaves = sin(Age * a) / a + sin(Age * b) / b + sin(Age * c) / c + sin(Age * d) / d\n" + Waves[Waves.IndexOf("output ", StringComparison.Ordinal)..];
            var written = CodeTextTests.Compile(EffectReader.Read(CodeTextTests.Fountain(gpu, CodeTextTests.Code(hand))).Graph);
            Require(written.Sum(item => item.Value.Length) == one.Sum(item => item.Value.Length), $"{side}: the turns have {one.Sum(item => item.Value.Length):N0} bytes, and by hand {written.Sum(item => item.Value.Length):N0}.");
        }
    }

    // The way to cards and back gives lines.
    private static void Cards()
    {
        var read = Good(Waves);
        // As the editor makes the cards: no owner, and the name of the node where nobody gave one.
        var lines = CodeText.Write(read.Graph with { Code = null, Nodes = [.. read.Graph.Nodes.Select(node => node with { ExpressionOwner = null, Name = node.Name.Contains('#') ? GraphNodeDefinition.Find(node.Kind)!.Name : node.Name })] });
        Require(lines.Text is { } text && !text.Contains('{') && !text.Contains('#'), $"The turns as lines: {lines.Text}");
        var again = Good(lines.Text!);
        Require(Kinds(again.Graph) == Kinds(read.Graph), $"The lines are other nodes:\n{lines.Text}");
    }

    // ---- What the Inspector does with the text

    private static void Pins()
    {
        const string text = "a : input Scalar = 1\n\noutput first = sum 2 {\n    n = a + index\n    n * a\n} // both\noutput second = a\n// end";
        var pins = CodePins.Of(text);
        Require(pins is [{ Name: "a", Line: 0 }, { Name: "first", Line: 2 }, { Name: "second", Line: 6 }] && pins[1].Value.StartsWith("sum 2 {\n", StringComparison.Ordinal), "The pins: " + string.Join("; ", pins));
        Require(CodePins.Remove(text, pins[1]) == "a : input Scalar = 1\n\noutput second = a\n// end", "Removed: " + CodePins.Remove(text, pins[1]));
        Require(CodePins.Move(text, pins[1], 1) == "a : input Scalar = 1\n\noutput second = a\noutput first = sum 2 {\n    n = a + index\n    n * a\n} // both\n// end", "Moved: " + CodePins.Move(text, pins[1], 1));
        Require(CodePins.Rename(text, pins[0], "age") == text.Replace("a : input", "age : input", StringComparison.Ordinal).Replace("a + index", "age + index", StringComparison.Ordinal).Replace("n * a", "n * age", StringComparison.Ordinal).Replace("second = a", "second = age", StringComparison.Ordinal), "Renamed: " + CodePins.Rename(text, pins[0], "age"));
        Require(CodePins.Rename(text, pins[1], "glow") == text.Replace("first", "glow", StringComparison.Ordinal), "The output: " + CodePins.Rename(text, pins[1], "glow"));
        Require(CodePins.Rename(text, pins[0], "n") is null && CodePins.Rename(text, pins[0], "index") is null, "A name that the brackets have is free.");
        Require(CodePins.Add(text, false) == text.Replace("\n// end", "\noutput output1 = 0\n// end", StringComparison.Ordinal), "Added: " + CodePins.Add(text, false));
        var last = text[..text.IndexOf("\noutput second", StringComparison.Ordinal)];
        Require(CodePins.Add(last, false) == last + "\noutput output1 = 0", "Added behind the brackets: " + CodePins.Add(last, false));
        foreach (var changed in new[] { CodePins.Move(text, pins[1], 1), CodePins.Rename(text, pins[0], "age")!, CodePins.Add(text, false) }) Good(changed);
    }

    // ---- In the graph of a picture

    private static void InPictures()
    {
        var (picture, _, read) = CodePictureTests.Picture(Neighbours);
        Require(read.Problems.Count == 0, "The neighbours of a pixel: " + string.Join("; ", read.Problems));
        var samples = read.Graph.Nodes.Count(node => node.Kind.Value == "ImageTextureSample");
        Require(samples == 4, $"Four turns read the texture {samples} times.");
        var hand = CodePictureTests.Picture("""
            step : input Scalar = 0.01
            here = image.uv
            a = 0 * 1.5708
            b = 1 * 1.5708
            c = 2 * 1.5708
            d = 3 * 1.5708
            output Blurred = (image.textureSample(uv: here + vector2(cos(a), sin(a)) * step) + image.textureSample(uv: here + vector2(cos(b), sin(b)) * step) + image.textureSample(uv: here + vector2(cos(c), sin(c)) * step) + image.textureSample(uv: here + vector2(cos(d), sin(d)) * step)) / 4
            """);
        Require(hand.Read.Problems.Count == 0, "By hand: " + string.Join("; ", hand.Read.Problems));
        var (one, other) = (CodePictureTests.Program(picture), CodePictureTests.Program(hand.Picture));
        Require(one.Length > 200 && one.AsSpan().SequenceEqual(other), $"The program of the turns has {one.Length} bytes, by hand {other.Length}.");
        foreach (var word in CodeTurns.Words)
        {
            var outline = CodePictureTests.Picture($"own = image.textureSample()\nnear = {word} 8 {{\n  s = image.textureSample(uv: image.uv + vector2(index, 0) * 0.01)\n  s.alpha\n}}\noutput o = near - own.alpha");
            Require(outline.Read.Problems.Count == 0 && CodePictureTests.Program(outline.Picture).Length > 200, $"{word} in a picture: {string.Join("; ", outline.Read.Problems)}");
        }
    }

    // Nothing that somebody types ends in anything but a message with a place in the text.
    private static void Damaged()
    {
        var random = new Random(612);
        var letters = "{};=()\n#`'/ ,.0158aindexsum";
        var wrong = 0;
        for (var round = 0; round < 3000; round++)
        {
            var text = new System.Text.StringBuilder(round % 2 == 0 ? Waves.ReplaceLineEndings("\n") : Neighbours.ReplaceLineEndings("\n"));
            for (var change = random.Next(1, 4); change > 0; change--)
                if (random.Next(2) == 0) text.Remove(random.Next(text.Length - 6), random.Next(1, 6));
                else text.Insert(random.Next(text.Length), letters[random.Next(letters.Length)]);
            var damaged = text.ToString();
            var read = CodeText.Read(damaged, Card, null, round % 2 == 0 ? NodePlace.Effect : NodePlace.ProceduralMaterial);
            if (read.HasMistakes) wrong++;
            var lines = CodeText.Lines(damaged);
            foreach (var problem in read.Problems)
                Require(problem.Line >= 1 && problem.Line <= lines.Length && problem.Column >= 1 && problem.Column <= lines[problem.Line - 1].Length + 1, $"A mistake has no place: {problem} in\n{damaged}");
            foreach (var pin in CodePins.Of(damaged)) { CodePins.Remove(damaged, pin); CodePins.Move(damaged, pin, 1); CodePins.Rename(damaged, pin, "other"); CodePins.WithValue(damaged, pin, "1"); }
            CodeTurns.At(damaged, random.Next(damaged.Length + 1));
        }
        Console.WriteLine($"Damaged turns: {wrong} of 3000 with mistakes, each at a place in the text.");
    }

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }
}
