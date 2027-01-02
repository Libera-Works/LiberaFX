using System.Text.Json.Nodes;
using LiberaFx.Models.Graph;

namespace LiberaFx.Converter.Language;

/// <summary>#612: a graph whose lines are the text of a Code node (<see cref="CodeText"/>). Its lines are read like all others; only how they are taken apart, their ids and their places differ.</summary>
public static partial class EffectReader
{
    private sealed partial class Reading
    {
        /// <summary>The card of each graph that is a text; empty for a module, which has none.</summary>
        private readonly Dictionary<string, Guid> _cards = new(StringComparer.Ordinal);

        private readonly HashSet<string> _pictures = new(StringComparer.Ordinal);
        private bool IsInPicture(string path) => path == EffectFile.Main ? file.Settings[CodeText.PictureKey] is JsonValue value && value.TryGetValue(out bool picture) && picture : _pictures.Contains(path);

        /// <summary>Reads only the first turn of each <c>sum 8 { … }</c>, to know the type of its value.</summary>
        public bool IsProbe { get; init; }
        /// <summary>The node whose content the text is (#648); null for a Code node.</summary>
        public ContentText? Content { get; init; }
        private static readonly IReadOnlyDictionary<string, string> NoTypes = new Dictionary<string, string>();

        // Null when the first turn has a mistake: then it is said once, and not for each turn.
        private static IReadOnlyDictionary<string, string>? TurnTypes(IReadOnlyList<string> code, Guid card, bool picture, ContentText? content)
        {
            var probe = new EffectFile();
            if (picture) probe.Settings[CodeText.PictureKey] = true;
            probe.Graphs.Add(EffectFile.Main, new() { Code = [.. code] });
            var read = new Reading(probe, new Dictionary<(string, int), (int, string)>(), false) { IsProbe = true, Content = content }.RunCode(card, null);
            if (read.HasMistakes) return null;
            if (picture) return NoTypes; // every value has four channels there
            var types = GraphPolymorphism.Resolve(read.Graph);
            return read.Graph.Nodes.Where(node => node.Name.Contains('#') && node.Name.EndsWith('=')).ToDictionary(node => node.Name, node => types[node.Id].GetOutputPortType(types[node.Id].OutputPorts?.FirstOrDefault()?.Id) ?? types[node.Id].PortType, StringComparer.Ordinal);
        }

        private bool IsCode(string path, GraphNodeKind? owner, EffectGraphText text)
        {
            var settings = path == EffectFile.Main ? file.Settings : text.Settings;
            if (!settings.TryGetPropertyValue(CodeText.ViewKey, out var view)) return false;
            if (Text(view) == CodeText.View && (path == EffectFile.Main ? file.Module is not null : owner is null || owner == GraphNodeKind.GraphGroup)) return true;
            _problems.Add(new(path, 0, 0, Text(view) == CodeText.View ? "Only a Graph Group is shown as text. This graph is read as cards."
                : $"This version does not know the view {view?.ToJsonString() ?? "null"}. The graph is read as cards.", EffectProblemKind.Note));
            return false;
        }

        private GraphSnapshot Code(string path, EffectGraphText text, Guid? card, IDictionary<Guid, CodePlace>? places)
        {
            _cards[path] = card ?? Guid.Empty;
            foreach (var (name, data) in text.Data)
            {
                Loose(path, name, data);
                _problems.Add(new(path, 0, 0, $"There is data for '{name}', which a text cannot have. It is kept, but nothing uses it.", EffectProblemKind.Note));
            }
            var pins = ((path == EffectFile.Main ? file.Settings : text.Settings)[CodeText.PinsKey] as JsonArray)?.Select(Text).OfType<string>().ToArray() ?? [];
            // Somebody who repaired the text in the file has done with them.
            if (pins.Length > 0 && !ReadCode(string.Join('\n', text.Code), _cards[path], new Dictionary<string, Guid>(), null, IsInPicture(path)).HasMistakes) pins = [];
            var types = IsProbe ? null : CodeTurns.Has(text.Code) ? TurnTypes(text.Code, _cards[path], IsInPicture(path), Content) : NoTypes;
            var rows = CodeText.Rows(text.Code, line => Closed(path, line), types, pins, IsInPicture(path), Content);
            var graph = new GraphReading(this, path, new() { Code = text.Code, Ids = text.Ids, Rest = text.Rest }, IsInPicture(path) ? CodePictures.Owner : GraphNodeKind.GraphGroup, 0, rows).Run(places);
            return graph with { Code = string.Join('\n', text.Code) };
        }

