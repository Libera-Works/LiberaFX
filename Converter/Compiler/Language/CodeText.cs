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
public sealed record CodeWritten(string? Text, IReadOnlyList<(Guid Node, string Reason)> Refused)
{
    /// <summary>What each card is called in the text.</summary>
    public IReadOnlyDictionary<Guid, string> Names { get; init; } = new Dictionary<Guid, string>();
}

/// <summary>
/// #612 (docs/design/code-node.md): the text of a Code node and the nodes that it is. A Code node is a Graph Group: each calculation in the text is an ordinary node of its own, also one
/// inside another, so nothing behind this file knows of the text, and nothing is joined. This file knows both ways and not which of them is saved: that is <see cref="GraphSnapshot.Code"/>,
/// which <see cref="EffectReader"/> and <see cref="EffectPrinter"/> put into the file.
/// </summary>
public static partial class CodeText
{
    public const int MaxLines = 400, MaxLetters = 4096, MaxCalculations = 1024;

    /// <summary>In the settings of a graph in the file: that it is shown as text.</summary>
    internal const string ViewKey = "view", View = "code";

    /// <summary>In the settings of a module: its texts stand in the graph of a picture (<see cref="CodePictures"/>). In an effect the cards around them say so.</summary>
    internal const string PictureKey = "picture";

    /// <summary>In the same settings, while the text has a mistake: the pins that no line says any more, each as its line with the number of its place in front. The wires around the card end at them until the text is right.</summary>
    internal const string PinsKey = "pins";

    /// <summary>The name of a calculation inside a line. No line can have it, as a name in the text has no #.</summary>
    /// <summary>What the card of a Code node shows: the lines that calculate, all of them up to four, else the first three and a row with the number of the others.
    /// The inputs are pins already, and what goes to an output stands at the end. A layout without the card reckons with the same rows.</summary>
    internal static (IReadOnlyList<string> First, int More) OnCard(string text)
    {
        string[] lines = [.. Lines(text).Select(line => line.Trim()).Where(line => line.Length > 0 && !line.StartsWith("//", StringComparison.Ordinal) && !InputLine().IsMatch(line))];
        return lines.Length <= 4 ? (lines, 0) : (lines[..3], lines.Length - 3);
    }

