using System.Globalization;
using System.Text;
using System.Text.RegularExpressions;

namespace LiberaFx.Converter.Language;

/// <summary>What a line of the effect language says (#395, docs/design/effect-ir.md section 1.2).</summary>
internal enum LineForm
{
    /// <summary><c>name = call(argument, pin: value)</c>, or without a name when nobody reads it.</summary>
    Call,
    /// <summary><c>name = a * b</c></summary>
    Infix,
    /// <summary><c>name = 1.6</c></summary>
    Value,
    /// <summary><c>name = line.pin</c>: a value gets a name (<see cref="NamedValues"/>).</summary>
    Named,
    /// <summary><c>name : input Float = 0</c></summary>
    Input,
    /// <summary><c>name : capture Vector3</c></summary>
    Capture,
    /// <summary><c>signal Name : WorldPosition</c></summary>
    Signal,
    /// <summary><c>output name = value</c></summary>
    Output,
    /// <summary><c>on name {</c></summary>
    On,
    /// <summary><c>}</c></summary>
    End
}

internal enum LiteralKind { Number, Text, Bool, Tuple, Choice, Data }

internal abstract record Operand(int Column);
/// <summary>The value of another line. <paramref name="Pin"/> is written as in the text (<see cref="Words.Pin"/>), null for its first output.</summary>
internal sealed record WireOperand(string Name, string? Pin, int Column) : Operand(Column);
/// <summary>A value that stands in the line itself. <paramref name="Json"/> is its JSON text, for a choice its name or number.</summary>
internal sealed record LiteralOperand(LiteralKind Kind, string Json, int Count, string? Type, int Column) : Operand(Column);
/// <summary>One argument of a call. <paramref name="Pin"/> is null when it has no name.</summary>
internal sealed record LineArgument(string? Pin, Operand Value, int Column);

/// <summary>A line that was read. <see cref="Word"/> is the call, the operator or the type.</summary>
internal sealed record EffectLine(LineForm Form, string? Name, string Word, int WordColumn, IReadOnlyList<LineArgument> Arguments)
{
    /// <summary>Written as <c>c ? a : b</c> (<see cref="CodeSigns"/>): the condition has to be true or false.</summary>
    public bool IsChoice { get; init; }
}

/// <summary>A line that is not in the language, with the column (from 1) where that shows.</summary>
internal sealed class LineSyntaxException(int column, string message) : Exception(message)
{
    public int Column { get; } = column;
}

/// <summary>The words of the language: how names and texts are written, and which names need quotes.</summary>
internal static partial class Words
{
    /// <summary>Types that can stand before a value, when it is not the one that the pin takes: <c>mode: int 1</c>.</summary>
    public static readonly IReadOnlySet<string> Types = new HashSet<string>(StringComparer.Ordinal)
        { "scalar", "int", "bool", "string", "vector2", "vector3", "vector4", "color" };
    /// <summary>A number has the word of its card and of an input; a value in a file says float.</summary>
    public static string ValueType(string word) => word == "scalar" ? "float" : word;
    public static string TypeWord(string type) => type == "float" ? "scalar" : type;
    /// <summary>A type is no kept word: it is one only with a constant directly behind it, where a name never has one. A minus is none, so <c>scalar -1</c> takes one from
    /// the line scalar, and the number is <c>scalar (-1)</c>.</summary>
    public static string TypeHint(string name) => !Types.Contains(name) ? "" : name switch
    {
        "scalar" or "int" => $" For a number write {name} (-1).",
        "bool" => " For a value write bool true.",
        "string" => " For a text write string 'a'.",
        _ => $" For a constant write {name} ({string.Join(", ", Enumerable.Range(1, name == "color" ? 4 : name[^1] - '0'))})."
    };
    private static readonly HashSet<string> Kept = new(StringComparer.Ordinal) { "on", "input", "output", "capture", "signal", "true", "false", "and", "or", "not" };

    [GeneratedRegex(@"^-?(0|[1-9][0-9]*)(\.[0-9]+)?([eE][+-]?[0-9]+)?\z", RegexOptions.CultureInvariant)]
    public static partial Regex Number();

    public static bool IsStart(char c) => char.IsLetter(c) || c == '_';
    public static bool IsPart(char c) => char.IsLetterOrDigit(c) || c == '_' ||
        char.GetUnicodeCategory(c) is UnicodeCategory.NonSpacingMark or UnicodeCategory.SpacingCombiningMark;
    public static bool IsPlain(string name) => name.Length > 0 && IsStart(name[0]) && name.All(IsPart);
    public static bool IsKept(string name) => Kept.Contains(name);

