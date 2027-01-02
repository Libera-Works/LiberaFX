using System.Globalization;
using System.Text;
using System.Text.RegularExpressions;
using LiberaFx.Converter.Language;
using LiberaFx.Models.Graph;

namespace LiberaFx.Services.Language;

/// <summary>An input or output in the text of a Code node. <paramref name="Value"/> is the text behind its "=", and empty when there is none.</summary>
/// <param name="Type">As it stands in the text. Empty for an output: its type follows from its value.</param>
internal sealed record CodePin(int Line, bool IsInput, string Name, string Type, string Value);

/// <summary>#612: what the Inspector does with the inputs and outputs of a Code node, each as a change of the text that touches no other line than it has to. The text stays the only place that says what the pins are.</summary>
internal static partial class CodePins
{
    private const string Name = @"`(?:[^`\\]|\\.)*`|[\p{L}_][\p{L}\p{N}_]*";

    [GeneratedRegex(@"^(?<lead>\s*)(?<name>" + Name + @")(?<mid>\s*:\s*input\s+)(?<type>[\p{L}_][\p{L}\p{N}_.]*)(?:(?<is>\s*=\s*)(?<value>.*?))?(?<rest>\s*)$", RegexOptions.CultureInvariant)]
    private static partial Regex Input();

    [GeneratedRegex(@"^(?<lead>\s*output\s+)(?<name>" + Name + @")(?<is>\s*=\s*)(?<value>.*?)(?<rest>\s*)$", RegexOptions.CultureInvariant | RegexOptions.Singleline)]
    private static partial Regex Output();

    [GeneratedRegex(@"\G(?:true|false)\b", RegexOptions.CultureInvariant)]
    private static partial Regex TrueOrFalse();

    /// <summary>The types that an input can have, as the text says them.</summary>
    public static IReadOnlyList<string> Types { get; } = [.. new[] { "Float", "Int32", "Bool", "FloatX2", "FloatX3", "FloatX4", "Color", "Matrix" }.Select(TypeWord)];

    /// <summary>A type as the text says it: Scalar, Vector3, Int.</summary>
    public static string TypeWord(string portType) => GraphNodeDefinition.Find(new("GroupInput" + portType)) is { } input && EffectCalls.TypeWord(input, "GroupInput") is { } word ? word : GraphNodeDefinition.DisplayPortType(portType);

    public static IReadOnlyList<CodePin> Of(string text)
    {
        var pins = new List<CodePin>();
        foreach (var line in Joined(text))
            if (Match(line.Text, out var isInput, out _) is { } found)
                pins.Add(new(line.Number - 1, isInput, Words.Raw(found.Groups["name"].Value) ?? found.Groups["name"].Value, isInput ? found.Groups["type"].Value : "", found.Groups["value"].Value));
        return pins;
    }

    public static string WithValue(string text, CodePin pin, string value) => Change(text, pin, (found, _) => value.Trim() is { Length: > 0 } said
        ? Head(found) + (found.Groups["is"].Success ? found.Groups["is"].Value : " = ") + said + found.Groups["rest"].Value
        : pin.IsInput ? Head(found) + found.Groups["rest"].Value : null);

    /// <summary>Another type keeps the value as far as it says something in it: a number fills a vector.</summary>
    public static string WithType(string text, CodePin pin, string type)
    {
        if (!pin.IsInput || type == pin.Type) return text;
        var value = ValueFor(type, pin.Value);
        return Change(text, pin, (found, _) => found.Groups["lead"].Value + found.Groups["name"].Value + found.Groups["mid"].Value + type +
            (value is null ? "" : (found.Groups["is"].Success ? found.Groups["is"].Value : " = ") + value) + found.Groups["rest"].Value);
    }

    private static string? ValueFor(string type, string value)
    {
        var numbers = value.Trim('(', ')', ' ').Split(',').Select(part => double.TryParse(part, NumberStyles.Float, CultureInfo.InvariantCulture, out var number) ? number : (double?)null).ToArray();
        var known = numbers.All(number => number is not null);
        var first = known ? numbers[0]!.Value : 0;
        string Say(double number) => number.ToString("0.######", CultureInfo.InvariantCulture);
        string Fill(int count, double last) => "(" + string.Join(", ", Enumerable.Range(0, count).Select(index => Say(known && numbers.Length > index ? numbers[index]!.Value : index == 3 ? last : first))) + ")";
        return type switch
        {
            "Scalar" => Say(first),
            "Bool" => value == "true" || known && first != 0 ? "true" : "false",
            "Vector2" => Fill(2, 0),
            "Vector3" => Fill(3, 0),
            "Vector4" => Fill(4, first),
            "Color" => Fill(4, 1),
            "Matrix" => null,
            _ => Say(Math.Round(first))
        };
    }

