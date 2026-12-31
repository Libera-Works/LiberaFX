using System.Text;
using LiberaFx.Models.Graph;

namespace LiberaFx.Converter.Language;

/// <summary>A place in the text of a Code node, both from 1.</summary>
public readonly record struct CodePlace(int Line, int Column);

/// <summary>What the text of a Code node says. With mistakes the graph has the lines that can be read, so its pins are known; each other line is a closed card, which stops the export.</summary>
/// <param name="Problems">All mistakes, each with its place in the text.</param>
/// <param name="Places">Where each node of the graph stands in the text.</param>
public sealed record CodeRead(GraphSnapshot Graph, IReadOnlyList<EffectProblem> Problems, IReadOnlyDictionary<Guid, CodePlace> Places)
{
    public bool HasMistakes => Problems.Any(problem => problem.Kind != EffectProblemKind.Note);
}

/// <summary>A graph as the text of a Code node. <see cref="Text"/> is null when it has cards that the text cannot hold; those are named.</summary>
public sealed record CodeWritten(string? Text, IReadOnlyList<(Guid Node, string Reason)> Refused);

/// <summary>
/// #612 (docs/design/code-node.md): the text of a Code node and the nodes that it is. A Code node is a Graph Group: each calculation in the text is an ordinary node of its own, also one
/// inside another, so nothing behind this file knows of the text, and nothing is joined. This file knows both ways and not which of them is saved: that is <see cref="GraphSnapshot.Code"/>,
/// which <see cref="EffectReader"/> and <see cref="EffectPrinter"/> put into the file.
/// </summary>
public static class CodeText
{
    public const int MaxLines = 400, MaxLetters = 4096, MaxCalculations = 1024;

    /// <summary>In the settings of a graph in the file: that it is shown as text.</summary>
    internal const string ViewKey = "view", View = "code";

    /// <summary>The name of a calculation inside a line. No line can have it, as a name in the text has no #.</summary>
    internal static string Part(string line, int number) => $"{line}#{number}";

    /// <summary>The id of the node with this name in the text of this card.</summary>
    internal static Guid Id(Guid card, string name) => EffectReader.DerivedId(card, "code/" + name);

    internal static string[] Lines(string text) => text.Replace("\r\n", "\n", StringComparison.Ordinal).Replace('\r', '\n').Split('\n');

    // ---- Text to nodes

    /// <param name="card">The card that the graph belongs to. The ids of new nodes follow from it and from the names of the lines, so changing a line changes the nodes of no other one.</param>
    /// <param name="before">The graph of the text before this change. A name keeps its node; so does an input or output that got another name, when it is the only one that did.</param>
    /// <param name="place">Where the card stands: nodes that cannot be used there are mistakes. Null when that is not known.</param>
    public static CodeRead Read(string text, Guid card, GraphSnapshot? before = null, NodePlace? place = null)
    {
        ArgumentNullException.ThrowIfNull(text);
        var ids = (before?.Nodes ?? []).Where(node => node.Kind != GraphNodeKind.Comment).DistinctBy(node => node.Name).ToDictionary(node => node.Name, node => node.Id, StringComparer.Ordinal);
        var read = EffectReader.ReadCode(text, card, ids, place);
        if (before is null) return read;
        var renamed = false;
        foreach (var isPin in new Func<GraphNodeKind, bool>[] { GroupBoundarySchema.IsInput, GroupBoundarySchema.IsOutput })
        {
            GraphNodeSnapshot[] old = [.. before.Nodes.Where(node => isPin(node.Kind))], now = [.. read.Graph.Nodes.Where(node => isPin(node.Kind))];
            if (old.Where(node => now.All(other => other.Name != node.Name)).ToArray() is not [var gone] || now.Where(node => old.All(other => other.Name != node.Name)).ToArray() is not [var came] ||
                gone.PortType != came.PortType) continue;
            ids.Remove(gone.Name);
            ids[came.Name] = gone.Id;
            renamed = true;
        }
        return renamed ? EffectReader.ReadCode(text, card, ids, place) : read;
    }

    /// <summary>Where the nodes of a Code node stand in its text: for a message that names a node.</summary>
    public static IReadOnlyDictionary<Guid, CodePlace> Places(GraphNodeSnapshot card) => card.ChildGraph is { Code: { } text } graph ? Read(text, card.Id, graph).Places : new Dictionary<Guid, CodePlace>();