    /// <summary>A constant with its type.</summary>
    public static string Typed(string word, string constant) => constant[0] == '-' ? $"{word} ({constant})" : $"{word} {constant}";

    /// <summary>A name as the text has it: as it is, or in backticks when it is no plain word.</summary>
    public static string Name(string name) => IsPlain(name) && !IsKept(name) ? name : Quote(name, '`');
    /// <summary>The same for a pin or a choice, which stand where no word of the language can.</summary>
    public static string Pin(string name) => IsPlain(name) ? name : Quote(name, '`');
    public static string Text(string text) => Quote(text, '\'');
    /// <summary>Words that can stand after the name of a line: <c>name.words</c>.</summary>
    public static bool IsPath(string words)
    {
        try { return LineParser.Parse($"on a.{words} {{").Arguments[0].Value is WireOperand { Pin: { } pin } && pin == words; }
        catch (LineSyntaxException) { return false; }
    }
    /// <summary>The other way: what a pin of the text is called when nothing is known about it. Empty is the one without an id (null).</summary>
    public static string? Raw(string pin)
    {
        if (pin.StartsWith('`'))
        {
            var at = 0;
            var name = LineParser.Quoted(pin, ref at, '`');
            if (at == pin.Length) return name.Length == 0 ? null : name;
        }
        return pin;
    }

    private static string Quote(string text, char quote)
    {
        var result = new StringBuilder(text.Length + 2).Append(quote);
        for (var index = 0; index < text.Length; index++)
        {
            var c = text[index];
            if (c == quote || c == '\\') result.Append('\\').Append(c);
            else if (c == '\n') result.Append("\\n");
            else if (c == '\r') result.Append("\\r");
            else if (c == '\t') result.Append("\\t");
            else if (char.IsHighSurrogate(c) && index + 1 < text.Length && char.IsLowSurrogate(text[index + 1])) result.Append(c).Append(text[++index]);
            // Half a character cannot be saved, and the others here would not be seen.
            else if (char.IsSurrogate(c) || char.IsControl(c) || c is '\u2028' or '\u2029' or '\uFEFF') result.Append(CultureInfo.InvariantCulture, $"\\u{(int)c:x4}");
            else result.Append(c);
        }
        return result.Append(quote).ToString();
    }
}

/// <summary>Reads one line. There are no expressions inside others in a graph, so nothing here calls itself and no line is too deep.
/// Only the text of a number field has them (LineParser.Expression.cs), with a limit.</summary>
internal sealed partial class LineParser
{
    private enum Kind { Word, Name, Text, Number, Sign, End }
    private readonly record struct Token(Kind Kind, string Text, int Column)
    {
        public bool Is(char sign) => Kind == Kind.Sign && Text.Length == 1 && Text[0] == sign;
        public bool IsName => Kind is Kind.Word or Kind.Name;
        public override string ToString() => Kind == Kind.End || Is('\n') ? "the end of the line" : $"'{(Text.Length <= 40 ? Text : Text[..40] + "…")}'";
    }

    private readonly List<Token> _tokens = [];
    private int _at;

    private LineParser(string line) => Scan(line);

    /// <summary>Throws <see cref="LineSyntaxException"/> for what is not in the language.</summary>
    public static EffectLine Parse(string line)
    {
        var parser = new LineParser(line);
        var result = parser.Line();
        if (parser.Now.Kind != Kind.End) throw parser.Wrong($"{parser.Now} is too much here. One line is one node.");
        return result;
    }

    private Token Now => _tokens[_at];
    private Token Next => _tokens[Math.Min(_at + 1, _tokens.Count - 1)];
    internal static LineSyntaxException Error(int column, string message) => new(column, message);
    private LineSyntaxException Wrong(string message) => Error(Now.Column, message);

    private Token Take()
    {
        var token = Now;
        if (token.Kind != Kind.End) _at++;
        return token;
    }

    private void Need(char sign, string after)
    {
        if (!Now.Is(sign)) throw Wrong($"'{sign}' is missing {after}; here is {Now}.");
        _at++;
    }

    private string Name(string what) => Now.IsName ? Take().Text : throw Wrong($"{what} is missing; here is {Now}.");

