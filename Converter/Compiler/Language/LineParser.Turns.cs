using System.Globalization;
using LiberaFx.Models.Graph;

namespace LiberaFx.Converter.Language;

/// <summary>What a line of a Code node has to know of the text around it, to write its turns out (<see cref="CodeTurns"/>).</summary>
/// <param name="Types">The type of the value of a turn, by the line and the number of the block in it. Null while that is not known: then only the first turn is read, and its value is that of the block.</param>
internal sealed record TurnContext(IReadOnlyDictionary<string, string>? Types)
{
    /// <summary>The line that has a name outside of the brackets.</summary>
    public Func<string, int?> LineOf { get; init; } = static _ => null;
    /// <summary>Gets the names inside the brackets, with the column of the line that they stand in.</summary>
    public Action<string, int>? Inside { get; init; }
}

internal sealed partial class LineParser
{
    private sealed class Turn(int block, int index)
    {
        public int Block => block;
        public int Index => index;
        public int Calculations { get; set; }
        /// <summary>The lines in the brackets that have a name: where each one begins and ends.</summary>
        public Dictionary<string, (int From, int To)> Lines { get; } = new(StringComparer.Ordinal);
        public Dictionary<string, Operand> Values { get; } = new(StringComparer.Ordinal);
        public List<string> Open { get; } = [];
    }

    private TurnContext _turns = new(new Dictionary<string, string>());
    private Turn? _turn;
    private int _blocks, _plain;
    private string _own = "";

    /// <summary>The name that the type of a block's value has in <see cref="TurnContext.Types"/>, and the line that stands for it while it is not known.</summary>
    internal static string TurnValue(string line, int block) => $"{line}#{block}=";

    private string NextName() => _turn is { } turn ? $"{_own}#{CodeTurns.Part(turn.Block, turn.Index, ++turn.Calculations)}" : _nameOf(_plain++);

