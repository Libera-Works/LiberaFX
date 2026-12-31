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
            left = Add(LineForm.Infix, sign.Text, sign.Column, [new(null, left, left.Column), new(null, right, right.Column)], left.Column);
        }
        return left;
    }

    private WireOperand Add(LineForm form, string word, int column, List<LineArgument> arguments, int start)
    {
        var name = _nameOf(_lines.Count);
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
            return Add(LineForm.Infix, "*", first.Column, [new(null, value, value.Column), new(null, new LiteralOperand(LiteralKind.Number, "-1", 1, null, first.Column), first.Column)], first.Column);
        }
        if (first.Is('(') && !IsTuple())
        {
            _at++;
            var value = Sum();
            Need(')', "after the calculation in brackets");
            return value;
        }
        return IsCall() ? Invoke() : Found(Operand());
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
            arguments.Add(new(pin, Sum(), at));
            if (Now.Is(',')) _at++;
            else if (!Now.Is(')')) throw Wrong($"',' or ')' is missing; here is {Now}.");
        }
        _at++;
        var call = Add(LineForm.Call, word, start, arguments, start);
        if (!Now.Is('.')) return call;
        _at++;
        return call with { Pin = Path() };
    }
}
