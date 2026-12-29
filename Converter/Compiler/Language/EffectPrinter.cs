using System.Text;
using System.Text.Encodings.Web;
using System.Text.Json;
using System.Text.Json.Nodes;
using LiberaFx.Models.Graph;

namespace LiberaFx.Converter.Language;

/// <summary>
/// #395 stage 2: today's graph as the effect language. One node is one line, in the order of the nodes; nothing is joined or split. What was printed is read
/// again before it is given out, so a graph that the language cannot say is an error here and never a loss. The same graph always gives the same text.
/// </summary>
public static class EffectPrinter
{
    private const int LongestText = 200;
    private static readonly JsonSerializerOptions Strict = new(EffectReader.Options) { Encoder = JavaScriptEncoder.UnsafeRelaxedJsonEscaping };
    private static readonly JsonObject NoSettings = Settings(new GraphSnapshot([], []));

    /// <param name="names">The names of the lines from <see cref="EffectRead.Names"/>. A node without one gets a name from its title.</param>
    /// <param name="loose">What no line belonged to (<see cref="EffectRead.Loose"/>); it is written again.</param>
    /// <exception cref="InvalidDataException">The graph has something that the language cannot say. The message names the node.</exception>
    public static EffectFile Print(GraphSnapshot graph, IReadOnlyDictionary<Guid, string>? names = null, EffectFile? loose = null)
    {
        ArgumentNullException.ThrowIfNull(graph);
        var root = new Scope(graph, null, names ?? new Dictionary<Guid, string>(), 0);
        var lines = new Dictionary<Guid, string>();
        for (var turn = 0; ; turn++)
        {
            EffectFile Write(bool marks)
            {
                lines.Clear();
                root.Collect(lines);
                var file = new EffectFile { AssetId = graph.AssetId, Settings = Changed(graph) };
                root.Write(file, EffectFile.Main, lines, marks);
                return file;
            }
            // A closed line may well be readable by now, as somebody changed the lines around it. Whether everything else is said right shows with a mark in its place.
            var marked = Write(true);
            var read = EffectReader.Read(EffectFile.Read(marked.Write()));
            // What the shorter form of a line does not say is said in full, and then it is read once more.
            if (root.Check(read.Graph, read.Names, EffectFile.Main)) continue;
            if (!JsonNode.DeepEquals(Settings(read.Graph), Settings(graph)) || read.Graph.AssetId != graph.AssetId)
                throw new InvalidDataException("The settings of the effect cannot be written in the effect language.");
            var file = root.HasClosed ? Write(false) : marked;
            if (root.Renamed && turn < 8) continue;
            if (loose is not null) Add(file, loose);
            return file;
        }
    }

    private static void Add(EffectFile file, EffectFile loose)
    {
        foreach (var (name, value) in loose.Rest) file.Rest.TryAdd(name, value?.DeepClone());
        foreach (var (path, text) in loose.Graphs)
        {
            if (file.Graphs.TryAdd(path, text)) continue;
            var graph = file.Graphs[path];
            foreach (var (name, value) in text.Data) graph.Data.TryAdd(name, value?.DeepClone());
            foreach (var (name, value) in text.Rest) graph.Rest.TryAdd(name, value?.DeepClone());
        }
    }

    private static JsonObject Settings(GraphSnapshot graph)
    {
        var json = (JsonObject)JsonSerializer.SerializeToNode(graph with { Nodes = [], Connections = [], AssetId = null }, Strict)!;
        foreach (var name in new[] { "Nodes", "Connections", "AssetId" }) json.Remove(name);
        return json;
    }

    private static JsonObject Changed(GraphSnapshot graph) => new(Settings(graph).Where(pair => !JsonNode.DeepEquals(pair.Value, NoSettings[pair.Key]))
        .Select(pair => new KeyValuePair<string, JsonNode?>(pair.Key, pair.Value?.DeepClone())));

    private static JsonNode? Json(JsonElement value) => JsonNode.Parse(value.GetRawText(), documentOptions: new() { MaxDepth = 128 });
    private static JsonObject Typed(NodeParameterSnapshot parameter) => new() { ["type"] = parameter.Type, ["value"] = Json(parameter.Value) };

