using System.Runtime.InteropServices;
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

    /// <param name="lines">The names of the lines, and what no line belonged to. Null takes those that the graph was opened with (<see cref="GraphSnapshot.Lines"/>). A node without
    /// a name gets one from its title.</param>
    /// <exception cref="InvalidDataException">The graph has something that the language cannot say. The message names the node.</exception>
    public static EffectFile Print(GraphSnapshot graph, EffectLines? lines = null) => Print(graph, lines, out _);

    /// <param name="read">The graph as the text gives it back, with the names of its lines.</param>
    public static EffectFile Print(GraphSnapshot graph, EffectLines? known, out GraphSnapshot read)
    {
        ArgumentNullException.ThrowIfNull(graph);
        known ??= graph.Lines;
        var loose = known?.Loose;
        graph = ExpressionNodes.DropInvalidMarks(EffectForm.Of(graph));
        var root = new Scope(graph, null, known?.Names ?? new Dictionary<Guid, string>(), 0);
        var lines = new Dictionary<Guid, string>();
        for (var turn = 0; ; turn++)
        {
            EffectFile Write(bool marks)
            {
                lines.Clear();
                root.Collect(lines);
                var file = new EffectFile { AssetId = graph.AssetId, Settings = Changed(graph) };
                // A module is the graph inside a card, so it can be a text itself.
                if (HoldsPictureText(graph)) file.Settings[CodeText.PictureKey] = true;
                if (root.IsCode)
                {
                    file.Settings[CodeText.ViewKey] = CodeText.View;
                    file.Module = [];
                }
                root.Write(file, EffectFile.Main, lines, marks);
                return file;
            }
            // A closed line may well be readable by now, as somebody changed the lines around it. Whether everything else is said right shows with a mark in its place.
            var marked = Write(true);
            var again = EffectReader.ReadAgain(EffectFile.Read(marked.Write()));
            // What the shorter form of a line does not say is said in full, and then it is read once more.
            if (root.Check(again.Graph, again.Names, EffectFile.Main)) continue;
            if (!SameSettings(again.Graph, graph) || again.Graph.AssetId != graph.AssetId)
                throw new InvalidDataException("The settings of the effect cannot be written in the effect language.");
            var file = root.HasClosed ? Write(false) : marked;
            if (root.Renamed && turn < 8) continue;
            if (loose is not null) Add(file, loose);
            read = again.Graph;
            return file;
        }
    }

    /// <summary>The expressions of one graph as it is now. What they have in common, its names and wires, is worked out once for all of them.</summary>
    internal sealed class Expressions
    {
        private readonly Scope _scope;

        /// <summary>How often a graph was prepared, which takes as long as the graph is large. A test holds that the number of formulas does not count.</summary>
        internal static int Prepared { get; private set; }

        /// <summary>How often a line of a formula was read. Its text is the same until the formula itself changes, so each is read once.</summary>
        internal static int Parsed { get; private set; }

        private readonly Dictionary<string, EffectLine> _lines = new(StringComparer.Ordinal);
        private readonly IReadOnlyDictionary<string, EffectLine>? _linesBefore;

        /// <param name="before">The same graph before an edit: the lines that it read are not read again.</param>
        public Expressions(GraphSnapshot graph, GraphNodeKind? ownerKind, IReadOnlyDictionary<Guid, string>? known, Expressions? before = null)
        {
            Prepared++;
            _linesBefore = before?._lines;
            graph = ExpressionNodes.DropInvalidMarks(EffectForm.Of(graph));
            _scope = new(graph, ownerKind, known ?? graph.Lines?.Names ?? new Dictionary<Guid, string>(), ownerKind is null ? 0 : 1);
            var names = new Dictionary<Guid, string>();
            _scope.Collect(names);
            _scope.PrepareExpressions(names);
        }

        public (IReadOnlyDictionary<string, EffectLine> Lines, WireOperand Result)? Lines(Guid ownerId, string? portId) => _scope.ExpressionLines(ownerId, portId, Parse);

        private EffectLine Parse(string text)
        {
            if (_lines.TryGetValue(text, out var line)) return line;
            if (_linesBefore?.TryGetValue(text, out line) != true)
            {
                Parsed++;
                line = LineParser.Parse(text);
            }
            return _lines[text] = line!;
        }

        /// <summary>As <see cref="ExpressionNodes.ToText"/>.</summary>
        public string? Text(Guid ownerId, string? portId) => Lines(ownerId, portId) is var (lines, result) ? EffectExpression.Write(result, wire => lines.GetValueOrDefault(wire.Name)) : null;
    }

    /// <summary>One node of a graph that <see cref="CodeText.Write"/> puts into words. <see cref="Reason"/> is why it cannot.</summary>
    internal sealed record CodeLine(GraphNodeSnapshot Node, string Name, EffectLine? Line, string? Reason) { public string Raw { get; init; } = ""; }

    /// <summary>A module of a picture with a text in it: its file has no card around it that says where it stands.</summary>
    private static bool HoldsPictureText(GraphSnapshot graph) => graph.Code is not null && PictureTypes.IsPicture(graph.Nodes) ||
        graph.Nodes.Any(node => node.Kind == GraphNodeKind.GraphGroup && node.ChildGraph is { } child && HoldsPictureText(child));

    internal static IReadOnlyList<CodeLine> CodeLines(GraphSnapshot graph, bool picture, out IReadOnlyList<string> comments)
    {
        graph = ExpressionNodes.DropInvalidMarks(EffectForm.Of(graph with { Code = null }));
        comments = [.. graph.Nodes.Where(node => node.Kind == GraphNodeKind.Comment).Select(node => string.Join('\n', new[] { node.Name == GraphNodeDefinition.Find(node.Kind)!.Name ? "" : node.Name, LineNames.Parameter(node, "text") ?? "" }
            .Where(text => !string.IsNullOrWhiteSpace(text)))).Where(text => text.Length > 0)];
        // A name that can stand in a text stays as it is, so the pins of the card keep theirs.
        var known = graph.Nodes.Where(node => node.Kind != GraphNodeKind.Comment && node.Name != GraphNodeDefinition.Find(node.Kind)?.Name && (Words.IsPlain(node.Name) && !Words.IsKept(node.Name) || LineNames.Own(node) is not null || node.ExpressionOwner is not null))
            .ToDictionary(node => node.Id, node => node.ExpressionOwner is not null ? node.Name : (LineNames.Own(node) ?? node.Name).Replace('#', ' '));
        var scope = new Scope(graph, picture ? CodePictures.Owner : GraphNodeKind.GraphGroup, known, 1);
        var names = new Dictionary<Guid, string>();
        scope.Collect(names);
        return scope.CodeLines(names);
    }

    /// <summary>The inputs and outputs of the graph of a text, each as a line that says it. What goes to an output is not in it.</summary>
    internal static IReadOnlyList<(string Name, string Text)> PinLines(GraphSnapshot graph)
    {
        var scope = new Scope(new([.. graph.Nodes.Where(node => GroupBoundarySchema.IsInput(node.Kind) || GroupBoundarySchema.IsOutput(node.Kind))], []) { Code = "" }, GraphNodeKind.GraphGroup, new Dictionary<Guid, string>(), 1);
        var names = new Dictionary<Guid, string>();
        scope.Collect(names);
        return scope.PinLines(names);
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
        foreach (var name in new[] { "Nodes", "Connections", "AssetId", "Code" }) json.Remove(name);
        return json;
    }

    private static readonly GraphSnapshot Nothing = new([], []);
    /// <summary>True for a graph that has nothing but nodes and wires, as nearly all have.</summary>
    private static bool HasNoSettings(GraphSnapshot graph) => graph with { Nodes = Nothing.Nodes, Connections = Nothing.Connections, AssetId = null, Lines = null, Code = null } == Nothing;
    private static bool SameSettings(GraphSnapshot a, GraphSnapshot b) => HasNoSettings(a) && HasNoSettings(b) || JsonNode.DeepEquals(Settings(a), Settings(b));

    private static JsonObject Changed(GraphSnapshot graph) => HasNoSettings(graph) ? [] : new(Settings(graph).Where(pair => !JsonNode.DeepEquals(pair.Value, NoSettings[pair.Key]))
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
        public GraphConnectionSnapshot? Trigger { get; set; }
        public List<GraphConnectionSnapshot> Wires { get; } = [];
    }

    private sealed class Scope
    {
        private readonly GraphSnapshot _graph;
        private readonly GraphNodeKind? _owner;
        private readonly string? _renderer;
        private readonly List<Card> _cards = [];
        private readonly Dictionary<Guid, Card> _byId = [];
        /// <summary>The cards that are no lines (<see cref="NamedValues"/>), and the wires between the lines.</summary>
        private readonly List<GraphNodeSnapshot> _uses = [];
        private readonly Dictionary<Guid, NamedValues.Card> _declared;
        private readonly IReadOnlyList<GraphConnectionSnapshot> _wires;
        private bool _renamed;
        /// <summary>The graph is written as the text of its Code node (#612), as long as its nodes are what that says.</summary>
        public bool IsCode { get; private set; }

        public bool HasClosed => _cards.Any(card => card.Closed || card.Child?.HasClosed == true);
        /// <summary>The text of a closed line gives it, or another one, a name that the last text did not count on.</summary>
        public bool Renamed => _renamed || _cards.Any(card => card.Child?.Renamed == true);

        public Scope(GraphSnapshot graph, GraphNodeKind? owner, IReadOnlyDictionary<Guid, string> names, int depth)
        {
            if (depth > EffectReader.MaximumDepth) throw new InvalidDataException($"Graphs stand at most {EffectReader.MaximumDepth} deep in each other.");
            (_graph, _owner) = (graph, owner);
            _renderer = owner is { } inside ? EffectForm.RendererOf(GraphNodeDefinition.Find(inside)) : null;
            _declared = NamedValues.Of(graph);
            _wires = NamedValues.Wires(graph, _declared);
            foreach (var (node, index) in graph.Nodes.Select((node, index) => (node, index)))
            {
                if (node.Kind == GraphNodeKind.Comment) continue;
                if (_declared.ContainsKey(node.Id))
                {
                    _uses.Add(node);
                    continue;
                }
                var card = new Card(node, index) { Child = node.ChildGraph is { } child ? new(child, EffectReader.IsClosed(node.Kind) ? Was(node) : node.Kind, names, depth + 1) : null };
                if (!_byId.TryAdd(node.Id, card)) throw new InvalidDataException($"The id of '{node.Name}' belongs to two nodes.");
                _cards.Add(card);
            }
            IsCode = graph.Code is not null && (owner is null || owner == GraphNodeKind.GraphGroup);
            // The nodes of a text have the names of its lines.
            var lines = IsCode ? _cards.Select(card => card.Node.Name).ToArray() : LineNames.Of(_cards.Select(card => (card.Node, card.Closed)).ToArray(), _wires, names, depth == 0);
            for (var index = 0; index < _cards.Count; index++) _cards[index].Name = lines[index];
        }

        private static GraphNodeKind? Was(GraphNodeSnapshot node) =>
            node.Parameters?.FirstOrDefault(item => item.Id == EffectReader.ClosedText)?.Value is { ValueKind: JsonValueKind.String } text ? EffectReader.KindIn(text.GetString()!) : null;

        // ---- Names

        private static string? Parameter(Card card, string id) => LineNames.Parameter(card.Node, id);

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

        private void PrepareWires(Dictionary<Guid, string> names)
        {
            foreach (var card in _cards)
            {
                card.Pins = NodePins.Of(card.Definition is null ? null : NodePins.Effective(card.Node), card.Node.ChildGraph, names.GetValueOrDefault);
                card.Trigger = null;
                card.Wires.Clear();
            }
            foreach (var wire in _wires)
            {
                if (!_byId.TryGetValue(wire.TargetNodeId, out var target) || !_byId.ContainsKey(wire.SourceNodeId))
                    throw new InvalidDataException("A wire ends at a node that is not in its graph.");
                if (target.Trigger is null && Starts(wire, target)) target.Trigger = wire;
                else if (!target.Closed) target.Wires.Add(wire);
            }
        }

        private ILookup<ExpressionOwner, Card> _hidden = null!;
        private ILookup<Guid, GraphConnectionSnapshot> _incoming = null!;
        private Dictionary<Guid, string> _said = null!;

        public void PrepareExpressions(Dictionary<Guid, string> names)
        {
            PrepareWires(names);
            _hidden = _cards.Where(card => card.Node.ExpressionOwner is not null).ToLookup(card => card.Node.ExpressionOwner!);
            _incoming = _wires.ToLookup(wire => wire.TargetNodeId);
            _said = names;
            // Nobody sees the names of the hidden nodes. Numbered in their own formula, they stay when another one changes, and so does the text of their lines.
            var seen = _wires.Where(wire => _byId[wire.SourceNodeId].Node.ExpressionOwner is { } mark && _byId[wire.TargetNodeId].Node.ExpressionOwner != mark && (wire.TargetNodeId != mark.NodeId || wire.TargetPortId != mark.PortId))
                .Select(wire => wire.SourceNodeId).Concat(_cards.Select(card => card.Node.ReadsParameter?.NodeId).OfType<Guid>()).ToHashSet();
            foreach (var formula in _hidden)
                foreach (var (card, index) in formula.Select((card, index) => (card, index)))
                    if (!seen.Contains(card.Node.Id)) card.Name = "\0" + index; // no line can have this name
        }

        /// <summary>After <see cref="PrepareExpressions"/>, for as many expressions as there are.</summary>
        public (IReadOnlyDictionary<string, EffectLine> Lines, WireOperand Result)? ExpressionLines(Guid ownerId, string? portId, Func<string, EffectLine> parse)
        {
            var rootWire = _incoming[ownerId].FirstOrDefault(wire => wire.TargetPortId == portId);
            if (rootWire is null || !_byId.TryGetValue(rootWire.SourceNodeId, out var rootSource) || !_byId.TryGetValue(ownerId, out var ownerCard))
                return null;
            var lines = new Dictionary<string, EffectLine>(StringComparer.Ordinal);
            var read = new HashSet<Guid>();
            foreach (var card in _hidden[new ExpressionOwner(ownerId, portId)])
            {
                if (card.Closed || card.Trigger is not null)
                    throw new InvalidOperationException($"'{_said[card.Node.Id]}' cannot be written inside an expression.");
                var data = new EffectGraphText();
                var (lineText, _) = Line(card, data, read, false);
                if (data.Data.TryGetPropertyValue(card.Name, out var nodeData) && nodeData is JsonObject obj &&
                    obj.Any(pair => pair.Key != "held"))
                    throw new InvalidOperationException($"'{_said[card.Node.Id]}' has data that cannot be written inside an expression.");
                lines[card.Name] = parse(lineText);
            }
            var sourceAny = ownerCard.Pins.Definition is null;
            var bare = (rootSource.Pins.First(false, out var first) || sourceAny && rootSource.Pins.First(true, out first)) && first == rootWire.SourcePortId;
            var pin = bare ? null : (rootWire.SourcePortId is not { } port ? "``" : rootSource.Closed && Words.IsPath(port) ? port : rootSource.Pins.OutputText(port));
            return (lines, new WireOperand(rootSource.Name, pin, 1));
        }

        public IReadOnlyList<(string Name, string Text)> PinLines(Dictionary<Guid, string> names)
        {
            PrepareWires(names);
            return [.. _cards.Select(card => (card.Name, GroupBoundarySchema.IsInput(card.Node.Kind) ? Line(card, new EffectGraphText(), [], false).Text : $"output {Words.Name(card.Name)} = 0"))];
        }

        public IReadOnlyList<CodeLine> CodeLines(Dictionary<Guid, string> names)
        {
            PrepareWires(names);
            var read = new HashSet<Guid>();
            var lines = new List<CodeLine>(_cards.Count);
            foreach (var card in _cards)
            {
                CodeLine Refused(string reason) => new(card.Node, card.Name, null, reason);
                if (card.Closed) lines.Add(Refused("This line could not be read."));
                else if (card.Definition is null) lines.Add(Refused("The definition of this node is missing."));
                else if (card.Node.ReadsParameter is null && card.Node.Kind != NamedValues.Declaration && !GroupBoundarySchema.IsInput(card.Node.Kind) && !GroupBoundarySchema.IsOutput(card.Node.Kind) &&
                    CodeText.Refusal(card.Definition) is { } refusal) lines.Add(Refused(refusal));
                else
                {
                    var data = new EffectGraphText();
                    var text = Line(card, data, read, false).Text;
                    var line = LineParser.Parse(text);
                    // What stood under a wire does nothing.
                    if ((data.Data[card.Name] as JsonObject)?.Any(pair => pair.Key != "held") == true) lines.Add(Refused("This node has a value that no text can say, such as a curve or a table."));
                    else if (GroupBoundarySchema.IsInput(card.Node.Kind) && line.Form != LineForm.Input) lines.Add(Refused("This input has more to it than 'name : input Type = value' can say."));
                    else if (GroupBoundarySchema.IsOutput(card.Node.Kind) && line.Form != LineForm.Output) lines.Add(Refused("An output of a Code node needs a value."));
                    else lines.Add(new(card.Node, card.Name, line, null) { Raw = text });
                }
            }
            return lines;
        }

        /// <param name="cardId">The card of the graph; null for the outermost one.</param>
        public void Write(EffectFile file, string path, Dictionary<Guid, string> names, bool marks, Guid? cardId = null)
        {
            _renamed = false;
            if (IsCode)
            {
                var said = new EffectGraphText { Code = [.. CodeText.Lines(_graph.Code!)], Settings = path == EffectFile.Main ? [] : Changed(_graph) };
                if (path != EffectFile.Main) said.Settings[CodeText.ViewKey] = CodeText.View;
                if (CodeText.Kept(_graph) is { Count: > 0 } pins) (path == EffectFile.Main ? file.Settings : said.Settings)[CodeText.PinsKey] = new JsonArray([.. pins.Select(pin => (JsonNode)pin)]);
                foreach (var node in _graph.Nodes.Where(node => node.Id != CodeText.Id(cardId ?? Guid.Empty, node.Name))) said.Ids[node.Name] = node.Id;
                file.Graphs.Add(path, said);
                return;
            }
            var text = new EffectGraphText { Settings = path == EffectFile.Main ? [] : Changed(_graph) };
            file.Graphs.Add(path, text);
            PrepareWires(names);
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
                if (IsNamed(card) && Parameter(card, NamedValues.Name) is var given && given != card.Name) place[NamedValues.Name] = given;
                if (card.Node.ConstantKind is { } constant) place[ParameterReads.ConstantKey] = constant.Value;
                if (card.Node.ExpressionOwner is { } exprOwner && _byId.TryGetValue(exprOwner.NodeId, out var ownerCard) && !ownerCard.Closed)
                    place[EffectReader.ExpressionKey] = new JsonObject
                    {
                        ["node"] = ownerCard.Name,
                        ["pin"] = exprOwner.PortId is { } portId ? ownerCard.Pins.InputText(portId) : ""
                    };
                text.Layout[card.Name] = place;
                var key = EffectFile.Path(path, card.Name);
                if (card.Node.Id != EffectReader.DerivedId(file.AssetId, key)) text.Ids[card.Name] = card.Node.Id;
                if (EffectForm.LinkOf(card.Node) is { } link) text.Links[card.Name] = Guid.Parse(link);
            }
            var leads = _graph.Connections.ToLookup(wire => wire.SourceNodeId);
            foreach (var use in _uses)
            {
                var (line, port, owner) = _declared[use.Id];
                var card = _byId[line];
                var place = (JsonObject)text.Layout[card.Name]!;
                var own = new JsonObject { ["x"] = use.X, ["y"] = use.Y };
                if (use.Name != GraphNodeDefinition.Find(use.Kind)!.Name) own["title"] = use.Name;
                var to = leads[use.Id].Select(wire => (JsonNode?)NamedValues.Pin(_byId[wire.TargetNodeId].Name, _byId[wire.TargetNodeId].Pins, wire.TargetPortId)).ToArray();
                if (use.Kind == NamedValues.Declaration)
                {
                    // It stands before the cards that read it.
                    if (LineNames.Parameter(use, NamedValues.Name) is var name && name != card.Name) own[NamedValues.Name] = name;
                    if (!card.Pins.First(false, out var first) || first != port) own[NamedValues.From] = port is null ? "``" : card.Pins.OutputText(port);
                    if (to.Length > 0) own[NamedValues.To] = new JsonArray(to);
                    place[NamedValues.Hidden] = own;
                    continue;
                }
                own[NamedValues.To] = new JsonArray(to);
                if (owner != line) place = (JsonObject)place[NamedValues.Hidden]!;
                if (place[NamedValues.Uses] is not JsonArray all) place[NamedValues.Uses] = all = [];
                all.Add(own);
            }
            // An exposed value names the line that has it. The id of a node that is gone stays.
            foreach (var target in EffectReader.Targets(text.Settings))
                if (target["NodeId"] is JsonValue saved && saved.TryGetValue(out string? words) && Guid.TryParse(words, out var id) && _byId.TryGetValue(id, out var card))
                {
                    target.Remove("NodeId");
                    target.Insert(0, EffectReader.TargetLine, card.Name);
                }
            foreach (var node in _graph.Nodes.Where(node => node.Kind == GraphNodeKind.Comment)) text.Comments.Add(Comment(node));
            foreach (var card in _cards) card.Child?.Write(file, EffectFile.Path(path, card.Name), names, marks, card.Node.Id);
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
            if (card.Node.ReadsParameter is { } reads && _byId.TryGetValue(reads.NodeId, out var other))
            {
                read.Add(reads.NodeId);
                return ($"{Words.Name(card.Name)} = {Words.Name(other.Name)}.{other.Pins.ReadText(reads.ParameterId)}", null);
            }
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
            var call = LineNames.Call(card.Node.Kind);
            var positional = 0;
            if (card.Definition?.InputPorts is not null)
                while (positional < arguments.Count && arguments[positional].Port == card.Pins.Positional(positional)) positional++;
            var words = arguments.Select((item, index) => item.Name is null || index < positional ? item.Text : $"{item.Name}: {item.Text}");
            if (call == EffectCalls.Unknown) words = words.Prepend(Words.Text(card.Node.Kind.Value));
            var whole = $"{call}({string.Join(", ", words)})";
            return ($"{name} = {whole}", card.Name == EffectCalls.Implied(call) && card.Child is null ? whole : null);
        }

        /// <summary>The line only gives a value its name.</summary>
        private static bool IsNamed(Card card) => !card.Full && card.Node.Kind == NamedValues.Declaration && card.Trigger is null && card.Wires is [{ TargetPortId: NamedValues.In }] &&
            card.Node.Parameters is [{ Id: NamedValues.Name, Type: "string", Value.ValueKind: JsonValueKind.String } name] && Constant(name.Value) is not null && !string.IsNullOrWhiteSpace(name.Value.GetString());

        /// <summary>The forms that are shorter than a call; null when the node has more to say.</summary>
        private string? Short(Card card, string name, List<Argument> arguments)
        {
            var (node, kind) = (card.Node, card.Node.Kind);
            if (IsNamed(card)) return $"{name} = {arguments.Single(item => item.IsWire).Text}";
            var only = arguments.Count == 0 ? "" : " = " + arguments[0].Text;
            var isFirst = arguments.Count == 0 || arguments.Count == 1 && !arguments[0].IsWire && arguments[0].Port == card.Definition?.Parameters.FirstOrDefault()?.Id;
            if (kind == GraphNodeKind.InputSignal)
            {
                if (Parameter(card, "name") != card.Name || node.Parameters![0].Id != "name" || arguments.Count > 2 || arguments.Any(item => item.IsWire)) return null;
                if (arguments.Count == 1) return $"signal {name}";
                return arguments[1].Port == "valueType" && arguments[1].Text.StartsWith('.') && !arguments[1].Text.StartsWith(".#", StringComparison.Ordinal) ? $"signal {name} : {arguments[1].Text[1..]}" : null;
            }
            // An output says a value; a Signal that leaves a group needs the call.
            if (arguments.Count == 1 && arguments[0] is { IsWire: true, Port: null } && node.PortCategory != GraphPortCategory.Signal && EffectReader.OutputDefinition(node.PortType)?.Kind == kind) return $"output {name}{only}";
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
                    if (EffectReader.InfixDefinition(sign, _owner).Kind == kind)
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
                // What the place of the line says already, and what stands in a table of its own.
                if (_renderer is not null && EffectCalls.IsRenderer(card.Definition, parameter.Id) && parameter is { Type: "string", Value.ValueKind: JsonValueKind.String } && parameter.Value.GetString() == _renderer ||
                    parameter.Id == EffectForm.Link && EffectForm.LinkOf(card.Node) is not null) continue;
                var name = card.Pins.ValueText(parameter.Id);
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
                    if (literal is null)
                    {
                        var components = JsonSerializer.SerializeToNode(item.Components, Strict)!;
                        foreach (var component in components.AsArray()) DropKeyIds(component);
                        values[name] = new JsonObject { ["components"] = components };
                    }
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
            var node = card.Node with { ChildGraph = null, Parameters = null, ExpressionOwner = null, ReadsParameter = null, ConstantKind = null, GroupOverrides = Overrides(card) is null ? card.Node.GroupOverrides : null };
            // Most nodes have nothing more than what their definition says.
            if (card.Definition is { } own && node with { IsPolymorphic = false } == new GraphNodeSnapshot(node.Id, node.Kind, node.Name, node.X, node.Y, own.PortType, own.PortCategory) &&
                (!node.IsPolymorphic || GraphPolymorphism.TryFamily(node.Kind, out _))) return;
            var json = (JsonObject)JsonSerializer.SerializeToNode(node, Strict)!;
            foreach (var name in new[] { "Id", "Kind", "Name", "X", "Y", "KindDomain" }) json.Remove(name);
            var definition = GraphNodeDefinition.Find(node.Kind);
            if (node.PortType == definition?.PortType) json.Remove("PortType");
            if (node.PortCategory == definition?.PortCategory) json.Remove("PortCategory");
            if (!node.IsPolymorphic || GraphPolymorphism.TryFamily(node.Kind, out _)) json.Remove("IsPolymorphic");
            DropKeyIds(json);
            foreach (var item in json["GroupOverrides"] as JsonArray ?? [])
                foreach (var component in item?["Components"] as JsonArray ?? []) DropKeyIds(component);
            foreach (var (name, value) in json) data[name] = value?.DeepClone();
        }

        private static void DropKeyIds(JsonNode? curved)
        {
            foreach (var key in curved?["Curve"]?["Keys"] as JsonArray ?? []) (key as JsonObject)?.Remove("Id");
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
            return Words.TypeWord(parameter.Type) is var word && Words.Types.Contains(word) && EffectReader.TypeOf(constant.Value, parameter.Type) is not null ? Words.Typed(word, constant.Text) : null;
        }

        private static JsonObject Comment(GraphNodeSnapshot node)
        {
            var definition = GraphNodeDefinition.Find(GraphNodeKind.Comment)!;
            var comment = new JsonObject();
            if (node.Name != definition.Name) comment["title"] = node.Name;
            (comment["x"], comment["y"]) = (node.X, node.Y);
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
            var changed = false;
            if (IsCode)
            {
                if (path != EffectFile.Main && !SameSettings(read, _graph)) throw new InvalidDataException($"The settings of the graph '{path}' cannot be written in the effect language.");
                // A line that is closed here can be readable by now, when the node that it calls came since: the text is right then.
                if (SaysTheSame(read) || read.Nodes.Count(node => EffectReader.IsClosed(node.Kind)) != _graph.Nodes.Count(node => EffectReader.IsClosed(node.Kind))) return false;
                // Something changed the nodes and not the text. The nodes are what plays, so they are saved, as an ordinary group.
                IsCode = false;
                return true;
            }
            if (read.Nodes.Count != _graph.Nodes.Count) throw new InvalidDataException($"The graph '{path}' cannot be written in the effect language: it has {_graph.Nodes.Count} nodes and gives {read.Nodes.Count}.");
            if (_uses.Count > 0)
            {
                // The ids of cards that are no lines are not saved: they follow from their places.
                var ids = _uses.Select((use, index) => (Read: read.Nodes[_cards.Count + index].Id, use.Id)).ToDictionary(item => item.Read, item => item.Id);
                read = read with
                {
                    Nodes = [.. read.Nodes.Select(node => ids.TryGetValue(node.Id, out var own) ? node with { Id = own } : node)],
                    Connections = [.. read.Connections.Select(wire => wire with { SourceNodeId = ids.GetValueOrDefault(wire.SourceNodeId, wire.SourceNodeId), TargetNodeId = ids.GetValueOrDefault(wire.TargetNodeId, wire.TargetNodeId) })]
                };
            }
            var made = read.Nodes.Where(node => node.Kind != GraphNodeKind.Comment).ToArray();
            for (var index = 0; index < _cards.Count; index++)
            {
                var (card, node) = (_cards[index], made[index]);
                if (names.GetValueOrDefault(node.Id) is { } name && name != card.Name)
                    throw Lost(card.Node, $"its line is called '{name}' when it is read, and not '{card.Name}'");
                if (card.Closed ? EffectReader.IsClosed(node.Kind) && Bare(node) == Bare(card.Node) : Same(node, card.Node)) continue;
                changed = true;
                if (!card.Closed && !card.Full) card.Full = true;
                else throw Lost(card.Node, $"it is read as {Difference(card.Node, node)}");
            }
            if (changed) return true;
            for (var index = 0; index < read.Nodes.Count; index++)
                if (!EffectReader.IsClosed(_graph.Nodes[index].Kind) && !Same(read.Nodes[index], _graph.Nodes[index])) throw Lost(_graph.Nodes[index], $"it is read as {Difference(_graph.Nodes[index], read.Nodes[index])}");
            if (path != EffectFile.Main && !SameSettings(read, _graph)) throw new InvalidDataException($"The settings of the graph '{path}' cannot be written in the effect language.");
            if (!read.Connections.SequenceEqual(_graph.Connections))
            {
                var all = read.Connections.ToHashSet();
                throw new InvalidDataException($"A wire in the graph '{path}' cannot be written in the effect language: " +
                    (_graph.Connections.FirstOrDefault(wire => !all.Contains(wire)) is { } missing
                        ? $"from '{_graph.Nodes.First(node => node.Id == missing.SourceNodeId).Name}' ({missing.SourcePortId}) to '{_byId[missing.TargetNodeId].Node.Name}' ({missing.TargetPortId})." : "their order."));
            }
            var again = false;
            for (var index = 0; index < _cards.Count; index++)
                if (_cards[index].Child is { } child) again |= child.Check(made[index].ChildGraph!, names, EffectFile.Path(path, _cards[index].Name));
            return again;
        }

        /// <summary>The graph that a text gives has these nodes and wires. Where they stand does not count, as nobody sees it.</summary>
        private bool SaysTheSame(GraphSnapshot read)
        {
            var nodes = read.Nodes.ToDictionary(node => node.Id);
            return nodes.Count == _graph.Nodes.Count && _graph.Nodes.All(node => nodes.TryGetValue(node.Id, out var other) && Same(node with { X = 0, Y = 0 }, other with { X = 0, Y = 0 })) &&
                read.Connections.ToHashSet().SetEquals(_graph.Connections);
        }

        /// <summary>A closed line without its text, which a mark took the place of.</summary>
        private static string Bare(GraphNodeSnapshot node) => Text(node with { Kind = new(EffectReader.ClosedPrefix), PortType = "", Parameters = null, PortCategory = default });
        /// <summary>The ids of comments and of the keys of curves are not saved: they follow from their places.</summary>
        private static string Text(GraphNodeSnapshot node) => JsonSerializer.Serialize(EffectForm.WithKeys(node, _ => Guid.Empty) with
        {
            Id = node.Kind == GraphNodeKind.Comment ? Guid.Empty : node.Id, ChildGraph = node.ChildGraph is null ? null : new([], [])
        }, Strict);

        /// <summary>Whether two nodes have the same text. Nearly all are the same member by member, which is seen without writing them.</summary>
        private static bool Same(GraphNodeSnapshot a, GraphNodeSnapshot b)
        {
            if (a.Parameters is { } left && b.Parameters is { } right && left.Count == right.Count && a.ChildGraph is null == b.ChildGraph is null &&
                a with { Parameters = null, ChildGraph = null } == b with { Parameters = null, ChildGraph = null })
            {
                var index = 0;
                while (index < left.Count && left[index].Id == right[index].Id && left[index].Type == right[index].Type && JsonMarshal.GetRawUtf8Value(left[index].Value).SequenceEqual(JsonMarshal.GetRawUtf8Value(right[index].Value))) index++;
                if (index == left.Count) return true;
            }
            return Text(a) == Text(b);
        }

        private static string Difference(GraphNodeSnapshot node, GraphNodeSnapshot read)
        {
            var (a, b) = (Text(node), Text(read));
            var at = a.Zip(b).TakeWhile(pair => pair.First == pair.Second).Count();
            string Cut(string text) => text[Math.Max(0, at - 40)..Math.Min(text.Length, at + 60)];
            return $"…{Cut(b)}… instead of …{Cut(a)}…";
        }
    }
}
