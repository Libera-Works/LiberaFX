using System.Text.RegularExpressions;

namespace LiberaFx.Converter.Language;

/// <summary>
/// #612 (docs/design/code-node.md section 2.2): <c>sum 8 { … }</c>, <c>average</c>, <c>min</c> and <c>max</c> in the text of a Code node. Every turn is written out as nodes of its own,
/// so nothing behind the language has a loop. This file has the words, and joins the lines that one pair of curly brackets reaches over.
/// </summary>
internal static partial class CodeTurns
{
    public const int Most = 64;

    /// <summary>The number of the turn, from 0.</summary>
    public const string Index = "index";

    public static IReadOnlyList<string> Words { get; } = ["average", "max", "min", "sum"];
    public static bool Is(string word) => Words.Contains(word);

    [GeneratedRegex(@"(?<![\p{L}\p{N}_.`])(?:sum|average|min|max)(?![\p{L}\p{N}_])[^(){}=,]*\{", RegexOptions.CultureInvariant)]
    private static partial Regex Begin();

    [GeneratedRegex(@"^\s*(?:output\s+(?:`|[\p{L}_])|(?:`(?:[^`\\]|\\.)*`|[\p{L}_][\p{L}\p{N}_]*)\s*:\s*input\b)", RegexOptions.CultureInvariant)]
    private static partial Regex Pin();

    /// <summary>What a mistake says that only one turn has.</summary>
    public static string Said(int turn, string message) => $"Turn {turn + 1}: {message}";

    /// <summary>The name of a calculation in a turn, behind the name of its line. The turn is part of it, so those of the others stay the same when the number of turns changes.</summary>
    public static string Part(int block, int turn, int number) => $"{block}.{turn}.{number}";

    /// <summary>The turn and the number of a calculation by its name; null for one that stands in no turn.</summary>
    public static (int Turn, int Number)? Of(string name) => InTurn().Match(name) is { Success: true } found
        ? (int.Parse(found.Groups[1].Value, System.Globalization.CultureInfo.InvariantCulture), int.Parse(found.Groups[2].Value, System.Globalization.CultureInfo.InvariantCulture)) : null;

    [GeneratedRegex(@"#\d+\.(\d+)\.(\d+)$", RegexOptions.CultureInvariant)]
    private static partial Regex InTurn();

    /// <summary>One line of the text as it is read: with all that stands in its curly brackets.</summary>
    /// <param name="Number">The first of its lines, from 1.</param>
    /// <param name="Count">How many lines it has.</param>
    public sealed record Line(int Number, string Text, int Count)
    {
        /// <summary>Where a column of the joined text stands.</summary>
        public CodePlace At(int column)
        {
            var end = Math.Clamp(column - 1, 0, Text.Length);
            var (number, start) = (Number, 0);
            for (var at = Text.IndexOf('\n'); at >= 0 && at < end; at = Text.IndexOf('\n', at + 1)) (number, start) = (number + 1, at + 1);
            return new(number, end - start + 1);
        }
    }

    /// <summary>Whether a text has turns at all, as far as that can be seen without reading it.</summary>
    public static bool Has(IReadOnlyList<string> text) => text.Any(line => line.Contains('{') && Begin().IsMatch(Calculated(line)));

    /// <summary>The names that the lines between the curly brackets have.</summary>
    public static IEnumerable<string> Names(Line line) => line.Text.Contains('{') && Begin().IsMatch(Calculated(line.Text)) ? Named().Matches(line.Text).Select(found => global::LiberaFx.Converter.Language.Words.Raw(found.Groups[1].Value) ?? found.Groups[1].Value) : [];

    [GeneratedRegex(@"[{;\n]\s*(`(?:[^`\\]|\\.)*`|[\p{L}_][\p{L}\p{N}_]*)\s*=(?!=)", RegexOptions.CultureInvariant)]
    private static partial Regex Named();

    /// <summary>The line of the text that reaches over a place, and whether the place is between its curly brackets.</summary>
    public static (Line Line, bool Inside) At(string text, int caret)
    {
        var number = text.AsSpan(0, caret).Count('\n') + 1;
        var line = Join(CodeText.Lines(text)).Last(line => line.Number <= number);
        if (!line.Text.Contains('{') || !Begin().IsMatch(Calculated(line.Text))) return (line, false);
        var start = caret == 0 ? 0 : text.LastIndexOf('\n', caret - 1) + 1;
        var depth = 0;
        foreach (var before in line.Text.Split('\n').Take(number - line.Number)) depth = Open(before, depth);
        return (line, Open(text[start..caret], depth) > 0);
    }

    public static IReadOnlyList<Line> Join(IReadOnlyList<string> text)
    {
        var lines = new List<Line>(text.Count);
        for (var index = 0; index < text.Count;)
        {
            var last = index;
            if (Open(text[index], 0) is > 0 and var depth && Begin().IsMatch(Calculated(text[index])))
            {
                while (depth > 0 && last + 1 < text.Count) depth = Open(text[++last], depth);
                // Somebody is typing: what stands behind is not in the brackets, at the latest from the next pin on.
                if (depth > 0)
                    for (last = index; last + 1 < text.Count && !Pin().IsMatch(text[last + 1]);) last++;
            }
            lines.Add(new(index + 1, last == index ? text[index] : string.Join('\n', text.Skip(index).Take(last - index + 1)), last - index + 1));
            index = last + 1;
        }
        return lines;
    }

    // How many curly brackets are open behind this line.
    private static int Open(string line, int depth)
    {
        foreach (var sign in Calculated(line))
            if (sign == '{') depth++;
            else if (sign == '}' && depth > 0) depth--;
        return depth;
    }

    // A line without what stands in quotes and behind //.
    private static string Calculated(string line)
    {
        if (line.AsSpan().IndexOfAny('\'', '`', '/') < 0) return line;
        var result = new System.Text.StringBuilder(line.Length);
        for (var at = 0; at < line.Length; at++)
        {
            if (line[at] == '/' && at + 1 < line.Length && line[at + 1] == '/') break;
            result.Append(line[at]);
            if (line[at] is not ('\'' or '`')) continue;
            var quote = line[at];
            for (at++; at < line.Length && line[at] != quote; at++)
                if (line[at] == '\\') at++;
            if (at < line.Length) result.Append(quote);
        }
        return result.ToString();
    }
}