    /// <summary>One node and how much of its line is said in the short form.</summary>
    private sealed class Card(GraphNodeSnapshot node, int index)
    {
        public GraphNodeSnapshot Node { get; } = node;
        public int Index { get; } = index;
        public GraphNodeDefinition? Definition { get; } = GraphNodeDefinition.Find(node.Kind) is { } known && !UnknownNodes.IsUnknown(known) ? known : null;
        public bool Closed { get; } = EffectReader.IsClosed(node.Kind);
        public string Name { get; set; } = "";
        public Scope? Child { get; init; }
        public NodePins Pins { get; set; } = null!;
        public bool Full { get; set; }
        /// <summary>"open" or "fixed" when the types of the wires do not say it.</summary>
        public string? Type { get; set; }
        public GraphConnectionSnapshot? Trigger { get; set; }
        public List<GraphConnectionSnapshot> Wires { get; } = [];
    }

    private sealed class Scope
    {
        private readonly GraphSnapshot _graph;
        private readonly GraphNodeKind? _owner;
        private readonly List<Card> _cards = [];
        private readonly Dictionary<Guid, Card> _byId = [];
        private int[]? _order;
        private int _orders;
        private bool _renamed;

        public bool HasClosed => _cards.Any(card => card.Closed || card.Child?.HasClosed == true);
        /// <summary>The text of a closed line gives it, or another one, a name that the last text did not count on.</summary>
        public bool Renamed => _renamed || _cards.Any(card => card.Child?.Renamed == true);

        public Scope(GraphSnapshot graph, GraphNodeKind? owner, IReadOnlyDictionary<Guid, string> names, int depth)
        {
            if (depth > EffectReader.MaximumDepth) throw new InvalidDataException($"Graphs stand at most {EffectReader.MaximumDepth} deep in each other.");
            (_graph, _owner) = (graph, owner);
            foreach (var (node, index) in graph.Nodes.Select((node, index) => (node, index)))
            {
                if (node.Kind == GraphNodeKind.Comment) continue;
                var card = new Card(node, index) { Child = node.ChildGraph is { } child ? new(child, EffectReader.IsClosed(node.Kind) ? Was(node) : node.Kind, names, depth + 1) : null };
                if (!_byId.TryAdd(node.Id, card)) throw new InvalidDataException($"The id of '{node.Name}' belongs to two nodes.");
                _cards.Add(card);
            }
            Name(names, depth == 0);
        }

        private static GraphNodeKind? Was(GraphNodeSnapshot node) =>
            node.Parameters?.FirstOrDefault(item => item.Id == EffectReader.ClosedText)?.Value is { ValueKind: JsonValueKind.String } text ? EffectReader.KindIn(text.GetString()!) : null;

        // ---- Names

        private void Name(IReadOnlyDictionary<Guid, string> names, bool root)
        {
            var taken = new HashSet<string>(StringComparer.Ordinal);
            // The graph of a line 'main' would be the outermost one.
            if (root) taken.Add(EffectFile.Main);
            foreach (var card in _cards)
                if ((names.GetValueOrDefault(card.Node.Id) ?? (card.Closed ? card.Node.Name : null)) is { } name && !string.IsNullOrWhiteSpace(name) && taken.Add(name)) card.Name = name;
            var read = _graph.Connections.Select(wire => wire.SourceNodeId).ToHashSet();
            foreach (var card in _cards.Where(card => card.Name.Length == 0).OrderBy(card => Own(card) is null))
            {
                var name = Own(card);
                if (name is null)
                {
                    var implied = EffectCalls.Implied(Call(card));
                    name = !read.Contains(card.Node.Id) && card.Child is null && Words.IsPlain(implied) ? implied : Made(card.Node.Name, implied);
                }
                var unique = name;
                for (var next = 2; !taken.Add(unique); next++) unique = name + (char.IsAsciiDigit(name[^1]) ? "_" : "") + next;
                card.Name = unique;
            }
        }

        /// <summary>The inputs and outputs of a graph are what others see of it: they keep the name that the user gave them.</summary>
        private static string? Own(Card card)
        {
            var kind = card.Node.Kind;
            var name = kind == GraphNodeKind.InputSignal ? Parameter(card, "name") ?? card.Node.Name
                : GroupBoundarySchema.IsInput(kind) || GroupBoundarySchema.IsOutput(kind) || SpawnableGroupSchema.IsInput(kind) || SpawnableGroupSchema.IsOutput(kind) ||
                  SpawnableGroupSchema.IsSignalInput(kind) || SpawnableGroupSchema.IsSignalOutput(kind) || kind.Value.StartsWith("CpuParticleInput", StringComparison.Ordinal) ||
                  kind.Value.StartsWith("SpawnInput", StringComparison.Ordinal) ? card.Node.Name : null;
            return string.IsNullOrWhiteSpace(name) ? null : name;
        }

