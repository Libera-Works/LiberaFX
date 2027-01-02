using System.Globalization;
using LiberaFx.Models.Graph;

namespace LiberaFx.Converter.Language;

/// <summary>
/// #612 (docs/design/code-node.md section 2.3): the text of a Code node in the graph of a picture. Each calculation is a node of pictures there: a sign is Image Add and the like, a number beside it is an
/// Image Constant, <c>sin</c> means <c>image.sin</c>, and <c>s.alpha</c> is an Image Channel. This file knows both ways, so that reading and writing cannot differ.
/// </summary>
internal static class CodePictures
{
    private const string Area = "image.", Constant = Area + "constant", Channel = Area + "channel", ChannelValue = "channel";
    private static readonly string[] Colours = ["red", "green", "blue", "alpha"], Parts = ["x", "y", "z", "w"];

    /// <summary>The graph in which a picture's text is read: the signs are those of pictures in it.</summary>
    public static readonly GraphNodeKind Owner = new("ProceduralTexture");

    public static bool IsPlace(NodePlace place) => place is NodePlace.ProceduralTexture or NodePlace.ProceduralMaterial;

    /// <summary>Whether a text stands in a picture. Without a place, the nodes say so that it had before.</summary>
    public static bool Is(NodePlace? place, GraphSnapshot? graph) => place is { } here ? IsPlace(here) : graph is not null && PictureTypes.IsPicture(graph.Nodes);

    // ---- Calls

    /// <summary>The call that a word is in a picture: an ordinary word is the image node of the same name. What only a picture has keeps its <c>image.</c></summary>
    public static string Resolve(string word) => !word.Contains('.') && EffectCalls.Find(word) is not null && EffectCalls.Find(Area + word) is not null ? Area + word : word;
    public static string Short(string word) => word.StartsWith(Area, StringComparison.Ordinal) && word[Area.Length..] is var bare && Resolve(bare) == word ? bare : word;
    /// <summary>The calls that a text in a picture can have, as it writes them.</summary>
    private static IEnumerable<string> Calls(ContentText? content) => CodeText.Offered(content).Where(call => PictureTypes.Has(EffectCalls.Find(call)!.Kind)).Select(Short);

    /// <summary>Why a word is no call of a picture.</summary>
    public static string NoCall(string word, ContentText? content) => EffectCalls.Find(Area + word) is not null ? $"There is no call '{word}'. In the graph of a picture it is {Area}{word}."
        : (EffectCalls.Find(word) is null ? $"There is no call '{word}'." : $"The graph of a picture has no node '{word}'.") + NearNames.Hint(word, word.StartsWith(Area, StringComparison.Ordinal) ? Calls(content).Select(Resolve) : Calls(content));

    /// <summary>The node of a call that takes nothing, such as <c>image.uv</c>: it needs no brackets.</summary>
    public static GraphNodeDefinition? Alone(string call) => EffectCalls.Find(call) is { InputPorts: null or { Count: 0 } } definition && definition.Parameters.All(item => item.Hidden) && PictureTypes.Has(definition.Kind) ? definition : null;