    /// <summary>A new line behind the last pin of its kind, with a name that no line has.</summary>
    public static string Add(string text, bool isInput)
    {
        var lines = Lines(text).ToList();
        var pins = Of(text);
        var name = Free(text, isInput ? "input1" : "output1");
        var line = isInput ? $"{name} : input Scalar = 0" : $"output {name} = 0";
        if (lines is [""]) lines.Clear();
        int at;
        if (pins.LastOrDefault(pin => pin.IsInput == isInput) is { } last) at = last.Line + CountOf(text, last);
        else if (isInput)
        {
            // Under what is said about the whole text at its top.
            for (at = 0; at < lines.Count && lines[at].TrimStart().StartsWith("//", StringComparison.Ordinal);) at++;
            if (at < lines.Count && lines[at].Length > 0) lines.Insert(at, "");
        }
        else
        {
            // Behind everything, with an empty line between. Nothing that stands there goes.
            if (lines.Count > 0) lines.Add("");
            at = lines.Count;
        }
        lines.Insert(at, line);
        return string.Join('\n', lines);
    }

    public static string Remove(string text, CodePin pin)
    {
        var lines = Lines(text).ToList();
        lines.RemoveRange(pin.Line, CountOf(text, pin));
        return string.Join('\n', lines);
    }

    /// <summary>Changes places with the next pin of its kind. What stands between them stays.</summary>
    public static string Move(string text, CodePin pin, int step)
    {
        var pins = Of(text).Where(other => other.IsInput == pin.IsInput).ToList();
        var at = pins.FindIndex(other => other.Line == pin.Line) + step;
        if (at < 0 || at >= pins.Count) return text;
        var lines = Joined(text).ToArray();
        var (one, other) = (Array.FindIndex(lines, line => line.Number == pin.Line + 1), Array.FindIndex(lines, line => line.Number == pins[at].Line + 1));
        (lines[one], lines[other]) = (lines[other], lines[one]);
        return string.Join('\n', lines.Select(line => line.Text));
    }

    /// <summary>What the comments say; one behind a line with the name of the line.</summary>
    public static IReadOnlyList<string> Comments(string text)
    {
        var said = new List<string>();
        foreach (var line in Lines(text))
        {
            var at = CommentAt(line);
            if (at >= line.Length || line[(at + 2)..].Trim() is not { Length: > 0 } words) continue;
            said.Add(line[..at].Trim().Length > 0 && EffectReader.Guess(line) is { } name ? $"{name}: {words}" : words);
        }
        return said;
    }

    /// <summary>The names that the lines of a text have, those between curly brackets too, and "index" when there are turns.</summary>
    public static IEnumerable<string> Names(string text)
    {
        var lines = Joined(text);
        var names = lines.Where(line => !line.Text.TrimStart().StartsWith("//", StringComparison.Ordinal)).SelectMany(line => CodeTurns.Names(line).Append(EffectReader.Guess(line.Text))).OfType<string>();
        return CodeTurns.Has(Lines(text)) ? names.Append(CodeTurns.Index) : names;
    }

    /// <summary>Another name for the pin, and for everything in the text that reads it. Null when the name is empty or taken.</summary>
    public static string? Rename(string text, CodePin pin, string name)
    {
        name = name.Trim();
        if (name == pin.Name) return text;
        if (name.Length == 0 || name.Contains('#') || Names(text).Contains(name, StringComparer.Ordinal)) return null;
        var lines = Lines(Change(text, pin, (found, _) => found.Groups["lead"].Value + Words.Name(name) + found.Value[(found.Groups["name"].Index + found.Groups["name"].Length)..]));
        for (var index = 0; index < lines.Length; index++) lines[index] = Reads(lines[index], pin.Name, Words.Name(name), index == pin.Line);
        return string.Join('\n', lines);
    }