        private static string? Parameter(Card card, string id) =>
            card.Node.Parameters?.FirstOrDefault(item => item.Id == id)?.Value is { ValueKind: JsonValueKind.String } value ? value.GetString() : null;

        /// <summary>"Random In Sphere" is randomInSphere.</summary>
        private static string Made(string title, string implied)
        {
            var words = new List<string>();
            var word = new StringBuilder();
            foreach (var c in title + " ")
                if (char.IsLetterOrDigit(c)) word.Append(c);
                else if (word.Length > 0)
                {
                    words.Add(word.ToString());
                    word.Clear();
                }
            if (words.Count == 0) return Words.IsPlain(implied) ? implied : "node";
            var name = EffectCalls.Lower(words[0]) + string.Concat(words.Skip(1).Select(item => char.ToUpperInvariant(item[0]) + item[1..]));
            if (!Words.IsStart(name[0])) name = "_" + name;
            return Words.IsKept(name) ? name + "_" : name;
        }

        private static string Call(Card card)
        {
            if (EffectCalls.Name(card.Node.Kind) is { } call) return call;
            var kind = card.Node.Kind.Value;
            return kind.Split('.').All(Words.IsPlain) && kind != EffectCalls.Unknown && EffectCalls.Find(kind) is null ? kind : EffectCalls.Unknown;
        }

        /// <summary>The names of all lines, as the pins of a node have those of the graph inside it.</summary>
        public void Collect(Dictionary<Guid, string> lines)
        {
            foreach (var card in _cards)
            {
                lines.TryAdd(card.Node.Id, card.Name);
                card.Child?.Collect(lines);
            }
        }

        // ---- The text