    /// <summary>The arguments with the names that the image node has. <c>clamp(x, min: 0, max: 1)</c> and <c>lerp(a, b, 0.3)</c> say the same as in the other graphs.</summary>
    public static void Name(string written, GraphNodeDefinition definition, List<LineArgument> arguments)
    {
        var pins = NodePins.Of(definition, null, static _ => null);
        var inputs = (definition.InputPorts ?? []).Select(port => port.Id).ToArray();
        string[] all = [.. inputs, .. definition.Parameters.Where(item => !item.Hidden && !inputs.Contains(item.Id)).Select(item => item.Id)];
        var ordinary = written.Contains('.') ? null : EffectCalls.Find(written);
        for (var index = 0; index < arguments.Count; index++)
        {
            var argument = arguments[index];
            string? port = null;
            if (argument.Pin is null)
            {
                if (definition.IsCalculation && index >= inputs.Length && index < all.Length) port = all[index];
            }
            else if (pins.Input(argument.Pin) is null && pins.Value(argument.Pin) is null && definition.IsCalculation && ordinary is not null && NodePins.Of(ordinary, null, static _ => null).Input(argument.Pin) is { } same &&
                ordinary.InputPorts!.ToList().FindIndex(item => item.Id == same) is >= 0 and var at && at < all.Length) port = all[at];
            if (port is not null) argument = arguments[index] = argument with { Pin = inputs.Contains(port) ? pins.InputText(port) : pins.ValueText(port) };
            if (argument is { Pin: { } said, Value: WireOperand wire } && pins.Input(said) is null && pins.Value(said) is not null)
                throw LineParser.Error(wire.Column, $"'{said}' takes a fixed number in a picture, not a calculated one." + (definition.Kind.Value == "ImageLerp" ? " 'a + (b - a) * x' mixes by a calculated one." : ""));
        }
    }

    // ---- Values

    /// <summary>A number has all four channels; of a vector the missing ones are 0, as at the pin of a group.</summary>
    public static (string Word, List<LineArgument> Arguments) Value(LiteralOperand literal)
    {
        var numbers = literal.Kind switch
        {
            LiteralKind.Number => Enumerable.Repeat(literal.Json, 4).ToArray(),
            LiteralKind.Tuple => [.. literal.Json[1..^1].Split(',', StringSplitOptions.TrimEntries).Concat(["0", "0", "0"]).Take(4)],
            LiteralKind.Bool => throw LineParser.Error(literal.Column, "A picture calculates with numbers. Write 1 for true and 0 for false."),
            _ => throw LineParser.Error(literal.Column, "Only numbers, vectors, true and false can be a line of their own.")
        };
        return (Constant, [.. numbers.Select((number, index) => new LineArgument(Colours[index], new LiteralOperand(LiteralKind.Number, number, 1, null, literal.Column), literal.Column))]);
    }

    /// <summary>The words for the channels of a value of this type, and what each one is.</summary>
    public static IEnumerable<(string Word, string Name)> PartsOf(string? type) => type switch
    {
        "FloatX4" or "Color" => Colours.Select((colour, index) => (colour, $"{colour}, {Parts[index]}")), "FloatX3" => Parts.Take(3).Select(part => (part, part)), "FloatX2" => Parts.Take(2).Select(part => (part, part)), _ => []
    };

    private static int? ChannelOf(string word) => Array.IndexOf(Colours, word) is >= 0 and var colour ? colour : Array.IndexOf(Parts, word) is >= 0 and var part ? part
        : word.Length == 1 && "rgba".IndexOf(word[0], StringComparison.Ordinal) is >= 0 and var letter ? letter : null;

    /// <summary><c>s.alpha</c>: one channel of a value. Null when the word is an output of the node, or nothing that is known.</summary>
    /// <param name="source">The node that gives the value; null for an input, a sign or a name of another line.</param>
    public static (string Word, List<LineArgument> Arguments)? Part(WireOperand wire, GraphNodeDefinition? source)
    {
        var pins = source is null ? null : NodePins.Of(source, null, static _ => null);
        if (wire.Pin is not { } word || pins?.Output(word) is not null) return null;
        // tiles1.cellUv.x
        var own = (string?)null;
        if (word.IndexOf('.') is > 0 and var dot && pins?.Output(word[..dot]) is not null) (own, word) = (word[..dot], word[(dot + 1)..]);
        if (ChannelOf(word) is not { } channel)
            return source is null || pins!.Value(word) is null ? throw LineParser.Error(wire.Column, $"'{wire.Name}' has no part '{word}'. The parts of a value are x, y, z and w, or red, green, blue and alpha." +
                (pins?.Outputs.Skip(1).ToArray() is { Length: > 0 } outputs ? $" It also has: {string.Join(", ", outputs)}." : "")) : null;
        return (Channel, [new(null, wire with { Pin = own }, wire.Column), new(ChannelValue, new LiteralOperand(LiteralKind.Number, channel.ToString(CultureInfo.InvariantCulture), 1, null, wire.Column), wire.Column)]);
    }