    private EffectLine Line()
    {
        var first = Now;
        if (first.Is('}'))
        {
            _at++;
            return new(LineForm.End, null, "}", first.Column, []);
        }
        if (first.Kind == Kind.Word && Next.IsName)
            switch (first.Text)
            {
                case "on":
                    _at++;
                    var signal = Wire();
                    Need('{', "after the name of the Signal");
                    return new(LineForm.On, null, "on", first.Column, [new(null, signal, signal.Column)]);
                case "signal":
                {
                    _at++;
                    var name = Name("The name of the Signal");
                    var type = Now;
                    if (type.Kind == Kind.End) return new(LineForm.Signal, name, "", type.Column, []);
                    Need(':', "before the type of the Signal");
                    type = Now;
                    return new(LineForm.Signal, name, Name("The type of the Signal"), type.Column, []);
                }
                case "output":
                {
                    _at++;
                    var name = Name("The name of the output");
                    Need('=', "after the name of the output");
                    var at = Now.Column;
                    return Operand() is WireOperand value ? new(LineForm.Output, name, "output", first.Column, [new(null, value, at)])
                        : throw Error(at, "An output takes the value of a line. Give the value a line of its own.");
                }
            }
        if (first.IsName && Next.Is(':'))
        {
            _at += 2;
            var word = Now;
            var form = word.Kind == Kind.Word && word.Text == "input" ? LineForm.Input : word.Kind == Kind.Word && word.Text == "capture" ? LineForm.Capture
                : throw Wrong($"'input' or 'capture' is missing after ':'; here is {word}.");
            _at++;
            var type = Now;
            var typeName = Name("The type of the input");
            if (Now.Kind == Kind.End) return new(form, first.Text, typeName, type.Column, []);
            Need('=', "before the value of the input");
            var at = Now.Column;
            return Operand() is LiteralOperand value ? new(form, first.Text, typeName, type.Column, [new(null, value, at)])
                : throw Error(at, "An input starts with a fixed value, not with that of another line.");
        }
        if (first.IsName && Next.Is('='))
        {
            _at += 2;
            return Expression(first.Text);
        }
        return IsCall() ? Call(null) : throw Error(first.Column, first.Kind == Kind.End ? "The line is empty." : NoLine);
    }

    private const string NoLine = "This is no line of the language. A line is 'name = …', 'call(…)', 'name : input Type', 'name : capture Type', 'output name = …', 'signal name', 'on name {' or '}'.";

    private EffectLine Expression(string name)
    {
        if (IsCall()) return Call(name);
        var start = Now.Column;
        var left = Operand();
        var sign = Now;
        if (sign.Kind == Kind.End)
            return new(left is LiteralOperand ? LineForm.Value : LineForm.Named, name, "", start, [new(null, left, start)]);
        if (!IsOperator(sign)) throw Wrong($"+, -, * or / is expected; here is {sign}.");
        _at++;
        var at = Now.Column;
        var right = Operand();
        if (IsOperator(Now)) throw Wrong("One line is one node: give each calculation a line of its own.");
        return new(LineForm.Infix, name, sign.Text, sign.Column, [new(null, left, start), new(null, right, at)]);
    }

    private static bool IsOperator(Token token) => token.Is('+') || token.Is('-') || token.Is('*') || token.Is('/');

    /// <summary><c>scalar (-1)</c></summary>
    private bool IsNumber(int at)
    {
        if (_tokens[at] is not { Kind: Kind.Word, Text: "scalar" or "int" } || !_tokens[at + 1].Is('(')) return false;
        at += _tokens[at + 2].Is('-') ? 3 : 2;
        return _tokens[at].Kind == Kind.Number && _tokens[at + 1].Is(')');
    }

    private bool IsCall()
    {
        var at = _at;
        if (_tokens[at].Kind != Kind.Word || IsNumber(at)) return false;
        while (_tokens[at + 1].Is('.') && _tokens[at + 2].Kind == Kind.Word) at += 2;
        return _tokens[at + 1].Is('(');
    }