        public void Write(EffectFile file, string path, Dictionary<Guid, string> names, bool marks)
        {
            _renamed = false;
            var text = new EffectGraphText { Settings = path == EffectFile.Main ? [] : Changed(_graph) };
            file.Graphs.Add(path, text);
            foreach (var card in _cards)
            {
                card.Pins = new(card.Definition is null ? null : NodePins.Effective(card.Node), card.Node.ChildGraph, names.GetValueOrDefault);
                card.Trigger = null;
                card.Wires.Clear();
            }
            foreach (var wire in _graph.Connections)
            {
                if (!_byId.TryGetValue(wire.TargetNodeId, out var target) || !_byId.ContainsKey(wire.SourceNodeId))
                    throw new InvalidDataException("A wire ends at a node that is not in its graph.");
                if (target.Trigger is null && Starts(wire, target)) target.Trigger = wire;
                else if (!target.Closed) target.Wires.Add(wire);
            }
            // In an 'on' that is closed no other can stand, so there the wire is an argument.
            var inside = 0;
            foreach (var card in _cards)
            {
                if (inside > 0 && !card.Closed && card.Trigger is { } wire)
                {
                    card.Trigger = null;
                    card.Wires.Insert(0, wire);
                }
                inside = Math.Max(inside - 1, Lines(card));
            }
            var read = new HashSet<Guid>();
            var written = _cards.Select(card => (card, line: Line(card, text, read, marks))).ToArray();
            var places = new List<(int At, Card Card, string? Nameless)>();
            Card? before = null;
            var dead = 0;
            foreach (var (card, line) in written)
            {
                var follows = card.Trigger is null && card.Closed && before is not null && Has(card, EffectReader.ClosedInside) || card.Trigger is { } wire && before is not null && wire.SourceNodeId == before.Node.Id && before.Pins.First(true, out var next) && next == wire.SourcePortId;
                if (!follows)
                {
                    if (before is not null || dead > 0 && card.Trigger is not null) text.Code.Add("}");
                    if (card.Trigger is not null) dead = 0;
                    if (card.Trigger is { } start) text.Code.Add($"on {Source(start, true, false, read)} {{");
                }
                before = follows || card.Trigger is not null ? card : null;
                places.Add((text.Code.Count, card, line.Nameless));
                text.Code.Add(card.Closed ? line.Text : (before is null && dead == 0 ? "" : "  ") + line.Text);
                if (dead > 0 && --dead == 0) text.Code.Add("}");
                if (!marks && Lines(card) is > 0 and var lines) dead = lines;
            }
            if (dead > 0) text.Code.Add("}");
            if (before is not null) text.Code.Add("}");
            // A line that nobody reads has no name when its call says it. That is known only now, as an 'on' further down can name it.
            // Nor may a closed line have the name in its text: that one would then be the first to take it.
            var claimed = _cards.Where(card => card.Closed).Select(card => EffectReader.Names([Parsed(Parameter(card, EffectReader.ClosedText) ?? "")])[0]).ToHashSet();
            foreach (var (at, card, nameless) in places)
                if (nameless is not null && !read.Contains(card.Node.Id) && !claimed.Contains(card.Name)) text.Code[at] = text.Code[at][..^text.Code[at].TrimStart().Length] + nameless;
            if (!marks && _cards.Any(card => card.Closed)) Rename(text.Code, places);
            foreach (var card in _cards)
            {
                var place = new JsonObject { ["x"] = card.Node.X, ["y"] = card.Node.Y };
                if (card.Node.Name != card.Name) place["title"] = card.Node.Name;
                text.Layout[card.Name] = place;
                var key = EffectFile.Path(path, card.Name);
                if (card.Node.Id != EffectReader.DerivedId(file.AssetId, key)) file.Ids[key] = card.Node.Id;
            }
            // An exposed value names the line that has it. The id of a node that is gone stays.
            foreach (var target in EffectReader.Targets(text.Settings))
                if (target["NodeId"] is JsonValue saved && saved.TryGetValue(out string? words) && Guid.TryParse(words, out var id) && _byId.TryGetValue(id, out var card))
                {
                    target.Remove("NodeId");
                    target.Insert(0, EffectReader.TargetLine, card.Name);
                }
            foreach (var (node, index) in _graph.Nodes.Select((node, index) => (node, index)))
                if (node.Kind == GraphNodeKind.Comment) text.Comments.Add(Comment(node, index));
            var types = new JsonObject(_cards.Where(card => card.Type is not null).Select(card => new KeyValuePair<string, JsonNode?>(card.Name, card.Type)));
            if (types.Count > 0) text.Today["types"] = types;
            var bare = new JsonArray([.. _cards.Where(card => card.Node.Parameters is null).Select(card => (JsonNode?)JsonValue.Create(card.Name))]);
            if (bare.Count > 0) text.Today["noParameters"] = bare;
            if (_order is not null) text.Today["wires"] = new JsonArray([.. _order.Select(index => (JsonNode?)JsonValue.Create(index))]);
            foreach (var card in _cards) card.Child?.Write(file, EffectFile.Path(path, card.Name), names, marks);
        }

        /// <summary>How many lines stand in an 'on' that is closed.</summary>
        private static int Lines(Card card) => card.Closed && card.Node.Parameters?.FirstOrDefault(item => item.Id == EffectReader.ClosedLines)?.Value is { ValueKind: JsonValueKind.Number } value &&
            value.TryGetInt32(out var count) ? Math.Max(0, count) : 0;

        private static bool Has(Card card, string id) => card.Node.Parameters?.Any(item => item.Id == id) == true;

        private static (string Raw, EffectLine? Line) Parsed(string raw)
        {
            try { return (raw, LineParser.Parse(raw)); }
            catch (LineSyntaxException) { return (raw, null); }
        }

        /// <summary>Gives the lines the names that the reader will give them, as a closed line can say any name.</summary>
        private void Rename(List<string> code, List<(int At, Card Card, string? Nameless)> places)
        {
            var names = EffectReader.Names(code.Select(Parsed).ToArray());
            var taken = names.OfType<string>().ToHashSet(StringComparer.Ordinal);
            foreach (var (at, card, _) in places)
            {
                var name = names[at];
                for (var next = 1; name is null; next++) // an 'on' or a } that is closed comes after all others
                    if (taken.Add("unread" + (next == 1 ? "" : next))) name = "unread" + (next == 1 ? "" : next);
                if (name == card.Name) continue;
                card.Name = name;
                _renamed = true;
            }
        }

        /// <summary>The wire that is the 'on' of a line.</summary>
        private bool Starts(GraphConnectionSnapshot wire, Card target)
        {
            if (target.Pins.MainSignal is not { } main || wire.TargetPortId != main) return false;
            return (target.Pins.Definition?.GetInputPortCategory(main) ?? _byId[wire.SourceNodeId].Pins.Definition?.GetOutputPortCategory(wire.SourcePortId)
                ?? GraphPortCategory.Signal) == GraphPortCategory.Signal;
        }