    /// <summary>One calculation of the text, or a line that cannot be read.</summary>
    /// <param name="Argument">For a calculation inside a line: the argument of that line that it is part of.</param>
    internal sealed record Row(int Number, string Raw, string Name, EffectLine? Line, (int Column, string Message)? Wrong = null, (string Line, int Argument)? Argument = null);

    /// <summary>Takes the text apart. Every mistake is a row of its own.</summary>
    /// <param name="closed">Why a line cannot stay although it can be read, or null.</param>
    internal static IReadOnlyList<Row> Rows(IReadOnlyList<string> text, Func<int, (int Column, string Message)?> closed)
    {
        // First only what the lines are called and what they are: a name can be read above the line that has it.
        var lines = new Dictionary<string, EffectLine>(StringComparer.Ordinal);
        var names = new Dictionary<string, int>(StringComparer.Ordinal);
        for (var index = 0; index < Math.Min(text.Count, MaxLines); index++)
            if (Parse(text[index], null, out _) is [.., var line] && names.TryAdd(line.Name!, index + 1)) lines.Add(line.Name!, line);
        // A line that is wrong has its name too, so that the ones that read it are not wrong as well.
        for (var index = 0; index < Math.Min(text.Count, MaxLines); index++)
            if (Parse(text[index], null, out var wrong) is null && EffectReader.Guess(text[index]) is { } name && !name.Contains('#') && !text[index].TrimStart().StartsWith("//", StringComparison.Ordinal)) names.TryAdd(name, index + 1);

        var rows = new List<Row>();
        var calculations = 0;
        for (var index = 0; index < text.Count; index++)
        {
            var (number, raw) = (index + 1, text[index]);
            if (index == MaxLines)
            {
                rows.Add(new(number, "", $"#{number}", null, (1, $"A Code node has at most {MaxLines} lines.")));
                break;
            }
            var parts = Parse(raw, (parser, wire) => Read(parser, wire, lines, names), out var wrong);
            if (parts is { Count: 0 }) continue;
            if (parts is not null)
            {
                var name = parts[^1].Name!;
                var column = parts[^1].Form == LineForm.Output ? raw.IndexOf("output", StringComparison.Ordinal) + 8 : raw.Length - raw.TrimStart().Length + 1;
                wrong = string.IsNullOrWhiteSpace(name) ? (column, "The name of the line is empty.")
                    : name.Contains('#') ? (column, "The name of a line has no # here.")
                    : names[name] != number ? (column, $"The name '{name}' is taken by line {names[name]}.")
                    : calculations + parts.Count(IsCalculation) > MaxCalculations ? (column, $"A Code node has at most {MaxCalculations} calculations.")
                    : closed(number);
            }
            if (wrong is null)
            {
                calculations += parts!.Count(IsCalculation);
                Add(rows, number, raw, parts!);
                continue;
            }
            // A pin stays when only its value is wrong, so its wires do too.
            var kept = Pin(raw, wrong.Value.Column) is { } pin && names.GetValueOrDefault(pin.Name!) == number ? pin : null;
            var own = EffectReader.Guess(raw);
            var called = kept is null && own is not null && names.GetValueOrDefault(own) == number ? own : $"#{number}";
            rows.Add(new(number, raw.Trim(), called, null, wrong));
            if (kept is { Form: LineForm.Output }) kept = kept with { Arguments = [new(null, new WireOperand(called, null, wrong.Value.Column), wrong.Value.Column)] };
            if (kept is not null) rows.Add(new(number, raw.Trim(), kept.Name!, kept));
        }
        return rows;
    }

    private static bool IsCalculation(EffectLine line) => line.Form is not (LineForm.Input or LineForm.Output);

    private static IReadOnlyList<EffectLine>? Parse(string raw, Func<LineParser, WireOperand, Operand>? found, out (int Column, string Message)? wrong)
    {
        wrong = null;
        if (raw.Length > MaxLetters)
        {
            wrong = (MaxLetters + 1, $"A line has at most {MaxLetters} letters.");
            return null;
        }
        try { return LineParser.ParseCode(raw, Part, found); }
        catch (LineSyntaxException error)
        {
            wrong = (Math.Clamp(error.Column, 1, raw.Length + 1), error.Message);
            return null;
        }
    }

