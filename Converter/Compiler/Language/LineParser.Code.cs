namespace LiberaFx.Converter.Language;

/// <summary>One line of the text of a Code node (<see cref="CodeText"/>): an input, an output or a name, with calculations inside others and a comment behind.</summary>
internal sealed partial class LineParser
{
    private bool _isCode, _isPicture;
    private Func<LineParser, WireOperand, Operand>? _found;

    /// <param name="part">The name of a calculation inside the line, by the name of the line and its number.</param>
    /// <param name="found">Asked for each name that is read. It can add a line for it (<see cref="Extra"/>) and give that one.</param>
    /// <param name="picture">The text stands in the graph of a picture (<see cref="CodePictures"/>).</param>
    /// <returns>The lines that this one is, in the order in which they are calculated; the last one has the name. None for a line with nothing but a comment.</returns>
    internal static IReadOnlyList<EffectLine> ParseCode(string text, Func<string, int, string> part, Func<LineParser, WireOperand, Operand>? found, bool picture = false, TurnContext? turns = null, ContentText? content = null)
    {
        var parser = new LineParser(text, code: true) { _found = found, _isPicture = picture, _content = content };
        if (turns is not null) parser._turns = turns;
        if (parser.Now.Kind == Kind.End) return [];
        parser.Code(part);
        if (parser.Now.Kind != Kind.End) throw parser.Wrong($"{parser.Now} is too much here.");
        return parser._lines;
    }

    private LineParser(string line, bool code)
    {
        _isCode = code;
        Scan(line);
    }

    /// <summary>A line of its own for something that is read inside another one.</summary>
    internal WireOperand Extra(LineForm form, string word, int column, params List<LineArgument> arguments) => Add(form, word, column, arguments, column);

    /// <summary>A number or a vector that is a line of its own.</summary>
    internal WireOperand Constant(LiteralOperand value)
    {
        if (!_isPicture) return Add(LineForm.Value, "", value.Column, [new(null, value, value.Column)], value.Column);
        var (word, arguments) = CodePictures.Value(value);
        return Add(LineForm.Call, word, value.Column, arguments, value.Column);
    }

    private void Code(Func<string, int, string> part)
    {
        var first = Now;
        if (first.Is('}') || first.Kind == Kind.Word && first.Text is "on" or "signal" && Next.IsName)
            throw Error(first.Column, "The text of a Code node has no Signals. Put the cards that a Signal starts outside, and bring their values in by an input.");
        if (first.Kind == Kind.Word && first.Text == "let" && Next.IsName) throw Error(first.Column, "'let' is not needed. Write 'name = value'.");
        if (_content is not null && first.IsName && Next.Is(':'))
        {
            ContentPin(part);
            return;
        }
        if (first.IsName && Next.Is(':'))
        {
            var word = _tokens[_at + 2];
            if (word.Kind == Kind.Word && word.Text == "capture") throw Error(word.Column, "A Code node has no 'capture'. Its values come in by 'name : input Type'.");
            var input = Line();
            foreach (var argument in input.Arguments) Found(argument.Value);
            _lines.Add(input);
            return;
        }
        var isOutput = first.Kind == Kind.Word && first.Text == "output" && Next.IsName;
        if (isOutput) _at++;
        else if (!first.IsName || !Next.Is('='))
            throw Error(first.Column, "This is no line of a Code node: 'name = …', 'name : input Type' or 'output name = …' is expected.");
        var name = Take().Text;
        if (isOutput) _content?.Output(name, Now.Column);
        else _content?.Line(name, first.Column);
        // The line itself is the first.
        (_own, _nameOf) = (name, index => part(name, index + 2));
        Need('=', "after the name of the output");
        var at = Now.Column;
        var result = Plain(Whole());
        if (_isPicture && result is LiteralOperand number) result = Constant(number);
        if (isOutput)
        {
            var value = result as WireOperand ?? (result is LiteralOperand own ? Constant(own) : throw Error(at, "A value is missing."));
            _lines.Add(new(LineForm.Output, _content is null ? name : OutputLine(name), "output", first.Column, [new(null, value, at)]));
        }
        else if (result is WireOperand { Pin: null } wire && _lines.Count > 0 && wire.Name == _lines[^1].Name && !wire.Name.EndsWith('=')) _lines[^1] = _lines[^1] with { Name = name };
        else _lines.Add(new(result is LiteralOperand ? LineForm.Value : LineForm.Named, name, "", at, [new(null, result, at)]));
    }

    private Operand Found(Operand operand) => _isCode && operand is LiteralOperand { Kind: LiteralKind.Data } data
        ? throw Error(data.Column, "A curve or a table cannot stand in a Code node. Put its card outside, and bring its value in by an input.")
        : operand is not WireOperand wire ? operand : InBrackets(wire) ?? (_found is not null ? _found(this, wire) : wire);
}