        private string Source(GraphConnectionSnapshot wire, bool signal, bool any, HashSet<Guid> read)
        {
            var source = _byId[wire.SourceNodeId];
            read.Add(source.Node.Id);
            var bare = (source.Pins.First(signal, out var first) || any && source.Pins.First(!signal, out first)) && first == wire.SourcePortId;
            return Words.Name(source.Name) + (bare ? "" : "." + (wire.SourcePortId is not { } port ? "``" : source.Closed && Words.IsPath(port) ? port : source.Pins.OutputText(port)));
        }

        private sealed record Argument(string? Port, string? Name, string Text, bool IsWire);

        private (string Text, string? Nameless) Line(Card card, EffectGraphText text, HashSet<Guid> read, bool marks)
        {
            var data = new JsonObject();
            if (card.Closed)
            {
                if (card.Node.Parameters?.FirstOrDefault(item => item.Id == EffectReader.ClosedData) is { } saved) text.Data[card.Name] = Json(saved.Value);
                return (marks ? $"{Words.Name(card.Name)} = {(Was(card.Node) is { } kind ? EffectCalls.Name(kind) : "")}(?" : Parameter(card, EffectReader.ClosedText) ?? "", null);
            }
            var arguments = Arguments(card, data, read);
            Rest(card, data);
            if (data.Count > 0) text.Data[card.Name] = data;
            var name = Words.Name(card.Name);
            if (!card.Full && Short(card, name, arguments) is { } line) return (line, null);
            var call = Call(card);
            var positional = 0;
            if (card.Definition?.InputPorts is not null)
                while (positional < arguments.Count && arguments[positional].Port == ((char)('a' + positional)).ToString()) positional++;
            var words = arguments.Select((item, index) => item.Name is null || index < positional ? item.Text : $"{item.Name}: {item.Text}");
            if (call == EffectCalls.Unknown) words = words.Prepend(Words.Text(card.Node.Kind.Value));
            var whole = $"{call}({string.Join(", ", words)})";
            return ($"{name} = {whole}", card.Name == EffectCalls.Implied(call) && card.Child is null ? whole : null);
        }

        /// <summary>The forms that are shorter than a call; null when the node has more to say.</summary>
        private string? Short(Card card, string name, List<Argument> arguments)
        {
            var (node, kind) = (card.Node, card.Node.Kind);
            var only = arguments.Count == 0 ? "" : " = " + arguments[0].Text;
            var isFirst = arguments.Count == 0 || arguments.Count == 1 && !arguments[0].IsWire && arguments[0].Port == card.Definition?.Parameters.FirstOrDefault()?.Id;
            if (kind == GraphNodeKind.InputSignal)
            {
                if (Parameter(card, "name") != card.Name || node.Parameters![0].Id != "name" || arguments.Count > 2 || arguments.Any(item => item.IsWire)) return null;
                if (arguments.Count == 1) return $"signal {name}";
                return arguments[1].Port == "valueType" && arguments[1].Text.StartsWith('.') && !arguments[1].Text.StartsWith(".#", StringComparison.Ordinal) ? $"signal {name} : {arguments[1].Text[1..]}" : null;
            }
            if (arguments.Count == 1 && arguments[0] is { IsWire: true, Port: null } && EffectReader.OutputDefinition(node.PortType)?.Kind == kind) return $"output {name}{only}";
            if (isFirst && card.Definition is { } definition && GraphNodeDefinition.Core.Contains(definition))
            {
                foreach (var (form, word) in new[] { (LineForm.Input, "input"), (LineForm.Capture, "capture") })
                    if (EffectReader.InputPrefix(form, _owner) is var prefix && EffectCalls.TypeWord(definition, prefix) is { } type && Words.IsPlain(type) && EffectReader.InputDefinition(prefix, type) == definition)
                        return $"{name} : {word} {type}{only}";
                if (arguments.Count == 1 && node.Parameters![0].Value is var value && value.ValueKind switch
                {
                    JsonValueKind.Number => kind == GraphNodeKind.Float,
                    JsonValueKind.True or JsonValueKind.False => kind.Value == "Bool",
                    JsonValueKind.Array => kind.Value == "FloatX" + value.GetArrayLength(),
                    _ => false
                } && arguments[0].Text != "@") return name + only;
            }
            if (arguments.Count == 2 && arguments[0].Port == "a" && arguments[1].Port == "b" && arguments.All(item => item.Text != "@"))
                foreach (var sign in new[] { "+", "-", "*", "/" })
                    if (EffectReader.InfixDefinition(sign, _owner) is var infix && (infix.Kind == kind ||
                        GraphPolymorphism.TryFamily(infix.Kind, out var family) && family.Variants.Values.Any(variant => variant.Kind == kind)))
                        return $"{name} = {arguments[0].Text} {sign} {arguments[1].Text}";
            return null;
        }