    /// <summary><c>noise1.gain</c>: the number that stands in the line <paramref name="source"/>. The text is read as a whole each time, so it follows that line.</summary>
    public static LiteralOperand? Number(WireOperand wire, EffectLine source, NodePins pins)
    {
        if (ParameterReads.Find(pins, wire.Pin!) is not { Type: "float" or "int" } parameter) return null;
        var said = source.Arguments.FirstOrDefault(item => item.Pin is { } pin && pins.Value(pin)?.Id == parameter.Id)?.Value;
        return said is WireOperand ? null : new(LiteralKind.Number, said is LiteralOperand { Kind: LiteralKind.Number } number ? number.Json : parameter.DefaultValue.GetRawText(), 1, null, wire.Column);
    }

    public static LineSyntaxException NoCondition(int column) => LineParser.Error(column,
        "The graph of a picture has no conditions. 'step(x, edge)' is 1 from the edge on and 0 below, and 'no + (yes - no) * step(x, edge)' chooses; 'lerp(no, yes, 0.5)' mixes by a fixed part.");

    // ---- Nodes to text

    /// <summary>A line of a picture as its text has it: numbers, channels and short calls.</summary>
    /// <param name="sourceOf">The line that a wire reads, with the type of the value, and whether it will surely have a name in the text.</param>
    public static EffectLine Written(EffectLine line, Func<WireOperand, (EffectLine Line, string Type, bool Named)?> sourceOf)
    {
        if (line.Form != LineForm.Call) return line;
        LiteralOperand? Said(string pin) => line.Arguments.FirstOrDefault(item => item.Pin == pin)?.Value as LiteralOperand;
        if (line.Word == Constant)
        {
            var definition = EffectCalls.Find(Constant)!;
            if (line.Arguments.Any(item => item.Value is not LiteralOperand { Kind: LiteralKind.Number })) return line;
            string[] numbers = [.. Colours.Select(colour => Said(colour)?.Json ?? definition.Parameters.First(item => item.Id == colour).DefaultValue.GetRawText())];
            var value = numbers.Distinct().Count() == 1 ? new LiteralOperand(LiteralKind.Number, numbers[0], 1, null, line.WordColumn) : new LiteralOperand(LiteralKind.Tuple, $"[{string.Join(',', numbers)}]", 4, null, line.WordColumn);
            return line with { Form = LineForm.Value, Word = "", Arguments = [new(null, value, line.WordColumn)] };
        }
        if (line.Word == Channel && line.Arguments is [{ Value: WireOperand wire }, ..] && sourceOf(wire) is { } source &&
            (source.Named || source.Line.Form == LineForm.Call && source.Line.Word is not (Constant or Channel)))
        {
            var channel = Said(ChannelValue)?.Json ?? EffectCalls.Find(Channel)!.Parameters.First(item => item.Id == ChannelValue).DefaultValue.GetRawText();
            var outputs = source.Line.Form == LineForm.Call && EffectCalls.Find(source.Line.Word) is { } called ? NodePins.Of(called, null, static _ => null) : null;
            var words = source.Type is "FloatX4" or "Color" ? new[] { Colours, Parts } : [Parts, Colours];
            if (int.TryParse(channel, NumberStyles.None, CultureInfo.InvariantCulture, out var index) && index < 4 &&
                words.Select(names => (wire.Pin is null ? "" : wire.Pin + ".") + names[index]).FirstOrDefault(name => outputs?.Output(name) is null) is { } word)
                return line with { Form = LineForm.Named, Word = "", Arguments = [new(null, wire with { Pin = word }, wire.Column)] };
        }
        return line with { Word = Short(line.Word) };
    }
}