    private EffectLine Call(string? name)
    {
        var start = Now.Column;
        var word = Take().Text;
        while (Now.Is('.'))
        {
            _at++;
            word += "." + Take().Text;
        }
        Need('(', "after the call");
        var arguments = new List<LineArgument>();
        while (!Now.Is(')'))
        {
            var at = Now.Column;
            string? pin = null;
            var before = _at;
            if (Now.IsName)
            {
                pin = Path();
                if (Now.Is(':')) _at++;
                else (pin, _at) = (null, before);
            }
            var value = Operand();
            if (pin is null && arguments.Any(item => item.Pin is not null)) throw Error(at, "A value without a name of its pin stands before those that have one.");
            arguments.Add(new(pin, value, at));
            if (Now.Is(',')) _at++;
            else if (!Now.Is(')')) throw Wrong(IsOperator(Now) ? "One line is one node: give the calculation a line of its own." + (Now.Is('-') && value is WireOperand { Pin: null } wire ? Words.TypeHint(wire.Name) : "") : $"',' or ')' is missing; here is {Now}.");
        }
        _at++;
        return new(LineForm.Call, name, word, start, arguments);
    }

    /// <summary><c>name.name</c>, as the text has it.</summary>
    private string Path()
    {
        var path = Words.Pin(Name("A name"));
        while (Now.Is('.'))
        {
            _at++;
            path += "." + Words.Pin(Name("The name of a pin"));
        }
        return path;
    }

    private WireOperand Wire()
    {
        var at = Now.Column;
        var name = Name("The name of a line");
        if (!Now.Is('.')) return new(name, null, at);
        _at++;
        return new(name, Path(), at);
    }

    private Operand Operand()
    {
        var first = Now;
        string? type = null;
        if (first.Kind == Kind.Word && Words.Types.Contains(first.Text) &&
            (Next.Kind is Kind.Number or Kind.Text || Next.Is('(') || Next.Kind == Kind.Word && Next.Text is "true" or "false"))
        {
            var isNumber = IsNumber(_at);
            type = Words.ValueType(first.Text);
            _at++;
            if (isNumber)
            {
                _at++;
                var number = new LiteralOperand(LiteralKind.Number, Number(), 1, type, first.Column);
                _at++;
                return number;
            }
        }
        var token = Now;
        if (token.Kind == Kind.Number || token.Is('-')) return new LiteralOperand(LiteralKind.Number, Number(), 1, type, first.Column);
        if (token.Kind == Kind.Text)
        {
            _at++;
            return new LiteralOperand(LiteralKind.Text, System.Text.Json.JsonSerializer.Serialize(token.Text), 1, type, first.Column);
        }
        if (token.Kind == Kind.Word && token.Text is "true" or "false")
        {
            _at++;
            return new LiteralOperand(LiteralKind.Bool, token.Text, 1, type, first.Column);
        }
        if (token.Is('('))
        {
            _at++;
            var numbers = new List<string>();
            do
            {
                if (numbers.Count > 0) _at++;
                if (Now.Kind != Kind.Number && !Now.Is('-')) throw Wrong(Now.IsName || Now.Is('(')
                    ? "Only numbers stand in brackets. One line is one node: give each calculation a line of its own." : $"A number is missing; here is {Now}.");
                numbers.Add(Number());
            }
            while (Now.Is(','));
            if (IsOperator(Now)) throw Wrong("Only numbers stand in brackets. One line is one node: give each calculation a line of its own.");
            Need(')', "after the numbers");
            if (numbers.Count is < 2 or > 4) throw Error(token.Column, $"A vector has 2, 3 or 4 numbers, not {numbers.Count}.");
            return new LiteralOperand(LiteralKind.Tuple, "[" + string.Join(",", numbers) + "]", numbers.Count, type, first.Column);
        }
        if (token.Is('.'))
        {
            _at++;
            if (!Now.Is('#')) return new LiteralOperand(LiteralKind.Choice, Name("The name of a choice"), 1, null, first.Column);
            _at++;
            return new LiteralOperand(LiteralKind.Choice, "#" + Number(), 1, null, first.Column);
        }
        if (token.Is('@'))
        {
            _at++;
            return new LiteralOperand(LiteralKind.Data, "", 1, null, first.Column);
        }
        if (IsCall()) throw Wrong("One line is one node: give the call a line of its own and use its name here.");
        return token.IsName ? Wire() : throw Wrong($"A value is missing; here is {token}.");
    }

    private string Number()
    {
        var minus = Now.Is('-');
        var at = Now.Column;
        if (minus) _at++;
        if (Now.Kind != Kind.Number) throw Wrong($"A number is missing; here is {Now}.");
        if (minus && Now.Column != at + 1) throw Error(at, "The minus of a number stands directly before it.");
        return (minus ? "-" : "") + Take().Text;
    }