        private List<Argument> Arguments(Card card, JsonObject data, HashSet<Guid> read)
        {
            var values = new JsonObject();
            var held = new JsonObject();
            var arguments = new List<Argument>();
            var free = card.Wires.ToList();
            var ports = card.Pins.Definition?.InputPorts?.Select(port => (string?)port.Id).ToList();
            int Place(string? port) => ports is null ? port is null ? -1 : int.MaxValue : ports.IndexOf(port) is >= 0 and var place ? place : int.MaxValue;
            Argument Wire(GraphConnectionSnapshot wire)
            {
                var signal = card.Pins.Definition is { } definition && definition.GetInputPortCategory(wire.TargetPortId) == GraphPortCategory.Signal;
                var name = wire.TargetPortId is { } port ? card.Pins.InputText(port) : card.Pins.Definition?.InputPorts is null ? null : "``";
                return new(wire.TargetPortId, name, Source(wire, signal, card.Pins.Definition is null, read), true);
            }
            foreach (var parameter in card.Node.Parameters ?? [])
            {
                var name = Words.Pin(parameter.Id);
                var over = free.FindIndex(wire => wire.TargetPortId == parameter.Id && card.Pins.InputText(parameter.Id) == name);
                if (over >= 0)
                {
                    held[name] = Typed(parameter);
                    arguments.Add(Wire(free[over]));
                    free.RemoveAt(over);
                    continue;
                }
                var infix = !card.Full && parameter.Id is "a" or "b";
                var literal = Literal(parameter, card.Definition, infix);
                if (literal is null) values[name] = Typed(parameter);
                arguments.Add(new(parameter.Id, name, literal ?? "@", false));
            }
            if (Overrides(card) is { } overrides)
                foreach (var item in overrides)
                {
                    var name = card.Pins.ItemText(item.ItemId);
                    var literal = item.Components is [{ Curve: null, Value: { } value }] ? Constant(value)?.Text : null;
                    if (literal is null) values[name] = new JsonObject { ["components"] = JsonSerializer.SerializeToNode(item.Components, Strict) };
                    arguments.Add(new("", name, literal ?? "@", false));
                }
            // The wires stand where their pins are on the card, between the values, which keep their order.
            foreach (var wire in free.OrderBy(wire => Place(wire.TargetPortId)))
            {
                var place = Place(wire.TargetPortId);
                var at = arguments.FindIndex(item => Place(item.Port) > place);
                arguments.Insert(at < 0 ? arguments.Count : at, Wire(wire));
            }
            if (values.Count > 0) data["values"] = values;
            if (held.Count > 0) data["held"] = held;
            return arguments;
        }

        private static IReadOnlyList<GroupInstanceValue>? Overrides(Card card) =>
            card.Node.GroupOverrides is { Count: > 0 } all && all.All(item => card.Pins.Item(card.Pins.ItemText(item.ItemId)) == item.ItemId) ? all : null;

        /// <summary>What a line does not say: a curve, the module that a group came from, and whatever a node gets in future.</summary>
        private static void Rest(Card card, JsonObject data)
        {
            var node = card.Node with { ChildGraph = null, Parameters = null, GroupOverrides = Overrides(card) is null ? card.Node.GroupOverrides : null };
            var json = (JsonObject)JsonSerializer.SerializeToNode(node, Strict)!;
            foreach (var name in new[] { "Id", "Kind", "Name", "X", "Y", "KindDomain" }) json.Remove(name);
            var definition = GraphNodeDefinition.Find(node.Kind);
            if (node.PortType == definition?.PortType) json.Remove("PortType");
            if (node.PortCategory == definition?.PortCategory) json.Remove("PortCategory");
            if (!node.IsPolymorphic || GraphPolymorphism.TryFamily(node.Kind, out _)) json.Remove("IsPolymorphic");
            foreach (var (name, value) in json) data[name] = value?.DeepClone();
        }