    /// <summary>What a name in a line reads: another line, a call that needs no brackets (<c>time</c>), or a value that stands in another line (<c>noise1.frequency</c>).</summary>
    private static Operand Read(LineParser parser, WireOperand wire, Dictionary<string, EffectLine> lines, Dictionary<string, int> names)
    {
        if (wire.Pin is null) return !names.ContainsKey(wire.Name) && ExpressionNodes.Alone(wire.Name) is not null ? parser.Extra(LineForm.Call, wire.Name, wire.Column) : wire;
        if (!lines.TryGetValue(wire.Name, out var source) || source.Form != LineForm.Call || EffectCalls.Find(source.Word) is not { } definition) return wire;
        var pins = NodePins.Of(definition, null, static _ => null);
        if (pins.Output(wire.Pin) is not null || ParameterReads.Find(pins, wire.Pin) is not { } parameter) return wire;
        for (var index = 0; index < source.Arguments.Count; index++)
            if (source.Arguments[index] is { Value: WireOperand } argument && (argument.Pin is { } pin ? pins.Input(pin) : pins.Positional(index)) == parameter.Id)
                throw LineParser.Error(wire.Column, $"'{wire.Name}.{wire.Pin}' has no number: a calculation gives its value.");
        return parser.Extra(LineForm.Named, "", wire.Column, new LineArgument(null, wire, wire.Column));
    }

    private static void Add(List<Row> rows, int number, string raw, IReadOnlyList<EffectLine> parts)
    {
        var line = parts[^1];
        var arguments = new Dictionary<string, int>(StringComparer.Ordinal);
        for (var index = 0; index < line.Arguments.Count; index++)
            if (line.Arguments[index].Value is WireOperand wire) arguments.TryAdd(wire.Name, index);
        // Whoever reads a calculation stands behind it.
        for (var index = parts.Count - 2; index >= 0; index--)
            if (arguments.TryGetValue(parts[index].Name!, out var argument))
                foreach (var inner in parts[index].Arguments)
                    if (inner.Value is WireOperand wire) arguments.TryAdd(wire.Name, argument);
        foreach (var part in parts)
            rows.Add(new(number, raw.Trim(), part.Name!, part, Argument: ReferenceEquals(part, line) ? null : (line.Name!, arguments[part.Name!])));
    }

    /// <summary>The pin of a line whose value cannot be read; null for a line that says none.</summary>
    private static EffectLine? Pin(string raw, int column)
    {
        for (var at = raw.IndexOf('=', StringComparison.Ordinal); at > 0 && at <= MaxLetters; at = raw.IndexOf('=', at + 1))
        {
            // The name and the type stand before the mistake.
            if (at >= column && raw[..at].TrimStart().Length > 0 && column <= raw[..at].TrimEnd().Length) return null;
            if (Parse(raw[..at], null, out _) is [{ Form: LineForm.Input } input]) return input;
            if (Parse(raw[..at] + "= 0", null, out _) is [.., { Form: LineForm.Output } output]) return output;
        }
        return null;
    }

    /// <summary>Why a node cannot be called in the text; null when it can.</summary>
    internal static string? Refusal(GraphNodeDefinition definition)
    {
        var kind = definition.Kind;
        if (GroupBoundarySchema.IsInput(kind)) return "An input is written 'name : input Type'.";
        if (GroupBoundarySchema.IsOutput(kind)) return "An output is written 'output name = value'.";
        const string outside = "Put its card outside, and bring its value in by an input.";
        if (EffectReader.NeedsGraph(kind)) return "A node with a graph inside cannot be called in a Code node. " + outside;
        if (kind == GraphNodeKind.FloatFCurve) return "A curve cannot stand in a Code node. " + outside;
        if (kind == GraphNodeKind.Comment || kind.Value == "Reroute" || kind == NamedValues.Declaration || kind == NamedValues.Usage) return "This card only arranges a graph. In a text a name is enough: 'name = value'.";
        if (SpawnableGroupSchema.IsInput(kind) || SpawnableGroupSchema.IsOutput(kind) || VariableSchema.Is(kind) || EffectForm.IsLinked(kind)) return "This node belongs to the graph around the Code node. " + outside;
        var inputs = definition.InputPorts ?? [];
        var outputs = definition.OutputPorts;
        if (definition.PortCategory == GraphPortCategory.Signal || inputs.Any(port => port.Category == GraphPortCategory.Signal) || outputs?.Any(port => (port.Category ?? definition.PortCategory) == GraphPortCategory.Signal) == true)
            return "This node works with a Signal, which a Code node does not have. " + outside;
        return outputs is { Count: 0 } ? "This node gives no value." : null;
    }

