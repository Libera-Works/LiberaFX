using LiberaFx.Converter.Language;
using LiberaFx.Models.Graph;

namespace LiberaFx.Tests;

/// <summary>#612: conditions in the text of a Code node. Each sign is the node that its call is, and comes back as the same sign.</summary>
internal static class CodeSignTests
{
    private static readonly Guid Card = Guid.Parse("61200000-0000-0000-0000-000000000002");

    public static void Run()
    {
        SameAsCalls();
        Order();
        WrittenBack();
        Mistakes();
        SamePackages();
    }

    private static GraphSnapshot Good(string text)
    {
        var read = CodeText.Read(text, Card);
        Require(read.Problems.Count == 0, $"'{text}' has mistakes: {string.Join("; ", read.Problems)}");
        return read.Graph;
    }

    private static void Same(string one, string other) => Require(GraphSnapshot.ContentEquals(Good(one) with { Code = null }, Good(other) with { Code = null }), $"'{one}' is not '{other}'.");

    private static void SameAsCalls()
    {
        foreach (var (sign, choice) in new[] { ("<", "Less"), ("<=", "LessOrEqual"), ("==", "Equal"), ("!=", "NotEqual"), (">=", "GreaterOrEqual"), (">", "Greater") })
            Same($"output o = time {sign} 2", $"output o = compare(time, 2, operation: .{choice})");
        const string inputs = "a : input Bool\nb : input Bool = true\nx : input Scalar = 1\n";
        Same(inputs + "output o = a and b", inputs + "output o = and(in0: a, in1: b)");
        Same(inputs + "output o = a or b", inputs + "output o = or(in0: a, in1: b)");
        Same(inputs + "output o = not a", inputs + "output o = not(in0: a)");
        Same(inputs + "output o = a ? x : 2", inputs + "output o = select(index: a, in1: x, in0: 2)");
    }

    /// <summary>What is calculated first without brackets.</summary>
    private static void Order()
    {
        const string inputs = "a : input Bool\nb : input Bool\nc : input Bool\nx : input Scalar = 1\n";
        foreach (var (text, said) in new[]
                 {
                     ("a or b and c", "a or (b and c)"), ("not a and b", "(not a) and b"), ("not x > 1", "not (x > 1)"), ("x + 1 > x * 2", "(x + 1) > (x * 2)"), ("a and x < 2", "a and (x < 2)"),
                     ("a or b ? 1 : 2", "(a or b) ? 1 : 2"), ("a ? 1 : b ? 2 : 3", "a ? 1 : (b ? 2 : 3)"), ("a ? x + 1 : x * 2", "a ? (x + 1) : (x * 2)")
                 }) Same(inputs + "output o = " + text, inputs + "output o = " + said);
    }

    private static void WrittenBack()
    {
        foreach (var value in new[]
                 {
                     "x > 1", "not a", "a and (b or a)", "(a ? 1 : 2) + x", "a ? 1 : b ? 2 : x", "(a ? b : a) ? 1 : 2", "not (x > 1 and a)", "x * (x < 2 ? 1 : 3)", "clamp(a ? x : 2, 0, x >= 3 ? 4 : 5)", "a ? (1, 2, 3) : (4, 0, 0)", "(x > 1) == a"
                 })
        {
            var text = "a : input Bool = false\nb : input Bool = true\nx : input Scalar = 1\n\noutput o = " + value;
            var read = CodeText.Read(text, Card);
            if (read.HasMistakes && value == "(x > 1) == a") continue; // Compare takes numbers only
            var written = CodeText.Write(Good(text)).Text;
            Require(written == text, $"'{value}' is written as '{written}'.");
            // The same as cards, which know nothing of the text.
            var cards = read.Graph with { Code = null };
            Require(CodeText.Write(cards).Text == text, $"As cards '{value}' is written as '{CodeText.Write(cards).Text}'.");
        }
        // A Select by a number is no choice between two.
        var byNumber = "n : input Scalar = 0\n\noutput o = select(index: n, in0: 1, in1: 2)";
        Require(CodeText.Write(Good(byNumber)).Text!.Contains("select(", StringComparison.Ordinal), "A Select by a number becomes a choice: " + CodeText.Write(Good(byNumber)).Text);
    }

    private static void Mistakes()
    {
        foreach (var (text, column, says) in new[]
                 {
                     ("output o = time ? 1 : 2", 0, "The condition before '?'"), ("output o = time > 1 ? 2", 0, "':' is missing"), ("output o = 1 < time < 3", 0, "Two comparisons"),
                     ("output o = true && false", 17, "is written 'and'"), ("output o = time >", 0, "is missing"), ("output o = time = 1", 0, "")
                 })
        {
            var read = CodeText.Read(text, Card);
            var problem = read.Problems.FirstOrDefault(item => item.Kind != EffectProblemKind.Note);
            Require(problem is { Line: 1 } && problem.Message.Contains(says, StringComparison.Ordinal) && (column == 0 || problem.Column == column), $"'{text}' says: {problem}");
        }
        // A name that is one of the words stands in backticks.
        Require(Words.Name("and") == "`and`" && Good("`and` = 2\noutput o = `and` + 1").Nodes.Any(node => node.Name == "and"), "A line cannot have the name 'and'.");
    }

    /// <summary>On both sides the package is that of the same nodes as cards.</summary>
    private static void SamePackages()
    {
        foreach (var gpu in new[] { false, true })
        {
            var (first, id, _) = CodeTextTests.ForOwners(gpu);
            GraphSnapshot Put(GraphSnapshot level, Func<GraphSnapshot, GraphSnapshot> change) => level with { Nodes = [.. level.Nodes.Select(node => node.Id == id ? node with { ChildGraph = change(node.ChildGraph!) }
                : node.ChildGraph is { } child ? node with { ChildGraph = Put(child, change) } : node)] };
            GraphSnapshot Text(string text) => Put(first, graph =>
            {
                var read = CodeText.Read(text, id, graph);
                Require(!read.HasMistakes, string.Join("; ", read.Problems));
                return read.Graph;
            });
            const string signs = "Age : input Scalar = 0\nLife : input Scalar = 1\nyoung = Age < Life * 0.5 and not (Age == 0) or Life > 9\noutput Brightness = young ? sin(Age * 40) : Age >= 1 ? 0.25 : 0.5";
            const string calls = "Age : input Scalar = 0\nLife : input Scalar = 1\nyoung = or(in0: and(in0: compare(Age, Life * 0.5, operation: .Less), in1: not(in0: compare(Age, 0, operation: .Equal))), in1: compare(Life, 9, operation: .Greater))\n" +
                "output Brightness = select(index: young, in1: sin(Age * 40), in0: select(index: compare(Age, 1, operation: .GreaterOrEqual), in1: 0.25, in0: 0.5))";
            var typed = Text(signs);
            SortedDictionary<string, byte[]> one = CodeTextTests.Compile(typed), cards = CodeTextTests.Compile(Put(typed, graph => graph with { Code = null, Nodes = [.. graph.Nodes.Select(node => node with { ExpressionOwner = null })] })),
                called = CodeTextTests.Compile(Text(calls));
            foreach (var (other, what) in new[] { (cards, "cards"), (called, "calls") })
                Require(one.Count > 0 && one.Keys.SequenceEqual(other.Keys) && one.All(item => item.Value.AsSpan().SequenceEqual(other[item.Key])), $"{(gpu ? "GPU" : "CPU")}: the signs and the {what} give other packages.");
        }
    }

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }
}