    // sum 8 { … }. Null when the word is an ordinary name or call: max(a, b).
    private Operand? Turns()
    {
        var word = Now;
        if (!_isCode || word.Kind != Kind.Word || !CodeTurns.Is(word.Text)) return null;
        if (Next.Is('(')) return EffectCalls.Find(word.Text) is null && !(_isPicture && EffectCalls.Find(CodePictures.Resolve(word.Text)) is not null)
            ? throw Error(word.Column, $"There is no call '{word.Text}'. 'a + b' adds two values, and '{word.Text} 8 {{ … }}' calculates in turns.") : null;
        if (Next.Is('{')) throw Error(Next.Column, $"How many turns? Write '{word.Text} 8 {{ … }}'.");
        if (Next.Kind != Kind.Number && !(Next.IsName && _tokens[_at + 2].Is('{'))) return null;
        if (!int.TryParse(Next.Text, NumberStyles.None, CultureInfo.InvariantCulture, out var count) || Next.Kind != Kind.Number || count is < 1 or > CodeTurns.Most)
            throw Error(Next.Column, $"The number of turns is a plain number from 1 to {CodeTurns.Most}.");
        _at += 2;
        var open = Now;
        if (!open.Is('{')) throw Error(open.Column, $"The turns stand in curly brackets: '{word.Text} {count} {{ … }}'.");
        if (_turn is not null) throw Error(word.Column, "One of these cannot stand inside another yet.");
        var (lines, value, end) = Inside(open);
        var block = ++_blocks;
        var type = _turns.Types?.GetValueOrDefault(TurnValue(_own, block));
        if (_turns.Types is null) count = 1;
        else if (type is not (null or "Float" or "FloatX2" or "FloatX3" or "FloatX4" or "Color" or "Int32"))
            throw Error(_tokens[value.From].Column, type == "Bool" ? "The value of a turn is true or false. Write 'x > 1 ? 1 : 0'." : $"'{word.Text}' takes numbers, vectors and colours, not {GraphNodeDefinition.DisplayPortType(type)}.");
        Operand? joined = null;
        for (var index = 0; index < count; index++)
        {
            Operand one;
            _turn = new(block, index);
            foreach (var (name, place) in lines) _turn.Lines.Add(name, place);
            try
            {
                // Those that nothing reads are calculations of the block too, and can have a mistake.
                foreach (var name in lines.Keys) InTurn(name);
                one = Plain(Whole(value));
                if (one is LiteralOperand literal) one = literal.Kind == LiteralKind.Bool && !_isPicture ? throw Error(literal.Column, "The value of a turn is true or false. Write 'x > 1 ? 1 : 0'.") : Constant(literal);
                // Add, Min and Max take numbers and vectors.
                if (type is "Color" or "Int32") one = Convert(type == "Color" ? GraphNodeKind.ColorToVector4 : new("Int32ToFloat"), one, word.Column);
            }
            catch (LineSyntaxException error) when (index > 0) { throw Error(error.Column, CodeTurns.Said(index, error.Message)); }
            finally { _turn = null; }
            if (_lines.Count > CodeText.MaxCalculations) throw Error(word.Column, $"A Code node has at most {CodeText.MaxCalculations} calculations.");
            joined = joined is null ? one : word.Text is "sum" or "average" ? Infix("+", word.Column, joined, one, word.Column) : Call(word.Text, joined, one);
        }
        if (_turns.Types is null) joined = Add(LineForm.Named, "", word.Column, [new(null, joined!, word.Column)], word.Column, TurnValue(_own, block));
        if (word.Text == "average" && count > 1) joined = Infix("/", word.Column, joined!, new LiteralOperand(LiteralKind.Number, count.ToString(CultureInfo.InvariantCulture), 1, null, word.Column), word.Column);
        if (type == "Color") joined = Convert(GraphNodeKind.Vector4ToColor, joined!, word.Column);
        _at = end + 1;
        return joined is WireOperand wire ? wire with { Column = word.Column } : joined;

        Operand Call(string name, Operand one, Operand other) => Add(LineForm.Call, _isPicture ? CodePictures.Resolve(name) : name, word.Column, [new(null, one, word.Column), new(null, other, word.Column)], word.Column);
    }

    private WireOperand Convert(GraphNodeKind kind, Operand value, int column) => Add(LineForm.Call, EffectCalls.Name(kind) ?? throw new InvalidOperationException($"'{kind.Value}' has no call."), column, [new(null, value, column)], column);

    // The lines from { to its }: those with a name, and the last one, which is the value.
    private (Dictionary<string, (int From, int To)> Lines, (int From, int To) Value, int End) Inside(Token open)
    {
        var (from, depth, end) = (_at + 1, 0, _at + 1);
        for (; _tokens[end].Kind != Kind.End && (depth > 0 || !_tokens[end].Is('}')); end++) depth += _tokens[end].Is('{') ? 1 : _tokens[end].Is('}') ? -1 : 0;
        if (_tokens[end].Kind == Kind.End) throw Error(open.Column, "This '{' is not closed: its '}' is missing.");
        var parts = new List<(int From, int To)>();
        for (var at = from; at <= end; at++)
        {
            depth += _tokens[at].Is('{') ? 1 : at < end && _tokens[at].Is('}') ? -1 : 0;
            if (at < end && (depth > 0 || !IsLineEnd(_tokens[at]))) continue;
            if (at > from) parts.Add((from, at));
            from = at + 1;
        }
        if (parts.Count == 0) throw Error(open.Column, "The curly brackets are empty. Write the value of a turn.");
        var lines = new Dictionary<string, (int From, int To)>(StringComparer.Ordinal);
        foreach (var (start, to) in parts)
        {
            var (first, second) = (_tokens[start], _tokens[start + 1]);
            if (first.Kind == Kind.Word && first.Text == "output" && second.IsName || first.IsName && second.Is(':')) throw Error(first.Column, "Inputs and outputs stand outside of the curly brackets.");
            var isLast = to == parts[^1].To;
            if (!first.IsName || !second.Is('='))
            {
                if (!isLast) throw Error(first.Column, "Only the last line in the curly brackets has no name: it is the value of the turn. Write 'name = …'.");
                continue;
            }
            if (isLast) throw Error(first.Column, $"The last line in the curly brackets is the value of the turn. Write '{first.Text}' below it.");
            if (first.Text == CodeTurns.Index) throw Error(first.Column, $"'{CodeTurns.Index}' is the number of the turn. Take another name.");
            if (string.IsNullOrWhiteSpace(first.Text)) throw Error(first.Column, "The name of the line is empty.");
            if (first.Text.Contains('#')) throw Error(first.Column, "The name of a line has no # here.");
            _content?.Line(first.Text, first.Column);
            if (_turns.LineOf(first.Text) is { } line) throw Error(first.Column, $"The name '{first.Text}' is taken by line {line}.");
            if (!lines.TryAdd(first.Text, (start + 2, to))) throw Error(first.Column, $"The name '{first.Text}' stands twice in the curly brackets.");
            _turns.Inside?.Invoke(first.Text, open.Column);
        }
        return (lines, parts[^1], end);
    }