        /// <summary>The ids of a text follow from its card and not from its path, so they stay when the card gets another name. A saved id belongs to its line, wherever that stands.</summary>
        private Guid CodeId(string path, string line, Guid card)
        {
            var saved = file.Graphs[path].Ids;
            var id = saved.GetValueOrDefault(line, CodeText.Id(card, line));
            for (var next = 2; !saved.ContainsKey(line) && saved.ContainsValue(id) || !_ids.Add(id); next++) id = CodeText.Id(card, $"{line}#again{next}");
            _names[id] = line;
            return id;
        }

        public CodeRead RunCode(Guid card, NodePlace? place)
        {
            var places = new Dictionary<Guid, CodePlace>();
            var graph = Code(EffectFile.Main, file.Graphs[EffectFile.Main], card, places);
            void Wrong(Guid? node, string message)
            {
                var at = node is { } id && places.TryGetValue(id, out var found) ? found : new(1, 1);
                _problems.Add(new(EffectFile.Main, at.Line, at.Column, message, EffectProblemKind.Wrong));
            }
            if (place is { } here)
                foreach (var problem in NodeAvailability.Problems(graph, here, []))
                    if (!problem.Plays) Wrong(problem.Node.Id, NodeAvailability.Describe(problem));
            if (_problems.All(problem => problem.Kind == EffectProblemKind.Note))
                try { GraphValidator.Validate(graph); }
                catch (Exception error) when (error is InvalidDataException or ArgumentException or KeyNotFoundException) { Wrong(NodeAvailability.TryGetNode(error, out var node, out _) ? node : null, error.Message); }
            return new(graph, [.. _problems.Distinct().OrderBy(problem => problem.Line).ThenBy(problem => problem.Column)], places);
        }
    }

    /// <summary>Throws for an input of a Code node with a type or a value that there is not.</summary>
    internal static void CheckInput(EffectLine line)
    {
        var (definition, kind) = IdentifyLine(line, GraphNodeKind.GraphGroup, allowUnknown: false);
        if (line.Arguments is [{ Value: WireOperand wire }, ..]) throw LineParser.Error(wire.Column, "The value of an input is a plain number, a vector, true or false.");
        BuildLineNode(line, definition, kind, line.Name!, Guid.Empty, child: null, static _ => null, data: null, ownerRenderer: null, linkId: null, layoutNameOverride: null,
            addKeyIds: static (_, _) => { }, readComponents: static (_, _, column) => throw LineParser.Error(column, "A curve or a table cannot stand in a Code node. Put its card outside, and bring its value in by an input."),
            allowData: false, allowHeld: false);
    }

    private sealed partial class Row
    {
        /// <summary>For a calculation inside a line of a text: the line, and the argument of it that this one is part of.</summary>
        public (string Line, int Argument)? Part { get; init; }
    }

    private sealed partial class GraphReading
    {
        public GraphSnapshot Run(IDictionary<Guid, CodePlace>? places)
        {
            var graph = Run();
            foreach (var row in _rows) places?.TryAdd(row.Id, new(row.Number, row.Line?.WordColumn ?? _problems.FirstOrDefault(problem => problem.Line == row.Number)?.Column ?? 1));
            return graph;
        }

        private readonly HashSet<Row> _kept = [];

        private void CodeLines(IReadOnlyList<CodeText.Row> code)
        {
            foreach (var item in code)
            {
                var row = new Row { Number = item.Number, Raw = item.Raw, Line = item.Line, Name = item.Name, Part = item.Argument };
                _rows.Add(row);
                if (item.IsKept) _kept.Add(row);
                _byName.Add(item.IsKept ? CodeText.KeptName(row.Name) : row.Name, row);
                if (item.Wrong is { } wrong) Close(row, wrong.Column, wrong.Message);
            }
        }

        private (GraphNodeDefinition? Definition, GraphNodeKind Kind) IdentifyCode(EffectLine line)
        {
            if (IsPicture(owner) && line.Form == LineForm.Call && EffectCalls.Find(line.Word) is var called && (called is null || !PictureTypes.Has(called.Kind) && CodeText.Refusal(called) is null))
                throw LineParser.Error(line.WordColumn, CodePictures.NoCall(line.Word));
            if (line.Form == LineForm.Call && line.Word == EffectCalls.Unknown) throw LineParser.Error(line.WordColumn, $"There is no call '{line.Word}'.");
            (GraphNodeDefinition? Definition, GraphNodeKind Kind) found;
            try { found = IdentifyLine(line, owner, allowUnknown: false); }
            catch (LineSyntaxException error) when (line.Form == LineForm.Call && error.Message == $"There is no call '{line.Word}'.")
            {
                throw LineParser.Error(error.Column, error.Message + NearNames.Hint(line.Word, EffectCalls.All.Where(call => !call.StartsWith("LiberaFx.", StringComparison.Ordinal) && CodeText.Refusal(EffectCalls.Find(call)!) is null)));
            }
            if (line.Form == LineForm.Call && CodeText.Refusal(found.Definition!) is { } refusal) throw LineParser.Error(line.WordColumn, refusal);
            return found;
        }

