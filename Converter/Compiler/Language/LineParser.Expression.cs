using LiberaFx.Models.Graph;

namespace LiberaFx.Converter.Language;

/// <summary>The expression of a number field (<see cref="EffectExpression"/>): calculations and calls inside others.</summary>
internal sealed partial class LineParser
{
    private readonly List<EffectLine> _lines = [];
    private Func<int, string> _nameOf = index => $"value{index}";
    private int _depth;

    internal static EffectExpression ParseExpression(string text, Func<int, string> nameOf)
    {
        var parser = new LineParser(text) { _nameOf = nameOf };
        if (parser.Now.Kind == Kind.End) throw parser.Wrong("The expression is empty.");
        var result = parser.Sum();
        if (parser.Now.Kind != Kind.End) throw parser.Wrong($"{parser.Now} is too much here.");
        return new(parser._lines, result);
    }

    // a + b - c: from left to right.
    private Operand Sum() => Chain(Product, '+', '-');
    private Operand Product() => Chain(Factor, '*', '/');

    private Operand Chain(Func<Operand> part, char one, char other)
    {
        var left = part();
        while (Now.Is(one) || Now.Is(other))
        {
            var sign = Take();
            var right = part();
            left = Infix(sign.Text, sign.Column, left, right, left.Column);
        }
        return left;
    }

    private WireOperand Infix(string sign, int column, Operand left, Operand right, int start)
    {
        List<LineArgument> arguments = [new(null, Plain(left), left.Column), new(null, Plain(right), right.Column)];
        if (_isPicture) FixWired(EffectReader.InfixDefinition(sign, CodePictures.Owner), arguments);
        return Add(LineForm.Infix, sign, column, arguments, start);
    }

    // The whole of a calculation. Only the text of a Code node has more than sums (CodeSigns).
    private Operand Whole()
    {
        if (!_isCode) return Sum();
        if (_depth >= EffectExpression.MaxDepth) throw Wrong("There are too many brackets inside each other.");
        _depth++;
        try
        {
            var condition = Joined("or", () => Joined("and", Negated));
            if (!Now.Is('?')) return condition;
            var sign = Take();
            if (condition is KnownOperand known) return Side(known.Value);
            condition = Plain(condition);
            if (condition is LiteralOperand { Kind: not LiteralKind.Bool }) throw Error(condition.Column, "The condition before '?' is true or false, such as 'x > 1'.");
            var yes = Whole();
            Need(':', "between the two values of a choice");
            var no = Whole();
            return Sign(sign, condition.Column, Fixed(condition), Fixed(yes), Fixed(no));
        }
        finally { _depth--; }
    }

    // Behind '?' when the condition is known already: one side is kept. The calculations of the other one go, and the numbers in the names of the rest stay the same for every setting.
    private Operand Side(bool first)
    {
        var start = _lines.Count;
        var yes = Whole();
        var middle = _lines.Count;
        Need(':', "between the two values of a choice");
        var no = Whole();
        // A turn remembers the values of its names, and one of them may stand here. What nothing reads goes later too.
        if (_turn is null) _lines.RemoveRange(first ? middle : start, first ? _lines.Count - middle : middle - start);
        return first ? yes : no;
    }

    private Operand Joined(string word, Func<Operand> part)
    {
        var left = part();
        while (Now.Kind == Kind.Word && Now.Text == word)
        {
            var sign = Take();
            var right = part();
            left = left is KnownOperand one && right is KnownOperand other ? one with { Value = word == "and" ? one.Value && other.Value : one.Value || other.Value }
                : Sign(sign, left.Column, Fixed(left), Fixed(right));
        }
        return left;
    }

    private Operand Negated()
    {
        var signs = new Stack<Token>();
        // not(in0: a) is the call of the node.
        while (Now.Kind == Kind.Word && Now.Text == "not" && !(Next.Is('(') && _tokens[_at + 2].IsName && _tokens[_at + 3].Is(':')))
        {
            if (signs.Count >= EffectExpression.MaxDepth) throw Wrong("There are too many brackets inside each other.");
            signs.Push(Take());
        }
        var value = Compared();
        while (signs.TryPop(out var sign)) value = value is KnownOperand known ? known with { Value = !known.Value } : Sign(sign, sign.Column, Fixed(value));
        return value;
    }

    private Operand Compared()
    {
        var left = Sum();
        if (Now.Kind != Kind.Sign || !CodeSigns.IsComparison(Now.Text)) return left;
        var sign = Take();
        var right = Sum();
        if (Now.Kind == Kind.Sign && CodeSigns.IsComparison(Now.Text)) throw Wrong("Two comparisons are joined by 'and': 'a < b and b < c'.");
        return Asked(left, sign, right) ?? (Operand)Sign(sign, left.Column, left, right);
    }