    private void Scan(string line)
    {
        var at = 0;
        while (at < line.Length)
        {
            var c = line[at];
            var start = at;
            // Only between the curly brackets of a Code node (CodeTurns) has the text of a line more than one.
            if (_isCode && (c == '\n' || c == ';' && _tokens.Any(token => token.Is('{'))))
            {
                _tokens.Add(new(Kind.Sign, c.ToString(), start + 1));
                at++;
            }
            else if (char.IsWhiteSpace(c)) at++;
            else if (_isCode && c == '/' && at + 1 < line.Length && line[at + 1] == '/')
            {
                at = line.IndexOf('\n', at);
                if (at < 0) break;
            }
            else if (Words.IsStart(c))
            {
                while (at < line.Length && Words.IsPart(line[at])) at++;
                _tokens.Add(new(Kind.Word, line[start..at], start + 1));
            }
            else if (char.IsAsciiDigit(c))
            {
                while (at < line.Length && (char.IsAsciiLetterOrDigit(line[at]) || line[at] == '.' && at + 1 < line.Length && char.IsAsciiDigit(line[at + 1]) ||
                    line[at] is '+' or '-' && line[at - 1] is 'e' or 'E' && line[at] is '+' or '-')) at++;
                var number = line[start..at];
                if (!Words.Number().IsMatch(number)) throw Error(start + 1, $"'{(number.Length <= 40 ? number : number[..40] + "…")}' is no number.");
                if (!double.IsFinite(double.Parse(number, NumberStyles.Float, CultureInfo.InvariantCulture))) throw Error(start + 1, "The number is too large.");
                _tokens.Add(new(Kind.Number, number, start + 1));
            }
            else if (c is '\'' or '`')
            {
                var text = Quoted(line, ref at, c);
                _tokens.Add(new(c == '`' ? Kind.Name : Kind.Text, text, start + 1));
            }
            else if (_isCode && at + 1 < line.Length && line[at..(at + 2)] is "<=" or ">=" or "==" or "!=")
            {
                _tokens.Add(new(Kind.Sign, line[at..(at + 2)], start + 1));
                at += 2;
            }
            else if (_isCode && c is '&' or '|' or '!')
                throw Error(start + 1, $"'{(at + 1 < line.Length && line[at + 1] == c ? $"{c}{c}" : c)}' is written '{(c == '&' ? "and" : c == '|' ? "or" : "not")}' here.");
            else if ("=:,.(){}+-*/@#".Contains(c) || _isCode && c is '<' or '>' or '?')
            {
                _tokens.Add(new(Kind.Sign, c.ToString(), start + 1));
                at++;
            }
            else throw Error(start + 1, c == '"' ? "Text stands in single quotes: 'text'." : $"'{c}' does not belong to the language.");
        }
        // Two, so that looking ahead never leaves the list.
        _tokens.Add(new(Kind.End, "", line.Length + 1));
        _tokens.Add(new(Kind.End, "", line.Length + 1));
    }

    internal static string Quoted(string line, ref int at, char quote)
    {
        var start = at++;
        var text = new StringBuilder();
        while (at < line.Length && line[at] != quote)
        {
            var c = line[at++];
            if (c != '\\')
            {
                text.Append(c);
                continue;
            }
            if (at == line.Length) break;
            var escape = line[at++];
            if (escape == 'u')
            {
                if (at + 4 > line.Length || !ushort.TryParse(line.AsSpan(at, 4), NumberStyles.AllowHexSpecifier, CultureInfo.InvariantCulture, out var code))
                    throw Error(at - 1, "Four hexadecimal digits belong after \\u.");
                text.Append((char)code);
                at += 4;
            }
            else text.Append(escape switch
            {
                'n' => '\n', 'r' => '\r', 't' => '\t', '\\' or '\'' or '`' => escape,
                _ => throw Error(at - 1, $"\\{escape} is no known sign. A backslash is written \\\\.")
            });
        }
        if (at >= line.Length) throw Error(start + 1, $"The closing {quote} is missing.");
        at++;
        var result = text.ToString();
        for (var index = 0; index < result.Length; index++)
            if (char.IsHighSurrogate(result[index]) && index + 1 < result.Length && char.IsLowSurrogate(result[index + 1])) index++;
            else if (char.IsSurrogate(result[index])) throw Error(start + 1, "The text has half a character (\\ud800 to \\udfff without its other half).");
        return result;
    }
}