        private string NearLine(string name) => code is null ? "" : NearNames.Hint(name, _rows.Where(row => row.Part is null && !_kept.Contains(row) && !row.Name.Contains('#') && row.Line?.Form != LineForm.Output).Select(row => row.Name));

        /// <summary>Lines that read each other: the one that closes the circle is wrong.</summary>
        private void Circles()
        {
            var sources = _wires.Zip(_places, (wire, place) => (wire.SourceNodeId, place.Row, place.Column)).ToLookup(item => item.Row.Id);
            var rows = _rows.ToDictionary(row => row.Id);
            var done = new HashSet<Guid>();
            var open = new HashSet<Guid>();
            foreach (var start in _rows)
            {
                if (done.Contains(start.Id)) continue;
                var way = new Stack<(Row Row, IEnumerator<(Guid SourceNodeId, Row Row, int Column)> Next)>();
                void Enter(Row row)
                {
                    open.Add(row.Id);
                    way.Push((row, sources[row.Id].GetEnumerator()));
                }
                Enter(start);
                while (way.TryPeek(out var here))
                {
                    if (!here.Next.MoveNext())
                    {
                        way.Pop();
                        open.Remove(here.Row.Id);
                        done.Add(here.Row.Id);
                        continue;
                    }
                    var (source, _, column) = here.Next.Current;
                    if (done.Contains(source)) continue;
                    if (!open.Contains(source))
                    {
                        Enter(rows[source]);
                        continue;
                    }
                    // From the line that is read, over all that read it, to this one: only what the author gave a name.
                    var circle = way.Select(item => item.Row).TakeWhile(row => row.Id != source).Append(rows[source]).Select(row => row.Part?.Line ?? row.Name).Reverse().ToList();
                    var names = circle.Where((name, index) => index == 0 || circle[index - 1] != name).ToList();
                    if (names.Count > 1 && names[^1] == names[0]) names.RemoveAt(names.Count - 1);
                    Close(here.Row, column, names.Count == 1 ? "A line cannot use its own value." : $"These lines need each other's values: {List(names)}. One of them has to begin.");
                }
            }
        }

        /// <summary>A Select takes a number too, but <c>age ? a : b</c> says something else than its author means.</summary>
        private void Conditions(GraphSnapshot graph)
        {
            var choices = _rows.Where(row => row.Closed is null && row.Line is { IsChoice: true }).ToDictionary(row => row.Id);
            if (choices.Count == 0) return;
            foreach (var id in CodeSigns.WithoutCondition(graph, choices.Keys.ToHashSet()))
                Close(choices[id], choices[id].Line!.Arguments[0].Column, "The condition before '?' is true or false, such as 'x > 1'.");
        }

        private ExpressionOwner? OwnerInCode(Row row)
        {
            if (row.Closed is not null || row.Part is not var (name, argument) || !_byName.TryGetValue(name, out var owner) || owner.Closed is not null || argument >= owner.Line!.Arguments.Count) return null;
            try { return new(owner.Id, ResolveLineInput(owner.Pins, owner.Line!.Form, owner.Line.Arguments[argument], argument, allowPinIdNote: false, out _)); }
            catch (LineSyntaxException) { return null; }
        }

        /// <summary>A message with the text of a calculation in the place of its name, which nobody wrote.</summary>
        private EffectProblem Said(EffectProblem problem)
        {
            if (code is null || !problem.Message.Contains('#')) return problem;
            var message = problem.Message;
            foreach (var row in _rows.Where(row => row.Part is not null && row.Number == problem.Line))
            {
                var words = EffectExpression.Write(new WireOperand(row.Name, null, 1), wire => _byName.GetValueOrDefault(wire.Name) is { Part: not null, Line: { } line } ? CodeSigns.Written(line) : null);
                message = message.Replace($"'{row.Name}'", $"'{(words.Length <= 60 ? words : words[..60] + "…")}'", StringComparison.Ordinal).Replace($"'{row.Name}.", $"'{(words.Length <= 60 ? words : words[..60] + "…")}.", StringComparison.Ordinal);
            }
            return problem with { Message = message };
        }
    }
}