    [System.Text.RegularExpressions.GeneratedRegex(@"^(?:`(?:[^`\\]|\\.)*`|[\p{L}_][\p{L}\p{N}_]*)\s*:\s*input\b", System.Text.RegularExpressions.RegexOptions.CultureInvariant)]
    private static partial System.Text.RegularExpressions.Regex InputLine();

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
        var picture = CodePictures.Is(place, before);
        var read = EffectReader.ReadCode(text, card, ids, place, picture);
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
        if (renamed) read = EffectReader.ReadCode(text, card, ids, place, picture);
        // With a mistake nobody knows yet which pins the text will have, so none goes.
        return read.HasMistakes && Gone(before with { Nodes = [.. before.Nodes.Where(node => !IsPin(node) || ids.GetValueOrDefault(node.Name) == node.Id)] }, read.Graph) is { Count: > 0 } gones
            ? EffectReader.ReadCode(text, card, ids, place, picture, gones) : read;
    }

    // No name has two #, so no line can read a pin that none has any more.
    internal static string KeptName(string name) => "##" + name;

    private static bool IsPin(GraphNodeSnapshot node) => GroupBoundarySchema.IsInput(node.Kind) || GroupBoundarySchema.IsOutput(node.Kind);

    /// <summary>The pins of <paramref name="before"/> that the graph of a text does not have, each in front of the one that stood behind it.</summary>
    private static List<string> Gone(GraphSnapshot before, GraphSnapshot now)
    {
        var lines = Parts(now.Code ?? "");
        var said = EffectPrinter.PinLines(before);
        var gone = new List<string>();
        for (var index = 0; index < said.Count; index++)
        {
            if (now.Nodes.Any(node => IsPin(node) && node.Name == said[index].Name)) continue;
            var next = said.Skip(index + 1).Select(pin => lines.GetValueOrDefault(pin.Name)).FirstOrDefault(number => number > 0);
            gone.Add($"{(next > 0 ? next : Lines(now.Code ?? "").Length + 1)} {said[index].Text}");
        }
        return gone;
    }

    /// <summary>The same for a graph that has them already: what its file says beside the text.</summary>
    internal static IReadOnlyList<string> Kept(GraphSnapshot graph)
    {
        var lines = Parts(graph.Code!);
        // Only a pin that no line names is one of these, or one whose line cannot be read.
        if (graph.Nodes.All(node => !IsPin(node) || lines.ContainsKey(node.Name)) && graph.Nodes.All(node => !EffectReader.IsClosed(node.Kind))) return [];
        var read = EffectReader.ReadCode(graph.Code!, Guid.Empty, new Dictionary<string, Guid>(), null, CodePictures.Is(null, graph));
        return read.HasMistakes ? Gone(graph, read.Graph) : [];
    }

    // What the lines of a text are called, as far as that can be seen.
    private static Dictionary<string, int> Parts(string text)
    {
        var names = new Dictionary<string, int>(StringComparer.Ordinal);
        foreach (var line in CodeTurns.Join(Lines(text)))
            if (!line.Text.TrimStart().StartsWith("//", StringComparison.Ordinal) && EffectReader.Guess(line.Text) is { } name) names.TryAdd(name, line.Number);
        return names;
    }

    /// <summary>Where the nodes of a Code node stand in its text: for a message that names a node.</summary>
    public static IReadOnlyDictionary<Guid, CodePlace> Places(GraphNodeSnapshot card) => card.ChildGraph is { Code: { } text } graph ? Read(text, card.Id, graph).Places : new Dictionary<Guid, CodePlace>();

    /// <summary>The Code node in which a node stands, as the way to that node, and its line. Null for a node that is a card.</summary>
    internal static (GraphNodeSnapshot Card, GraphNodeSnapshot Node, IReadOnlyList<Guid> Path, CodePlace Place)? Find(GraphSnapshot? graph, Guid node)
    {
        foreach (var card in graph?.Nodes ?? [])
        {
            if (card.ChildGraph is not { } child) continue;
            if (child.Code is not null && child.Nodes.FirstOrDefault(item => item.Id == node) is { } line) return Places(card).TryGetValue(node, out var place) ? (card, line, [card.Id, node], place) : null;
            if (Find(child, node) is { } inside) return inside with { Path = [card.Id, .. inside.Path] };
        }
        return null;
    }

    /// <summary>For a mistake that only shows when the GPU's operators are made: "'embers', line 3: ", or nothing when its node is a card.</summary>
    internal static string Where(GraphSnapshot? graph, Exception error) =>
        NodeAvailability.Marked(error) is { } node && Find(graph, node) is { } found ? $"'{found.Card.Name}', line {found.Place.Line}: " : "";

    /// <summary>One calculation of the text, or a line that cannot be read.</summary>
    /// <param name="Argument">For a calculation inside a line: the argument of that line that it is part of.</param>
    internal sealed record Row(int Number, string Raw, string Name, EffectLine? Line, (int Column, string Message)? Wrong = null, (string Line, int Argument)? Argument = null)
    {
        /// <summary>A pin that no line says any more (<see cref="PinsKey"/>). No line can read it.</summary>
        public bool IsKept { get; init; }
    }

    /// <summary>The text of the content of a definition (<see cref="ContentText"/>), read for the settings and the width that <paramref name="content"/> has. Its nodes have the names of their lines.</summary>
    internal static CodeRead ReadContent(string text, ContentText content, NodePlace? place = null)
    {
        var read = EffectReader.ReadCode(text, Guid.Empty, new Dictionary<string, Guid>(), place, false, content: content);
        if (read.HasMistakes) return read;
        var names = read.Graph.Nodes.Select(node => (node.Kind, node.Name)).ToArray();
        var forgotten = content.Forgotten(names.Where(node => GroupBoundarySchema.IsInput(node.Kind)).Select(node => node.Name).ToHashSet(StringComparer.Ordinal),
            names.Where(node => GroupBoundarySchema.IsOutput(node.Kind)).Select(node => node.Name["output ".Length..]).ToHashSet(StringComparer.Ordinal)).ToArray();
        if (forgotten.Length == 0) return read with { Problems = [.. read.Problems, .. Types(read, content)] };
        return read with { Problems = [.. read.Problems, .. forgotten.Select(message => new EffectProblem(EffectFile.Main, Lines(text).Length, 1, message, EffectProblemKind.Wrong))] };
    }

    // What an output gives, and what an input reads without a wire, have the type that the definition says.
    private static IEnumerable<EffectProblem> Types(CodeRead read, ContentText content)
    {
        var types = GraphPolymorphism.Resolve(read.Graph);
        string? Gives(GraphConnectionSnapshot wire) => types[wire.SourceNodeId].GetOutputPortType(wire.SourcePortId);
        EffectProblem Wrong(GraphNodeSnapshot node, string message) => new(EffectFile.Main, read.Places[node.Id].Line, read.Places[node.Id].Column, message, EffectProblemKind.Wrong);
        foreach (var node in read.Graph.Nodes)
        {
            if (GroupBoundarySchema.IsOutput(node.Kind))
            {
                var (name, given) = (node.Name["output ".Length..], Gives(read.Graph.Connections.Single(wire => wire.TargetNodeId == node.Id)) ?? "");
                if (content.OutputType(name) is var wanted && !GraphMatrixTypes.Compatible(given, wanted))
                    yield return Wrong(node, $"The output '{name}' is {GraphNodeDefinition.DisplayPortType(wanted)}, and this line gives {GraphNodeDefinition.DisplayPortType(given)}.");
            }
            else if (GroupBoundarySchema.IsInput(node.Kind) && read.Graph.Nodes.FirstOrDefault(item => item.Name == LineParser.DefaultLine(node.Name)) is { } reads)
            {
                var given = reads.Kind == NamedValues.Declaration ? Gives(read.Graph.Connections.Single(wire => wire.TargetNodeId == reads.Id)) ?? "" : types[reads.Id].OutputPorts?.FirstOrDefault()?.PortType ?? types[reads.Id].PortType;
                if (!GraphMatrixTypes.Compatible(given, node.PortType))
                    yield return Wrong(node, $"The input '{node.Name}' is {GraphNodeDefinition.DisplayPortType(node.PortType)}, and it would read {GraphNodeDefinition.DisplayPortType(given)}.");
            }
        }
    }

    /// <summary>Takes the text apart. Every mistake is a row of its own.</summary>
    /// <param name="closed">Why a line cannot stay although it can be read, or null.</param>
    /// <param name="picture">The text stands in the graph of a picture.</param>
    /// <param name="types">The types of the values of its turns (<see cref="TurnContext"/>).</param>
    internal static IReadOnlyList<Row> Rows(IReadOnlyList<string> text, Func<int, (int Column, string Message)?> closed, IReadOnlyDictionary<string, string>? types, IReadOnlyList<string>? pins = null, bool picture = false, ContentText? content = null)
    {
        var all = CodeTurns.Join(text.Count > MaxLines ? [.. text.Take(MaxLines)] : text);
        var inside = new Dictionary<string, int>(StringComparer.Ordinal); // the names between curly brackets
        // First only what the lines are called and what they are: a name can be read above the line that has it.
        var lines = new Dictionary<string, EffectLine>(StringComparer.Ordinal);
        var names = new Dictionary<string, int>(StringComparer.Ordinal);
        content?.Begin();
        foreach (var said in all)
            if (Parse(said.Text, null, picture, out _, new(null) { Inside = (name, column) => inside.TryAdd(name, said.At(column).Line) }, content) is [.., var line] && names.TryAdd(line.Name!, said.Number)) lines.Add(line.Name!, line);
        // A line that is wrong has its name too, so that the ones that read it are not wrong as well.
        content?.Begin();
        foreach (var said in all)
            if (Parse(said.Text, null, picture, out _, content: content) is null && EffectReader.Guess(said.Text) is { } name && !name.Contains('#') && !said.Text.TrimStart().StartsWith("//", StringComparison.Ordinal)) names.TryAdd(name, said.Number);

        var kept = new Dictionary<string, (int Line, IReadOnlyList<EffectLine> Parts)>(StringComparer.Ordinal);
        foreach (var pin in pins ?? [])
            if (pin.IndexOf(' ') is > 0 and var at && int.TryParse(pin.AsSpan(0, at), System.Globalization.NumberStyles.None, System.Globalization.CultureInfo.InvariantCulture, out var place) &&
                Parse(pin[(at + 1)..], null, picture, out _, content: content) is [.., { Form: LineForm.Input or LineForm.Output } said] parts && !lines.ContainsKey(said.Name!)) kept.TryAdd(said.Name!, (Math.Max(1, place), parts));

        var rows = new List<Row>();
        var calculations = 0;
        var turns = new TurnContext(types) { LineOf = name => names.TryGetValue(name, out var line) ? line : null };
        content?.Begin();
        foreach (var said in all)
        {
            var (number, raw) = (said.Number, said.Text);
            var parts = Parse(raw, (parser, wire) =>
            {
                if (!names.ContainsKey(wire.Name) && wire.Name == CodeTurns.Index) throw LineParser.Error(wire.Column, $"'{CodeTurns.Index}' counts only in the curly brackets of sum, average, min and max.");
                if (!names.ContainsKey(wire.Name) && inside.TryGetValue(wire.Name, out var there)) throw LineParser.Error(wire.Column, $"'{wire.Name}' stands in the curly brackets of line {there} and counts only there.");
                return picture ? ReadInPicture(parser, wire, lines, names) : Read(parser, wire, lines, names);
            }, picture, out var wrong, turns, content);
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
                Add(rows, said, parts!);
                continue;
            }
            // A pin stays when only its value is wrong, so its wires do too.
            var own = EffectReader.Guess(raw);
            var stays = Pin(raw, wrong.Value.Column, picture) is { } pin && names.GetValueOrDefault(pin.Name!) == number ? pin : null;
            // Or when the card had it before, and the rest of the line cannot be read now.
            if (stays is null && own is not null && names.GetValueOrDefault(own) == number && kept.TryGetValue(own, out var old)) stays = old.Parts[^1];
            if (stays is not null) kept.Remove(stays.Name!);
            var called = stays is null && own is not null && names.GetValueOrDefault(own) == number ? own : $"#{number}";
            var place = said.At(wrong.Value.Column);
            rows.Add(new(place.Line, raw.Trim(), called, null, (place.Column, wrong.Value.Message)));
            if (stays is { Form: LineForm.Output }) stays = stays with { Arguments = [new(null, new WireOperand(called, null, place.Column), place.Column)] };
            if (stays is not null) rows.Add(new(place.Line, raw.Trim(), stays.Name!, stays));
        }
        if (text.Count > MaxLines) rows.Add(new(MaxLines + 1, "", $"#{MaxLines + 1}", null, (1, $"A Code node has at most {MaxLines} lines.")));
        foreach (var (name, (line, parts)) in kept.OrderBy(pin => pin.Value.Line))
        {
            if (rows.Any(row => row.Name == name)) continue;
            var said = new List<Row>();
            Add(said, new(line, "", 1), parts);
            var at = rows.FindIndex(row => !row.IsKept && row.Number >= line);
            rows.InsertRange(at < 0 ? rows.Count : at, said.Select(row => row with
            {
                IsKept = true, Argument = row.Argument is var (reader, argument) ? (KeptName(reader), argument) : null,
                Line = row.Line! with { Arguments = [.. row.Line.Arguments.Select(item => item.Value is WireOperand wire ? item with { Value = wire with { Name = KeptName(wire.Name) } } : item)] }
            }));
        }
        return rows;
    }

    private static bool IsCalculation(EffectLine line) => line.Form is not (LineForm.Input or LineForm.Output);

    private static IReadOnlyList<EffectLine>? Parse(string raw, Func<LineParser, WireOperand, Operand>? found, bool picture, out (int Column, string Message)? wrong, TurnContext? turns = null, ContentText? content = null)
    {
        wrong = null;
        if (raw.Length > MaxLetters && Lines(raw).Any(line => line.Length > MaxLetters))
        {
            wrong = (MaxLetters + 1, $"A line has at most {MaxLetters} letters.");
            return null;
        }
        try
        {
            var lines = LineParser.ParseCode(raw, Part, found, picture, turns ?? new(null), content);
            // An input is known here already, with its type and its value: when something is wrong with them, its pin stays.
            if (lines is [.., { Form: LineForm.Input } input]) EffectReader.CheckInput(input);
            return lines;
        }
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

    // The same in a picture, where a value has parts, and a number of another line is a constant of its own.
    private static Operand ReadInPicture(LineParser parser, WireOperand wire, Dictionary<string, EffectLine> lines, Dictionary<string, int> names)
    {
        var source = lines.GetValueOrDefault(wire.Name);
        var definition = source is { Form: LineForm.Call } ? EffectCalls.Find(source.Word) : null;
        if (!names.ContainsKey(wire.Name))
        {
            // time and image.uv need no brackets either, also not in image.uv.x.
            var dot = wire.Pin?.IndexOf('.') ?? -1;
            var word = wire.Pin is null ? CodePictures.Resolve(wire.Name) : $"{wire.Name}.{(dot < 0 ? wire.Pin : wire.Pin[..dot])}";
            if (CodePictures.Alone(word) is not { } alone) return wire;
            var call = parser.Extra(LineForm.Call, word, wire.Column);
            if (dot < 0) return call;
            (wire, definition) = (call with { Pin = wire.Pin![(dot + 1)..] }, alone);
        }
        if (wire.Pin is null || source is null && definition is null) return wire;
        if (CodePictures.Part(wire, definition) is var (channel, of)) return parser.Extra(LineForm.Call, channel, wire.Column, of);
        if (definition is null || NodePins.Of(definition, null, static _ => null) is var pins && pins.Output(wire.Pin) is not null) return wire;
        return source is not null && CodePictures.Number(wire, source, pins) is { } number ? parser.Constant(number)
            : throw LineParser.Error(wire.Column, $"'{wire.Name}.{wire.Pin}' has no number: a calculation gives its value.");
    }

    private static void Add(List<Row> rows, CodeTurns.Line said, IReadOnlyList<EffectLine> parts)
    {
        var line = parts[^1];
        var arguments = new Dictionary<string, int>(StringComparer.Ordinal);
        for (var index = 0; index < line.Arguments.Count; index++)
            if (line.Arguments[index].Value is WireOperand wire) arguments.TryAdd(wire.Name, index);
        // Whoever reads a calculation stands behind it.
        var last = 0;
        for (var index = parts.Count - 2; index >= 0; index--)
        {
            // What nothing reads, between curly brackets, belongs to what is calculated behind it.
            if (!arguments.TryGetValue(parts[index].Name!, out var argument)) arguments.Add(parts[index].Name!, argument = last);
            last = argument;
            foreach (var inner in parts[index].Arguments)
                if (inner.Value is WireOperand wire) arguments.TryAdd(wire.Name, argument);
        }
        foreach (var part in parts)
        {
            var (number, own) = Placed(said, part);
            rows.Add(new(number, said.Text.Trim(), part.Name!, own, Argument: ReferenceEquals(part, line) ? null : (line.Name!, arguments[part.Name!])));
        }
    }

    // A calculation between curly brackets has a line and columns of its own. An argument that stands in another line is shown where the calculation is.
    private static (int Number, EffectLine Line) Placed(CodeTurns.Line said, EffectLine part)
    {
        if (said.Count == 1) return (said.Number, part);
        var place = said.At(part.WordColumn);
        int Column(int column) => said.At(column) is var other && other.Line == place.Line ? other.Column : place.Column;
        return (place.Line, part with { WordColumn = place.Column, Arguments = [.. part.Arguments.Select(item => item with { Column = Column(item.Column), Value = item.Value with { Column = Column(item.Value.Column) } })] });
    }

    /// <summary>The pin of a line whose value cannot be read; null for a line that says none.</summary>
    private static EffectLine? Pin(string raw, int column, bool picture)
    {
        for (var at = raw.IndexOf('=', StringComparison.Ordinal); at > 0 && at <= MaxLetters; at = raw.IndexOf('=', at + 1))
        {
            // The name and the type stand before the mistake.
            if (at >= column && raw[..at].TrimStart().Length > 0 && column <= raw[..at].TrimEnd().Length) return null;
            if (Parse(raw[..at], null, picture, out _) is [{ Form: LineForm.Input } input]) return input;
            if (Parse(raw[..at] + "= 0", null, picture, out _) is [.., { Form: LineForm.Output } output]) return output;
        }
        return null;
    }

    /// <summary>The calls that a hint may offer to the one who writes this text: what its lists offer, and for the content of a standard node the internal nodes too (#648).</summary>
    /// <param name="content">The node whose content the text is; null for a Code node.</param>
    internal static IEnumerable<string> Offered(ContentText? content) => EffectCalls.All.Where(call => !call.StartsWith("LiberaFx.", StringComparison.Ordinal) &&
        EffectCalls.Find(call) is { } node && Refusal(node) is null && (content?.IsStandard == true || !node.IsInternalRuntime && !GraphConversionRegistry.IsNeverListed(node.Kind)));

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
        // "a > b" is a Compare. It has a Signal beside its condition, which no line can read.
        if (GraphLogicalSchema.IsCompare(definition)) return null;
        if (definition.PortCategory == GraphPortCategory.Signal || inputs.Any(port => port.Category == GraphPortCategory.Signal) || outputs?.Any(port => (port.Category ?? definition.PortCategory) == GraphPortCategory.Signal) == true)
            return "This node works with a Signal, which a Code node does not have. " + outside;
        return outputs is { Count: 0 } ? "This node gives no value." : null;
    }

    // ---- Nodes to text

    /// <param name="small">Gets the names of the numbers and the channels, which stand inside the line that reads them like a calculation does.</param>
    private static IReadOnlyList<EffectPrinter.CodeLine> InPicture(IReadOnlyList<EffectPrinter.CodeLine> cards, HashSet<string> small)
    {
        var byName = cards.ToDictionary(card => card.Name, StringComparer.Ordinal);
        var readers = cards.SelectMany(card => card.Line!.Arguments).Select(item => item.Value).OfType<WireOperand>().CountBy(wire => wire.Name).ToDictionary(StringComparer.Ordinal);
        var written = new List<EffectPrinter.CodeLine>(cards.Count);
        foreach (var card in cards)
        {
            var line = CodePictures.Written(card.Line!, wire => !byName.TryGetValue(wire.Name, out var source) ? null
                : (source.Line!, GraphNodeDefinition.Find(source.Node.Kind)?.OutputPorts?.FirstOrDefault()?.PortType ?? source.Node.PortType,
                    source.Line!.Form == LineForm.Input || readers[wire.Name] > 1 || source.Node.ExpressionOwner is null && source.Node.Name != GraphNodeDefinition.Find(source.Node.Kind)?.Name));
            if (line.Form is LineForm.Value or LineForm.Named && card.Line!.Form == LineForm.Call) small.Add(card.Name);
            written.Add(card with { Line = line });
        }
        return written;
    }

    // A line that is longer is hard to read, so what has no name of its own gets one instead.
    private const int LongLine = 120, DeepLine = 16;

    /// <summary>The graph of a group as text that gives the same nodes again. What was read once by one line, and has no name of its own, stands inside that line.</summary>
    public static CodeWritten Write(GraphSnapshot graph)
    {
        ArgumentNullException.ThrowIfNull(graph);
        var picture = CodePictures.Is(null, graph);
        var cards = EffectPrinter.CodeLines(graph, picture, out var comments);
        var refused = cards.Where(card => card.Reason is not null).Select(card => (card.Node.Id, card.Reason!)).ToArray();
        if (refused.Length > 0) return new(null, refused);
        var small = new HashSet<string>(StringComparer.Ordinal);
        if (picture) cards = InPicture(cards, small);
        var isCondition = CodeSigns.Conditions(graph);
        var byName = cards.ToDictionary(card => card.Name, card => card.Node.Id, StringComparer.Ordinal);
        cards = [.. cards.Select(card => card.Line is { } said ? card with { Line = CodeSigns.Written(said, wire => wire.Pin is null && byName.TryGetValue(wire.Name, out var node) && isCondition(node, null)) } : card)];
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
            var isLoose = readers.GetValueOrDefault(name) == 1 && !kept.Contains(name) && (line.Form is LineForm.Infix or LineForm.Call || small.Contains(name)) && node.Name == GraphNodeDefinition.Find(node.Kind)?.Name &&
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
        return new(body.ToString().TrimEnd('\n'), []) { Names = cards.ToDictionary(card => card.Node.Id, card => card.Name) };
    }
}