        // ---- Values

        private static (string Text, LiteralOperand Value)? Constant(JsonElement value)
        {
            var raw = value.GetRawText();
            switch (value.ValueKind)
            {
                case JsonValueKind.Number when IsNumber(value): return (raw, new(LiteralKind.Number, raw, 1, null, 0));
                case JsonValueKind.True or JsonValueKind.False: return (raw, new(LiteralKind.Bool, raw, 1, null, 0));
                case JsonValueKind.String when raw.Length <= LongestText:
                    // Half a character is no text; it stays JSON.
                    try { return (Words.Text(value.GetString()!), new(LiteralKind.Text, raw, 1, null, 0)); }
                    catch (InvalidOperationException) { return null; }
                case JsonValueKind.Array when value.GetArrayLength() is >= 2 and <= 4 && value.EnumerateArray().All(IsNumber):
                    return ($"({string.Join(", ", value.EnumerateArray().Select(item => item.GetRawText()))})", new(LiteralKind.Tuple, raw, value.GetArrayLength(), null, 0));
                default: return null;
            }
            static bool IsNumber(JsonElement value) => value.ValueKind == JsonValueKind.Number && value.TryGetDouble(out var number) && double.IsFinite(number);
        }

        private static string? Literal(NodeParameterSnapshot parameter, GraphNodeDefinition? definition, bool infix)
        {
            // The type of the pin; null when the node has none of this name.
            var wanted = definition?.Parameters.FirstOrDefault(item => item.Id == parameter.Id)?.Type;
            if (GraphEnumDefinition.TryGetTypeId(parameter.Type, out var id))
            {
                if (parameter.Type != wanted || parameter.Value.ValueKind != JsonValueKind.Number || !parameter.Value.TryGetInt32(out var number)) return null;
                var name = GraphEnumDefinition.All.TryGetValue(id, out var choices) ? choices.Values.FirstOrDefault(item => item.Value == number)?.Name : null;
                return name is not null ? "." + Words.Pin(name) : FormattableString.Invariant($".#{number}");
            }
            if (Constant(parameter.Value) is not { } constant) return null;
            if (EffectCalls.IsRenderer(definition, parameter.Id) && parameter.Type == "string" && parameter.Value.ValueKind == JsonValueKind.String)
            {
                var renderer = parameter.Value.GetString()!;
                // What is no renderer and no id is said with its type, so that it is not looked for.
                return EffectCalls.Renderer(renderer) is { } call ? Words.Text(call) : EffectReader.IsRendererId(renderer) ? constant.Text : "string " + constant.Text;
            }
            if ((definition is not null && wanted is null ? null : EffectReader.TypeOf(constant.Value, wanted)) == parameter.Type) return constant.Text;
            if (infix && wanted is not null && EffectReader.TypeOf(constant.Value, wanted) is null && EffectReader.TypeOf(constant.Value, null) == parameter.Type &&
                constant.Value.Kind is LiteralKind.Number or LiteralKind.Tuple) return constant.Text;
            return Words.Types.Contains(parameter.Type) && EffectReader.TypeOf(constant.Value, parameter.Type) is not null ? $"{parameter.Type} {constant.Text}" : null;
        }

        private static JsonObject Comment(GraphNodeSnapshot node, int index)
        {
            var definition = GraphNodeDefinition.Find(GraphNodeKind.Comment)!;
            var comment = new JsonObject { ["id"] = node.Id.ToString("D") };
            if (node.Name != definition.Name) comment["title"] = node.Name;
            (comment["x"], comment["y"], comment["index"]) = (node.X, node.Y, index);
            if (node.Parameters is null) return comment;
            var values = new JsonObject();
            foreach (var parameter in node.Parameters)
                values[parameter.Id] = parameter.Type != definition.Parameters.FirstOrDefault(item => item.Id == parameter.Id)?.Type ||
                    parameter.Value.ValueKind is JsonValueKind.Object or JsonValueKind.Null or JsonValueKind.Array ? Typed(parameter)
                    : parameter.Value.ValueKind == JsonValueKind.String && parameter.Value.GetString() is { } text && text.Contains('\n')
                        ? new JsonArray([.. text.Split('\n').Select(line => (JsonNode?)JsonValue.Create(line))]) : Json(parameter.Value);
            comment["values"] = values;
            return comment;
        }

        // ---- Reading it again