    private WireOperand Sign(Token sign, int start, params Operand[] values)
    {
        if (_isPicture) throw CodePictures.NoCondition(sign.Column);
        var (word, arguments) = CodeSigns.Call(sign.Text, sign.Column, [.. values.Select(Plain)]);
        FixWired(EffectCalls.Find(word), arguments);
        var wire = Add(LineForm.Call, word, sign.Column, arguments, start);
        if (sign.Text == "?") _lines[^1] = _lines[^1] with { IsChoice = true };
        return wire;
    }

    // A vector, true and false are constants of their own there: the pins take their type from a wire.
    private Operand Fixed(Operand value) => value is KnownOperand ? Fixed(Plain(value)) : value is LiteralOperand { Kind: LiteralKind.Tuple or LiteralKind.Bool } literal && !_isPicture
        ? Constant(literal) : value;

    // So is a number for a pin that only takes a wire, such as the 2 of "a > 2".
    private void FixWired(GraphNodeDefinition? definition, List<LineArgument> arguments)
    {
        if (!arguments.Any(item => item.Value is LiteralOperand) || definition is null) return;
        var pins = NodePins.Of(definition, null, static _ => null);
        for (var index = 0; index < arguments.Count; index++)
            if (arguments[index].Value is LiteralOperand { Type: null, Kind: LiteralKind.Number or LiteralKind.Tuple or LiteralKind.Bool } literal && (arguments[index].Pin ?? pins.Positional(index)) is { } pin &&
                pins.Input(pin) is not null && pins.Item(pin) is null && (pins.Value(pin) is not { } own || _isPicture && EffectReader.TypeOf(literal, own.Type) is null))
                arguments[index] = arguments[index] with { Value = Constant(literal) };
    }

    private WireOperand Add(LineForm form, string word, int column, List<LineArgument> arguments, int start, string? name = null)
    {
        name ??= NextName();
        _lines.Add(new(form, name, word, column, arguments));
        return new(name, null, start);
    }

    private Operand Factor()
    {
        if (_depth >= EffectExpression.MaxDepth) throw Wrong("There are too many brackets inside each other.");
        _depth++;
        try { return Single(); }
        finally { _depth--; }
    }

    private Operand Single()
    {
        var first = Now;
        // A minus that is not part of a number is a calculation of its own.
        if (first.Is('-') && !(Next.Kind == Kind.Number && Next.Column == first.Column + 1))
        {
            _at++;
            var value = Factor();
            return Infix("*", first.Column, value, new LiteralOperand(LiteralKind.Number, "-1", 1, null, first.Column), first.Column);
        }
        if (first.Is('(') && !IsTuple())
        {
            _at++;
            var value = Whole();
            Need(')', "after the calculation in brackets");
            return value;
        }
        if (_content is not null && first.IsName && !IsCall() && _content.Find(first.Text, first.Column) is { } setting)
        {
            _at++;
            if (Now.Is('.')) throw Wrong($"'{first.Text}' is a setting and has no parts.");
            return setting.Parameter.Type == "bool" ? Flag(setting) : setting;
        }
        return Turns() ?? (IsCall() ? Invoke() : Found(Operand()));
    }

    // (1, 2, 3) is a vector, (1 + 2) and (1) are brackets.
    private bool IsTuple()
    {
        var at = _at + 1;
        if (_tokens[at].Is('-')) at++;
        return _tokens[at].Kind == Kind.Number && _tokens[at + 1].Is(',');
    }

    private WireOperand Invoke()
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
            if (pin is null && arguments.Any(item => item.Pin is not null)) throw Error(at, "A value without a name of its pin stands before those that have one.");
            arguments.Add(new(pin, Whole(), at));
            if (Now.Is(',')) _at++;
            else if (!Now.Is(')')) throw Wrong($"',' or ')' is missing; here is {Now}.");
        }
        _at++;
        var written = word;
        if (_isPicture) word = CodePictures.Resolve(word);
        var definition = EffectCalls.Find(word);
        if (_isPicture && definition is not null && PictureTypes.Has(definition.Kind)) CodePictures.Name(written, definition, arguments);
        if (_isCode) HandOn(definition, arguments);
        if (_isCode) FixWired(definition, arguments);
        var call = Add(LineForm.Call, word, start, arguments, start);
        if (!Now.Is('.')) return call;
        _at++;
        call = call with { Pin = Path() };
        return _isPicture && definition is not null && CodePictures.Part(call, definition) is var (channel, of) ? Extra(LineForm.Call, channel, start, of) : call;
    }
}