    // ---- Nodes to text

    // A line that is longer is hard to read, so what has no name of its own gets one instead.
    private const int LongLine = 120, DeepLine = 16;

    /// <summary>The graph of a group as text that gives the same nodes again. What was read once by one line, and has no name of its own, stands inside that line.</summary>
    public static CodeWritten Write(GraphSnapshot graph)
    {
        ArgumentNullException.ThrowIfNull(graph);
        var cards = EffectPrinter.CodeLines(graph, out var comments);
        var refused = cards.Where(card => card.Reason is not null).Select(card => (card.Node.Id, card.Reason!)).ToArray();
        if (refused.Length > 0) return new(null, refused);
        var lines = cards.ToDictionary(card => card.Name, card => card, StringComparer.Ordinal);
        var readers = cards.SelectMany(card => card.Line!.Arguments).Select(item => item.Value).OfType<WireOperand>().CountBy(wire => wire.Name).ToDictionary(StringComparer.Ordinal);
        // name.value reads a line that has to have that name.
        var kept = cards.Where(card => card.Node.ReadsParameter is not null).Select(card => ((WireOperand)card.Line!.Arguments[0].Value).Name).ToHashSet(StringComparer.Ordinal);
        var texts = new Dictionary<string, (bool Inside, int Depth, string Text)>(StringComparer.Ordinal);

        (bool Inside, int Depth, string Text) Text(string name)
        {
            if (texts.TryGetValue(name, out var known)) return known;
            var (node, _, line, _) = lines[name];
            texts[name] = (false, 0, ""); // lines that read each other: neither stands inside the other
            var depth = 0;
            foreach (var wire in line!.Arguments.Select(item => item.Value).OfType<WireOperand>())
                if (lines.ContainsKey(wire.Name) && Text(wire.Name) is { Inside: true } inner) depth = Math.Max(depth, inner.Depth + 1);
            var text = line.Form == LineForm.Input ? "" : EffectExpression.Write(line.Form is LineForm.Infix or LineForm.Call ? new WireOperand(name, null, 1) : line.Arguments[0].Value,
                wire => wire.Name == name ? line : lines.TryGetValue(wire.Name, out var other) && texts[wire.Name].Inside ? other.Line : null);
            var isPart = node.ExpressionOwner is not null && readers.GetValueOrDefault(name) == 1;
            var isLoose = readers.GetValueOrDefault(name) == 1 && !kept.Contains(name) && line.Form is LineForm.Infix or LineForm.Call && node.Name == GraphNodeDefinition.Find(node.Kind)?.Name &&
                text.Length <= LongLine && depth <= DeepLine;
            return texts[name] = (isPart || isLoose, depth, text);
        }

        var body = new StringBuilder();
        foreach (var comment in comments)
            foreach (var line in Lines(comment)) body.Append(line.Length == 0 ? "//" : "// " + line).Append('\n');
        var empty = true;
        foreach (var group in cards.GroupBy(card => card.Line!.Form switch { LineForm.Input => 0, LineForm.Output => 2, _ => 1 }).OrderBy(group => group.Key))
        {
            var before = body.Length;
            foreach (var card in group)
            {
                var (inside, _, text) = Text(card.Name);
                if (inside) continue;
                if (body.Length == before && !empty) body.Append('\n');
                body.Append(card.Line!.Form switch
                {
                    LineForm.Input => card.Raw,
                    LineForm.Output => $"output {Words.Name(card.Name)} = {text}",
                    _ => $"{Words.Name(card.Name)} = {text}"
                }).Append('\n');
            }
            empty &= body.Length == before;
        }
        return new(body.ToString().TrimEnd('\n'), []);
    }
}