        /// <summary>Compares with what was read. True when something changed in how a line is said, so that it must be written again.</summary>
        public bool Check(GraphSnapshot read, IReadOnlyDictionary<Guid, string> names, string path)
        {
            InvalidDataException Lost(GraphNodeSnapshot node, string what) => new($"'{node.Name}' ({node.Kind.Value}) in the graph '{path}' cannot be written in the effect language: {what}.");
            var (again, changed) = (false, false);
            if (read.Nodes.Count != _graph.Nodes.Count) throw new InvalidDataException($"The graph '{path}' cannot be written in the effect language: it has {_graph.Nodes.Count} nodes and gives {read.Nodes.Count}.");
            var made = read.Nodes.Where(node => node.Kind != GraphNodeKind.Comment).ToArray();
            for (var index = 0; index < _cards.Count; index++)
            {
                var (card, node) = (_cards[index], made[index]);
                if (names.GetValueOrDefault(node.Id) is { } name && name != card.Name)
                    throw Lost(card.Node, $"its line is called '{name}' when it is read, and not '{card.Name}'");
                if (card.Closed ? EffectReader.IsClosed(node.Kind) && Bare(node) == Bare(card.Node) : Text(node) == Text(card.Node)) continue;
                changed = true;
                if (!card.Closed && card.Type is null && GraphPolymorphism.TryFamily(card.Node.Kind, out _) && node.IsPolymorphic != card.Node.IsPolymorphic) card.Type = card.Node.IsPolymorphic ? "open" : "fixed";
                else if (!card.Closed && card.Type is null && node.IsPolymorphic) card.Type = "fixed";
                else if (!card.Closed && !card.Full) card.Full = true;
                else throw Lost(card.Node, $"it is read as {Difference(card.Node, node)}");
            }
            if (changed) return true;
            for (var index = 0; index < read.Nodes.Count; index++)
                if (!EffectReader.IsClosed(_graph.Nodes[index].Kind) && Text(read.Nodes[index]) != Text(_graph.Nodes[index])) throw Lost(_graph.Nodes[index], $"it is read as {Difference(_graph.Nodes[index], read.Nodes[index])}");
            if (path != EffectFile.Main && !JsonNode.DeepEquals(Settings(read), Settings(_graph))) throw new InvalidDataException($"The settings of the graph '{path}' cannot be written in the effect language.");
            if (!read.Connections.SequenceEqual(_graph.Connections))
            {
                var places = read.Connections.Select((wire, index) => (wire, index)).ToDictionary(item => item.wire, item => item.index);
                if (_orders > 3 || places.Count != _graph.Connections.Count || _graph.Connections.Any(wire => !places.ContainsKey(wire)))
                    throw new InvalidDataException($"A wire in the graph '{path}' cannot be written in the effect language: " +
                        (_graph.Connections.FirstOrDefault(wire => !places.ContainsKey(wire)) is { } missing
                            ? $"from '{_byId[missing.SourceNodeId].Node.Name}' ({missing.SourcePortId}) to '{_byId[missing.TargetNodeId].Node.Name}' ({missing.TargetPortId})." : "their order."));
                // A line that is said in another way by now can give its wires in another order, so the old one is no help.
                _order = _order is null ? _graph.Connections.Select(wire => places[wire]).ToArray() : null;
                _orders++;
                again = true;
            }
            for (var index = 0; index < _cards.Count; index++)
                if (_cards[index].Child is { } child) again |= child.Check(made[index].ChildGraph!, names, EffectFile.Path(path, _cards[index].Name));
            return again;
        }

        /// <summary>A closed line without its text, which a mark took the place of.</summary>
        private static string Bare(GraphNodeSnapshot node) => Text(node with { Kind = new(EffectReader.ClosedPrefix), PortType = "", Parameters = null, PortCategory = default });
        private static string Text(GraphNodeSnapshot node) => JsonSerializer.Serialize(node with { ChildGraph = node.ChildGraph is null ? null : new([], []) }, Strict);

        private static string Difference(GraphNodeSnapshot node, GraphNodeSnapshot read)
        {
            var (a, b) = (Text(node), Text(read));
            var at = a.Zip(b).TakeWhile(pair => pair.First == pair.Second).Count();
            string Cut(string text) => text[Math.Max(0, at - 40)..Math.Min(text.Length, at + 60)];
            return $"…{Cut(b)}… instead of …{Cut(a)}…";
        }
    }
}