    private static bool IsLineEnd(Token token) => token.Is('\n') || token.Is(';');

    private Operand Whole((int From, int To) place)
    {
        var before = _at;
        _at = place.From;
        var value = Whole();
        if (_at != place.To) throw Wrong($"{Now} is too much here.");
        _at = before;
        return value;
    }

    // The value of a name in the brackets; the line that has it may stand further down.
    private Operand InTurn(string name, int column = 0)
    {
        var turn = _turn!;
        if (turn.Values.TryGetValue(name, out var known)) return known;
        if (turn.Open.IndexOf(name) is >= 0 and var at)
            throw Error(column, at == turn.Open.Count - 1 ? "A line cannot use its own value." : $"These lines need each other's values: {EffectReader.List(turn.Open.Skip(at))}. One of them has to begin.");
        turn.Open.Add(name);
        var value = Whole(turn.Lines[name]);
        turn.Open.RemoveAt(turn.Open.Count - 1);
        return turn.Values[name] = value;
    }

    /// <summary>A name that means something only in the brackets, or null.</summary>
    private Operand? InBrackets(WireOperand wire)
    {
        if (_turn is not { } turn) return null;
        if (wire.Name == CodeTurns.Index)
        {
            if (_turns.LineOf(wire.Name) is { } line) throw Error(wire.Column, $"The name '{CodeTurns.Index}' is taken by line {line}, and in the curly brackets it is the number of the turn.");
            return wire.Pin is null ? new LiteralOperand(LiteralKind.Number, turn.Index.ToString(CultureInfo.InvariantCulture), 1, null, wire.Column) : throw Error(wire.Column, $"'{CodeTurns.Index}' is one number and has no parts.");
        }
        if (!turn.Lines.ContainsKey(wire.Name)) return null;
        var place = _at;
        var value = InTurn(wire.Name, wire.Column);
        _at = place;
        if (value is not WireOperand source) return wire.Pin is null ? value with { Column = wire.Column } : throw Error(wire.Column, $"'{wire.Name}' is a fixed value here and has no parts.");
        source = source with { Column = wire.Column, Pin = wire.Pin is null ? source.Pin : source.Pin is null ? wire.Pin : $"{source.Pin}.{wire.Pin}" };
        if (wire.Pin is null || _lines.FirstOrDefault(line => line.Name == source.Name) is not { } made) return wire.Pin is null ? source : _found?.Invoke(this, source) ?? source;
        // A calculation of this turn: no line of the text has it.
        return _isPicture && CodePictures.Part(source, made.Form == LineForm.Call ? EffectCalls.Find(made.Word) : null) is var (channel, of) ? Extra(LineForm.Call, channel, wire.Column, of) : source;
    }
}