    // Each word of a line that reads the old name gets the new one: no comment, no text in quotes, no call, no name of an argument, and nothing behind a dot.
    private static string Reads(string line, string old, string now, bool isOwn)
    {
        var result = new StringBuilder();
        var choices = new Stack<int>([0]); // how many "?" wait for their ":" in each bracket
        var afterDot = false;
        var start = true; // the name of the line itself
        for (var at = 0; at < line.Length;)
        {
            var c = line[at];
            if (c == '/' && at + 1 < line.Length && line[at + 1] == '/') return result.Append(line, at, line.Length - at).ToString();
            if (c is '\'' or '`' || Words.IsStart(c))
            {
                var end = at + 1;
                var isOpen = false; // somebody is typing a name in backticks
                if (c is '\'' or '`')
                {
                    while (end < line.Length && line[end] != c) end += line[end] == '\\' ? 2 : 1;
                    isOpen = end >= line.Length;
                    end = Math.Min(end + 1, line.Length);
                }
                else while (end < line.Length && Words.IsPart(line[end])) end++;
                var word = line[at..end];
                var next = end;
                while (next < line.Length && line[next] == ' ') next++;
                var follows = next < line.Length ? line[next] : '\0';
                var isLabel = follows == ':' && choices.Peek() == 0;
                // 'scalar 2' is a number, also where a line is called scalar.
                var isType = Words.Types.Contains(word) && next < line.Length && (char.IsAsciiDigit(follows) || follows == '\'' || TrueOrFalse().IsMatch(line, next));
                var reads = !isType && c != '\'' && !isOpen && !afterDot && !isLabel && follows != '(' && !(start && (isOwn || follows == '=')) && (Words.Raw(word) ?? word) == old;
                result.Append(reads ? now : word);
                if (!(start && word == "output")) start = false;
                afterDot = false;
                at = end;
                continue;
            }
            if (c == '(') choices.Push(0);
            else if (c == ')' && choices.Count > 1) choices.Pop();
            else if (c == '?') choices.Push(choices.Pop() + 1);
            else if (c == ':' && choices.Peek() > 0) choices.Push(choices.Pop() - 1);
            if (c != ' ') (afterDot, start) = (c == '.' && at > 0 && !char.IsAsciiDigit(line[at - 1]), false);
            result.Append(c);
            at++;
        }
        return result.ToString();
    }

    private static string Free(string text, string name)
    {
        var taken = Names(text).ToHashSet(StringComparer.Ordinal);
        var stem = name.TrimEnd('1');
        for (var number = 1; ; number++)
            if (!taken.Contains(stem + number)) return stem + number;
    }

    private static string Head(Match found) => found.Groups["lead"].Value + found.Groups["name"].Value + (found.Groups["mid"].Success ? found.Groups["mid"].Value + found.Groups["type"].Value : "");

    private static string Change(string text, CodePin pin, Func<Match, string, string?> change)
    {
        var lines = Joined(text).ToArray();
        var at = Array.FindIndex(lines, line => line.Number == pin.Line + 1);
        if (at < 0 || Match(lines[at].Text, out _, out var comment) is not { } found) return text;
        lines[at] = lines[at] with { Text = (change(found, comment) ?? found.Value) + comment };
        return string.Join('\n', lines.Select(line => line.Text));
    }

    private static Match? Match(string line, out bool isInput, out string comment)
    {
        var end = line.Contains('\n') ? line.Length : CommentAt(line); // what stands between curly brackets has comments of its own
        (var code, comment) = (line[..end], line[end..]);
        isInput = true;
        if (Input().Match(code) is { Success: true } input) return input;
        isInput = false;
        return Output().Match(code) is { Success: true } output ? output : null;
    }

    /// <summary>Where the comment of a line begins; its length when there is none.</summary>
    internal static int CommentAt(string line)
    {
        for (var at = 0; at < line.Length; at++)
        {
            if (line[at] is '\'' or '`')
            {
                var quote = line[at];
                for (at++; at < line.Length && line[at] != quote; at++)
                    if (line[at] == '\\') at++;
            }
            else if (line[at] == '/' && at + 1 < line.Length && line[at + 1] == '/') return at;
        }
        return line.Length;
    }

    internal static string[] Lines(string text) => CodeText.Lines(text);
    // With all that stands in the curly brackets of a line.
    private static IReadOnlyList<CodeTurns.Line> Joined(string text) => CodeTurns.Join(Lines(text));
    private static int CountOf(string text, CodePin pin) => Joined(text).FirstOrDefault(line => line.Number == pin.Line + 1)?.Count ?? 1;
}
