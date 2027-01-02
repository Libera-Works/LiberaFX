using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using System.Text.Json.Nodes;
using System.Text.Json.Serialization;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Gpu;

namespace LiberaFx.Converter.Language;

public enum EffectProblemKind
{
    /// <summary>The line cannot be read. It is kept as it is, as a closed card, and stops the export.</summary>
    Closed,
    /// <summary>The line is a node, but something about it is wrong, like the type of a wire. It is saved as it is.</summary>
    Wrong,
    /// <summary>Something that nobody uses.</summary>
    Note
}

/// <summary>What is wrong and where: the graph, the line and the column, all from 1. Line 0 is the graph as a whole.</summary>
public sealed record EffectProblem(string Graph, int Line, int Column, string Message, EffectProblemKind Kind)
{
    public override string ToString() => Line == 0 ? $"{Graph}: {Message}" : $"{Graph}, line {Line}, column {Column}: {Message}";
}

/// <summary>What was read. <see cref="Names"/> has the name of the line of each node, which the graph itself does not know: with them the printer gives
/// the same names again. <see cref="Loose"/> has what no line belongs to, also for the printer; null when there is nothing.</summary>
public sealed record EffectRead(GraphSnapshot Graph, IReadOnlyDictionary<Guid, string> Names, IReadOnlyList<EffectProblem> Problems, EffectFile? Loose)
{
    /// <summary>Why this is no graph that the editor can open, or null.</summary>
    internal Exception? Invalid { get; init; }
    /// <summary>The line that each graph stands in.</summary>
    internal IReadOnlyDictionary<string, (string Graph, int Line)> Owners { get; init; } = new Dictionary<string, (string, int)>();
    public bool HasClosedLines => Problems.Any(problem => problem.Kind == EffectProblemKind.Closed);
}

/// <summary>
/// #395 stage 2: the effect language into today's graph. A line that cannot be read never stops the others: it becomes a closed card (a node of an unknown
/// kind, #117) that has its text, and gives it back unchanged when the graph is printed. Damaged JSON around the code is refused (<see cref="EffectFile.Read"/>).
/// </summary>
public static partial class EffectReader
{
    /// <summary>The kind of a closed line. Unknown nodes of one kind share their pins, so each text has a kind of its own.</summary>
    public const string ClosedPrefix = "UnreadLine:";
    internal const string ClosedText = "text", ClosedData = "data", ClosedReason = "reason";
    /// <summary>The kind of the node, when it is one of a node pack that cannot be used: the pack is what is wrong then, and not the line.</summary>
    internal const string ClosedPack = "pack";
    /// <summary>For a closed line in an 'on' that no Signal reaches, and for a closed 'on': how many lines stand in it.</summary>
    internal const string ClosedInside = "inside", ClosedLines = "lines";
    private const string Unread = "unread";
    // As GraphValidator has it.
    internal const int MaximumDepth = 12;
    internal static readonly JsonSerializerOptions Options = new() { Converters = { new JsonStringEnumConverter() }, DefaultIgnoreCondition = JsonIgnoreCondition.WhenWritingNull };

    public static bool IsClosed(GraphNodeKind kind) => kind.Value.StartsWith(ClosedPrefix, StringComparison.Ordinal);

    public static EffectRead Read(EffectFile file) => Read(file, []);

    /// <summary>The text of a Code node (<see cref="CodeText.Read"/>).</summary>
    /// <param name="pins">What the settings of the graph say of pins that no line has any more (<see cref="CodeText.PinsKey"/>).</param>
    /// <param name="picture">The text stands in the graph of a picture.</param>
    internal static CodeRead ReadCode(string text, Guid card, IReadOnlyDictionary<string, Guid> ids, NodePlace? place, bool picture, IReadOnlyList<string>? pins = null, ContentText? content = null)
    {
        var file = new EffectFile();
        if (picture) file.Settings[CodeText.PictureKey] = true;
        if (pins is not null) file.Settings[CodeText.PinsKey] = new JsonArray([.. pins.Select(pin => (JsonNode)pin)]);
        file.Graphs.Add(EffectFile.Main, new() { Code = [.. CodeText.Lines(text)], Ids = new(ids, StringComparer.Ordinal) });
        return new Reading(file, new Dictionary<(string, int), (int, string)>(), false) { Content = content }.RunCode(card, place);
    }

    /// <summary>As <see cref="Read(EffectFile)"/>, for the printer: it compares every node and wire with those that it wrote, so nothing else about them has to be asked.</summary>
    internal static EffectRead ReadAgain(EffectFile file) => Read(file, [], false);

    private static EffectRead Read(EffectFile file, Dictionary<(string Graph, int Line), (int Column, string Message)> close, bool validate = true)
    {
        ArgumentNullException.ThrowIfNull(file);
        if (!file.Graphs.ContainsKey(EffectFile.Main)) throw new InvalidDataException($"The effect has no graph '{EffectFile.Main}'.");
        return new Reading(file, close, validate).Run();
    }

    /// <summary>As <see cref="Read(EffectFile)"/>, for a document that has to open: when a line that is wrong or closed leaves a graph that is none, like a particle
    /// without its Update, the wrong lines and then the cards around the closed ones are closed too. Throws InvalidDataException when that does not help.</summary>
    public static EffectRead ReadToOpen(EffectFile file)
    {
        var close = new Dictionary<(string Graph, int Line), (int Column, string Message)>();
        while (true)
        {
            var read = Read(file, close);
            if (read.Invalid is not { } invalid) return read;
            var before = close.Count;
            foreach (var wrong in read.Problems.Where(problem => problem is { Kind: EffectProblemKind.Wrong, Line: > 0 })) close.TryAdd((wrong.Graph, wrong.Line), (wrong.Column, wrong.Message));
            if (close.Count == before)
                foreach (var inside in read.Problems.Where(problem => problem.Kind == EffectProblemKind.Closed).GroupBy(problem => problem.Graph).OrderByDescending(group => group.Key.Count(sign => sign == '/')))
                    if (read.Owners.TryGetValue(inside.Key, out var owner) && close.TryAdd(owner, (1, $"A line of the graph inside cannot be read ({inside.First()})"))) break;
            if (close.Count > before) continue;
            var first = read.Problems.FirstOrDefault(problem => problem.Kind != EffectProblemKind.Note && !invalid.Message.Contains(problem.Message, StringComparison.Ordinal));
            throw new InvalidDataException(first is null ? invalid.Message : $"{invalid.Message} ({first})", invalid);
        }
    }

    /// <summary>The id of a node that nothing else gives an id (docs/design/effect-ir.md section 1.3).</summary>
    public static Guid DerivedId(Guid? asset, string path) =>
        new(SHA256.HashData(Encoding.UTF8.GetBytes($"LiberaFx.line:{asset ?? Guid.Empty:D}:{path}")).AsSpan(0, 16));

    /// <summary>The name of a line that cannot be read, so that others still find it.</summary>
    internal static string? Guess(string raw)
    {
        var words = raw.Trim();
        foreach (var lead in new[] { "output ", "signal " })
            if (words.StartsWith(lead, StringComparison.Ordinal)) words = words[lead.Length..].TrimStart();
        if (words.StartsWith('`'))
        {
            // A name in backticks can have any sign in it.
            var at = 0;
            try { return LineParser.Quoted(words, ref at, '`') is var name && !string.IsNullOrWhiteSpace(name) ? name : null; }
            catch (LineSyntaxException) { return null; }
        }
        var end = words.IndexOfAny(['=', ':']);
        return end > 0 && words[..end].TrimEnd() is var plain && Words.IsPlain(plain) ? plain : null;
    }

    /// <summary>The node that a closed line was, as far as it still says so: the graph inside it is read by that. Null when it does not.</summary>
    internal static GraphNodeKind? KindIn(string raw)
    {
        var end = raw.IndexOf('(', StringComparison.Ordinal);
        if (end < 0) return null;
        var start = end;
        while (start > 0 && (Words.IsPart(raw[start - 1]) || raw[start - 1] == '.')) start--;
        return EffectCalls.Find(raw[start..end])?.Kind;
    }

    /// <summary>The names of the lines: those that say one come first, then the closed ones without, then the calls that nobody named. Null for 'on' and }.</summary>
    internal static string?[] Names(IReadOnlyList<(string Raw, EffectLine? Line)> lines)
    {
        var names = new string?[lines.Count];
        var taken = new HashSet<string>(StringComparer.Ordinal);
        for (var index = 0; index < lines.Count; index++)
            if (lines[index].Line?.Name is { } name && !string.IsNullOrWhiteSpace(name) && taken.Add(name)) names[index] = name;
        foreach (var closed in new[] { true, false })
            for (var index = 0; index < lines.Count; index++)
            {
                var (raw, line) = lines[index];
                if (names[index] is not null || line?.Form is LineForm.On or LineForm.End || (line is null || line.Name is not null) != closed) continue;
                var name = closed ? Guess(raw) ?? Unread : EffectCalls.Implied(line!.Word);
                var unique = name;
                for (var next = 2; !taken.Add(unique); next++) unique = name + next;
                names[index] = unique;
            }
        return names;
    }

    /// <summary>A graph in which + - * / are the picture operators.</summary>
    internal static bool IsPicture(GraphNodeKind? owner) => owner?.Value is "ProceduralTexture" or "ProceduralMaterial";

    /// <summary>The definition behind an operator, by the base kind of its family.</summary>
    internal static GraphNodeDefinition InfixDefinition(string sign, GraphNodeKind? owner)
    {
        var kind = sign switch { "+" => "Add", "-" => "Subtract", "*" => "Multiply", _ => "Divide" };
        return GraphNodeDefinition.Find(new((IsPicture(owner) ? "Image" : "") + kind))!;
    }

    /// <summary>The kinds behind <c>input</c> and <c>capture</c>: the word for the type is the end of the kind.</summary>
    internal static string InputPrefix(LineForm form, GraphNodeKind? owner) => form == LineForm.Capture ? "SpawnInput"
        : owner is { } kind && (CpuParticleSchema.IsContainer(kind) || CpuParticleSchema.IsStage(kind) || DirectDrawSchema.IsNode(kind) || GpuParticleEditorService.IsGpu(kind))
            ? "CpuParticleInput" : "GroupInput";

    /// <summary>The input of the graph with this word for its type. An enum that is called like one of the types has only its call.</summary>
    internal static GraphNodeDefinition? InputDefinition(string prefix, string type) => InputDefinitions[prefix].GetValueOrDefault(type);
    private static readonly Dictionary<string, Dictionary<string, GraphNodeDefinition>> InputDefinitions = new[] { "SpawnInput", "CpuParticleInput", "GroupInput" }.ToDictionary(prefix => prefix, prefix =>
        GraphNodeDefinition.Core.Select(item => (Word: EffectCalls.TypeWord(item, prefix)!, item)).Where(pair => pair.Word is not null)
            .DistinctBy(pair => pair.Word).ToDictionary(pair => pair.Word, pair => pair.item, StringComparer.Ordinal));

    /// <summary>What stands for a renderer as it is: an id, or nothing.</summary>
    internal static bool IsRendererId(string text) => text.Length == 0 || Guid.TryParse(text, out _);

    internal static GraphNodeDefinition? OutputDefinition(string type) => OutputDefinitions.GetValueOrDefault(type);
    private static readonly Dictionary<string, GraphNodeDefinition> OutputDefinitions = GraphNodeDefinition.Core.Where(item => GroupBoundarySchema.IsOutput(item.Kind))
        .DistinctBy(item => item.PortType).ToDictionary(item => item.PortType, StringComparer.Ordinal);

    /// <summary>The type of a value that names none, or null when the pin does not take it. <paramref name="wanted"/> is the type of the pin, null when it is not known.</summary>
    internal static string? TypeOf(LiteralOperand value, string? wanted) => (value.Kind, wanted) switch
    {
        (LiteralKind.Number, "float" or "int") => wanted,
        (LiteralKind.Number, null) => "float",
        (LiteralKind.Text, "string" or null) => "string",
        (LiteralKind.Bool, "bool" or null) => "bool",
        (LiteralKind.Tuple, "color") when value.Count == 4 => wanted,
        (LiteralKind.Tuple, null) => "vector" + value.Count,
        (LiteralKind.Tuple, _) when wanted == "vector" + value.Count => wanted,
        (LiteralKind.Choice, { } type) when GraphEnumDefinition.TryGetTypeId(type, out _) => type,
        _ => null
    };

    internal static JsonElement Element(string json)
    {
        using var document = JsonDocument.Parse(json, new() { MaxDepth = 128 });
        return document.RootElement.Clone();
    }

    /// <summary>A node that must have a graph of its own (GraphValidator).</summary>
    internal static bool NeedsGraph(GraphNodeKind kind) => kind == GraphNodeKind.GraphGroup || kind == GraphNodeKind.SpawnableGroup ||
        CpuParticleSchema.HasChild(kind) || GraphLayers.IsHidden(kind);

    /// <summary>In the settings of a graph: the name of the line that has an exposed value, in place of the id of its node.</summary>
    internal const string TargetLine = "Line";
    /// <summary>In the layout of a graph: the owner node and input pin of a node belonging to a field expression (#621).</summary>
    internal const string ExpressionKey = "expression";
    internal static IEnumerable<JsonObject> Targets(JsonObject settings) => (settings["ExposedItems"] as JsonArray ?? []).OfType<JsonObject>()
        .SelectMany(item => item["Targets"] as JsonArray ?? []).OfType<JsonObject>().ToArray();

    internal static string List(IEnumerable<string> names)
    {
        var list = names.Distinct().ToArray();
        return list.Length == 0 ? "nothing" : string.Join(", ", list.Take(16)) + (list.Length > 16 ? ", …" : "");
    }

    private static string? Text(JsonNode? node) => node is JsonValue value && value.TryGetValue(out string? words) ? words : null;

    private static string Say(string type) => type switch
    {
        "float" => "a number", "int" => "a whole number", "string" => "a text", "bool" => "true or false", "vector2" => "two numbers", "vector3" => "three numbers",
        "vector4" => "four numbers", "color" => "a colour (four numbers)",
        _ => GraphEnumDefinition.TryGetTypeId(type, out _) ? "a choice (.Name)" : $"a value of the type {type}, which stands in the data (@)"
    };

    private sealed partial class Reading(EffectFile file, IReadOnlyDictionary<(string Graph, int Line), (int Column, string Message)> close, bool validate)
    {
        private readonly Dictionary<Guid, string> _names = [];
        private readonly List<EffectProblem> _problems = [];
        private readonly HashSet<string> _read = new(StringComparer.Ordinal);
        private readonly HashSet<Guid> _ids = [];
        private readonly Dictionary<string, (string Graph, int Line)> _owners = new(StringComparer.Ordinal);
        private readonly Dictionary<string, EffectGraphText> _loose = new(StringComparer.Ordinal);
        /// <summary>The Field graphs directly in the graph that is read now: each looks at its types when it gets that graph.</summary>
        public List<Action<GraphSnapshot>> FieldGraphs { get; } = [];

        public EffectRead Run()
        {
            var root = Build(EffectFile.Main, null, 0, null);
            root = Settings(root, file.Settings, "settings");
            foreach (var (path, text) in file.Graphs)
                if (!_read.Contains(path))
                {
                    _loose[path] = text;
                    _problems.Add(new(path, 0, 0, "No line has this graph. It is kept, but nothing uses it.", EffectProblemKind.Note));
                }
            Exception? invalid = null;
            try
            {
                // A module is the graph inside a group, not a document.
                if (validate && file.Module is null) GraphValidator.ValidateDocument(root);
                else if (validate) GraphValidator.Validate(root);
            }
            catch (Exception error) when (error is InvalidDataException or ArgumentException or KeyNotFoundException)
            {
                invalid = error;
                // What a line did wrong is said there already.
                if (_problems.All(problem => problem.Kind == EffectProblemKind.Note)) _problems.Add(new(EffectFile.Main, 0, 0, error.Message, EffectProblemKind.Wrong));
            }
            EffectFile? loose = null;
            if (_loose.Count > 0 || file.Rest.Count > 0)
            {
                loose = new() { Rest = file.Rest };
                foreach (var (path, text) in _loose) loose.Graphs.Add(path, text);
            }
            return new(root with { AssetId = file.AssetId, Lines = new(_names, loose) }, _names, _problems, loose) { Invalid = invalid, Owners = _owners };
        }

        private static GraphSnapshot Settings(GraphSnapshot graph, JsonObject settings, string where)
        {
            if (settings.Count == 0) return graph;
            var json = (JsonObject)settings.DeepClone();
            json.Remove(CodeText.ViewKey);
            json.Remove(CodeText.PinsKey);
            json.Remove(CodeText.PictureKey);
            foreach (var name in new[] { "Nodes", "Connections", "Code" })
                if (json.ContainsKey(name)) throw new InvalidDataException($"{where} has {name}; those stand in the code.");
            (json["Nodes"], json["Connections"]) = (new JsonArray(), new JsonArray());
            try { return json.Deserialize<GraphSnapshot>(Options)! with { Nodes = graph.Nodes, Connections = graph.Connections, Code = graph.Code }; }
            catch (JsonException error) { throw new InvalidDataException($"{where} cannot be read: {error.Message}", error); }
        }

        private GraphSnapshot Build(string path, GraphNodeKind? owner, int depth, Guid? card)
        {
            _read.Add(path);
            var text = file.Graphs[path];
            if (IsCode(path, owner, text)) return Code(path, text, card, null) is var said && path == EffectFile.Main ? said : Settings(said, Named(path, said, text.Settings), $"graphs/{path}/settings");
            var graph = new GraphReading(this, path, text, owner, depth).Run();
            return path == EffectFile.Main ? graph : Settings(graph, Named(path, graph, text.Settings), $"graphs/{path}/settings");
        }

        /// <summary>The settings of a graph with the ids of the lines that its exposed values name.</summary>
        private JsonObject Named(string path, GraphSnapshot graph, JsonObject settings)
        {
            var named = (JsonObject)settings.DeepClone();
            Dictionary<string, Guid>? lines = null;
            foreach (var target in Targets(named))
            {
                if (!target.TryGetPropertyValue(TargetLine, out var saved)) continue;
                if (saved is not JsonValue value || !value.TryGetValue(out string? line)) throw new InvalidDataException($"graphs/{path}/settings: the {TargetLine} of an exposed value is no text.");
                lines ??= graph.Nodes.Where(node => _names.ContainsKey(node.Id)).ToDictionary(node => _names[node.Id], node => node.Id, StringComparer.Ordinal);
                if (!lines.TryGetValue(line, out var id))
                {
                    _problems.Add(new(path, 0, 0, $"An exposed value belongs to the line '{line}', which is not there. There are: {List(lines.Keys)}.", EffectProblemKind.Wrong));
                    // The id that a line of this name would get.
                    id = DerivedId(file.AssetId, EffectFile.Path(path, line));
                }
                target.Remove(TargetLine);
                target["NodeId"] = id.ToString("D");
            }
            return named;
        }

        /// <summary>The graph inside a line; null when the file has none.</summary>
        internal GraphSnapshot? Inner(string path, string line, int number, GraphNodeKind? owner, int depth, Guid card)
        {
            var inner = EffectFile.Path(path, line);
            _owners.TryAdd(inner, (path, number));
            if (IsPicture(owner) || owner == GraphNodeKind.GraphGroup && IsInPicture(path)) _pictures.Add(inner);
            return inner == EffectFile.Main || !file.Graphs.ContainsKey(inner) || _read.Contains(inner) ? null : Build(inner, owner, depth + 1, card);
        }

        internal bool HasInner(string path, string line) => EffectFile.Path(path, line) is var inner && inner != EffectFile.Main && file.Graphs.ContainsKey(inner);

        internal Guid Id(string path, string line, out bool taken)
        {
            if (_cards.TryGetValue(path, out var card))
            {
                taken = false;
                return CodeId(path, line, card);
            }
            var key = EffectFile.Path(path, line);
            var id = file.Graphs[path].Ids.TryGetValue(line, out var saved) ? saved : DerivedId(file.AssetId, key);
            taken = !_ids.Add(id);
            for (var next = 2; taken && !_ids.Add(id = DerivedId(file.AssetId, $"{key}#{next}")); next++) { }
            _names[id] = line;
            return id;
        }

        internal Guid KeyId(string path, string line, int index) => DerivedId(file.AssetId, $"{EffectFile.Path(path, line)}#key{index}");

        internal Guid CommentId(string path, int index) => FreeId($"{path}#comment{index}");
        internal Guid PartId(string path, string line, string part) => FreeId($"{EffectFile.Path(path, line)}#{part}");

        private Guid FreeId(string key)
        {
            var id = DerivedId(file.AssetId, key);
            for (var next = 2; !_ids.Add(id); next++) id = DerivedId(file.AssetId, $"{key}#{next}");
            return id;
        }

        /// <summary>Why this line is closed although it can be read, or null.</summary>
        internal (int Column, string Message)? Closed(string path, int line) => close.TryGetValue((path, line), out var why) ? why : null;
        internal string? Name(Guid id) => _names.GetValueOrDefault(id);
        internal void Report(IEnumerable<EffectProblem> problems) => _problems.AddRange(problems);

        internal void Loose(string path, string line, JsonNode? data)
        {
            if (!_loose.TryGetValue(path, out var text)) _loose[path] = text = new();
            text.Data[line] = data?.DeepClone();
        }

        internal void Loose(string path, JsonObject rest)
        {
            if (!_loose.TryGetValue(path, out var text)) _loose[path] = text = new();
            foreach (var (name, value) in rest) text.Rest[name] = value?.DeepClone();
        }
    }

    /// <summary>One line and the node it becomes.</summary>
    private sealed partial class Row
    {
        public required int Number { get; init; }
        public required string Raw { get; init; }
        public EffectLine? Line { get; init; }
        public string Name { get; set; } = "";
        public Guid Id { get; set; } = Guid.NewGuid();
        public GraphNodeKind Kind { get; set; }
        /// <summary>Null when the kind is not known.</summary>
        public GraphNodeDefinition? Definition { get; set; }
        public GraphSnapshot? Child { get; set; }
        public JsonObject Data { get; set; } = [];
        public string? Closed { get; set; }
        public string? Pack { get; set; }
        /// <summary>The <c>on</c> it stands in, and the line before it there.</summary>
        public (Row On, Row? Before)? Trigger { get; set; }
        /// <summary>An 'on' whose Signal is not there. Its lines are nodes that nothing starts.</summary>
        public bool IsDead { get; set; }
        public int Inside { get; set; }
        /// <summary>The 'on' that this one stands in, where it cannot.</summary>
        public Row? Nested { get; set; }
        public GraphNodeSnapshot Node { get; set; } = null!;
        /// <summary>The value of another card that this line reads (<see cref="ParameterReads"/>).</summary>
        public (Row Source, NodeParameterDefinition Parameter)? Reads { get; set; }
        /// <summary>How many keys of curves have their ids.</summary>
        public int Keys { get; set; }
        public NodePins Pins { get; set; } = null!;
        public bool IsBlock => Closed is null && Line?.Form is LineForm.On or LineForm.End;
    }

    private sealed partial class GraphReading(Reading all, string path, EffectGraphText text, GraphNodeKind? owner, int depth, IReadOnlyList<CodeText.Row>? code = null)
    {
        private readonly List<Row> _rows = [];
        private readonly Dictionary<string, Row> _byName = new(StringComparer.Ordinal);
        private readonly List<EffectProblem> _problems = [];
        private readonly List<EffectProblem> _notes = [];
        private List<GraphConnectionSnapshot> _wires = [];
        private List<(Row Row, int Column)> _places = [];
        private readonly GraphNodeDefinition? _owner = owner is { } card ? GraphNodeDefinition.Find(card) : null;
        private bool _changed;

        private void Close(Row row, int column, string message)
        {
            if (row.Closed is not null) return;
            // #648: without the definition nobody knows which pin a value without a name is for. So the pack comes before everything that seems wrong in the line.
            if (row.Definition is null && row.Line is { Form: LineForm.Call } line && (row.Kind.Value is { Length: > 0 } kind ? kind : line.Word) is var missing && UnknownNodes.PackProblem(missing) is { } pack)
                (row.Pack, column, message) = (missing, line.WordColumn, pack);
            _changed = true;
            row.Closed = message;
            // In the turns behind the first one a mistake is said once, with its turn.
            if (code is not null && !all.IsProbe && CodeTurns.Of(row.Name) is var (turn, _))
            {
                if (_problems.Any(problem => problem.Line == row.Number && problem.Column == column)) return;
                if (turn > 0) message = CodeTurns.Said(turn, message);
            }
            _problems.Add(new(path, row.Number, column, message, EffectProblemKind.Closed));
        }

        private void Note(Row row, int column, string message, EffectProblemKind kind = EffectProblemKind.Wrong) => _notes.Add(new(path, row.Number, column, message, kind));

        public GraphSnapshot Run()
        {
            Lines();
            foreach (var row in _rows.Where(row => !row.IsBlock)) Open(row);
            GraphSnapshot nodes;
        again:
            // A line that is closed changes what the others can do with it, so they are looked at again. Each turn closes at least one.
            do
            {
                _changed = false;
                _notes.Clear();
                Blocks();
                foreach (var row in _rows.Where(row => !row.IsBlock)) Make(row);
                Readers();
                Connect();
                if (code is not null) Circles();
                // An 'on' or a } that is closed is a card too. They get their names last and in their order.
                if (_changed) continue;
                foreach (var row in _rows.Where(row => !row.IsBlock && row.Name.Length == 0))
                {
                    NameRow(row, Unread);
                    row.Id = all.Id(path, row.Name, out _);
                    row.Data = text.Data[row.Name] as JsonObject ?? [];
                    _changed = true;
                }
            }
            while (_changed);
            nodes = Finish();
            if (code is not null)
            {
                Conditions(nodes);
                if (_changed) goto again;
            }
            foreach (var name in text.Data.Select(pair => pair.Key).Where(name => !_byName.TryGetValue(name, out var row) || row.IsBlock))
            {
                all.Loose(path, name, text.Data[name]);
                _notes.Add(new(path, 0, 0, $"There is data for '{name}', but no such line. It is kept, but nothing uses it.", EffectProblemKind.Note));
            }
            if (text.Rest.Count > 0) all.Loose(path, text.Rest);
            all.Report(_problems.Concat(_notes).Select(Said).OrderBy(problem => problem.Line).ThenBy(problem => problem.Column));
            return nodes;
        }

        // ---- Lines and names

        private void Lines()
        {
            if (code is not null)
            {
                CodeLines(code);
                return;
            }
            for (var index = 0; index < text.Code.Count; index++)
            {
                var raw = text.Code[index];
                if (string.IsNullOrWhiteSpace(raw)) continue;
                EffectLine? line = null;
                LineSyntaxException? wrong = null;
                try { line = LineParser.Parse(raw); }
                catch (LineSyntaxException error) { wrong = error; }
                var row = new Row { Number = index + 1, Raw = raw, Line = line };
                _rows.Add(row);
                if (wrong is not null) Close(row, wrong.Column, wrong.Message);
                else if (all.Closed(path, index + 1) is { } why) Close(row, why.Column, why.Message);
            }
            foreach (var (row, name) in _rows.Zip(Names(_rows.Select(row => (row.Raw, row.Line)).ToArray())))
                if (name is not null) _byName.Add(row.Name = name, row);
            foreach (var row in _rows)
                if (row.Line?.Name is { } name && name != row.Name)
                    Close(row, 1, string.IsNullOrWhiteSpace(name) ? "The name of the line is empty." : $"The name '{name}' is taken by line {_byName[name].Number}.");
        }

        private void NameRow(Row row, string name)
        {
            var unique = name;
            for (var next = 2; !_byName.TryAdd(unique, row); next++) unique = name + next;
            row.Name = unique;
        }

        // ---- What each line is, and the graph inside it

        private void Open(Row row)
        {
            row.Id = all.Id(path, row.Name, out var taken);
            if (taken) Note(row, 1, "The id of this line belongs to another one already; it has a new one.");
            row.Data = text.Data[row.Name] as JsonObject ?? [];
            if (text.Data.ContainsKey(row.Name) && text.Data[row.Name] is not JsonObject)
                throw new InvalidDataException($"graphs/{path}/data/{row.Name} is no object.");
            if (row.Closed is null)
                try { Identify(row); }
                catch (LineSyntaxException error) { Close(row, error.Column, error.Message); }
            var column = row.Line?.WordColumn ?? 1;
            if (all.HasInner(path, row.Name))
            {
                if (depth >= MaximumDepth) Close(row, column, $"Graphs stand at most {MaximumDepth} deep in each other.");
                else
                {
                    row.Child = all.Inner(path, row.Name, row.Number, row.Closed is null ? row.Kind : KindIn(row.Raw), depth, row.Id);
                    if (row.Closed is null && row.Definition is { } known && !NeedsGraph(known.Kind) && !GpuParticleEditorService.IsGpu(known.Kind))
                        Close(row, column, $"The file has a graph '{EffectFile.Path(path, row.Name)}', but this node has none inside.");
                }
            }
            else if (row.Closed is null && row.Definition is { } definition && NeedsGraph(definition.Kind))
                Close(row, column, $"The graph '{EffectFile.Path(path, row.Name)}' of this node is not in the file.");
        }

        private void Identify(Row row) => (row.Definition, row.Kind) = code is null ? IdentifyLine(row.Line!, owner, allowUnknown: true) : IdentifyCode(row.Line!);

        /// <summary>The arguments without the kind of an unknown node.</summary>
        private static IEnumerable<LineArgument> Arguments(Row row) => LineArguments(row.Line!);

        // ---- on … { … }

        private void Blocks()
        {
            Row? on = null, before = null, dead = null;
            foreach (var row in _rows)
            {
                row.Trigger = null;
                if (row.IsDead)
                {
                    (dead, row.Inside) = (row, 0);
                    continue;
                }
                if (dead is not null)
                {
                    var ends = row.Closed is null && row.Line!.Form == LineForm.End;
                    if (ends || row.Closed is null && row.Line!.Form == LineForm.On) dead = null;
                    else dead.Inside++;
                    if (ends) continue;
                }
                if (row.Closed is null && row.Line!.Form == LineForm.On)
                {
                    if (on is null)
                    {
                        (on, before) = (row, null);
                        continue;
                    }
                    row.Nested = on;
                    Close(row, row.Line.WordColumn, $"An 'on' cannot stand inside another. Close the one of line {on.Number} with }} first.");
                }
                else if (row.Closed is null && row.Line!.Form == LineForm.End)
                {
                    if (on is not null)
                    {
                        if (before is null) Note(on, on.Line!.WordColumn, "Nothing happens on this Signal. The 'on' is left out.", EffectProblemKind.Note);
                        on = null;
                        continue;
                    }
                    Close(row, row.Line.WordColumn, "This } closes no 'on'.");
                }
                if (on is null) continue;
                row.Trigger = (on, before);
                before = row;
            }
            if (on is not null) Note(on, on.Line!.WordColumn, "The } of this 'on' is missing.");
        }

        // ---- Nodes

        private void Make(Row row)
        {
            if (row.Closed is null)
                try
                {
                    row.Node = Node(row, row.Definition, false);
                    row.Pins = NodePins.Of(row.Definition is null ? null : NodePins.Effective(row.Node), row.Child, all.Name);
                    if (row.Pins.Open && RenderGraphSchema.RendererDefinition(row.Node.Parameters) is null && RenderGraphSchema.RendererType(row.Node.Parameters) is { } renderer)
                        Note(row, row.Line!.Arguments.FirstOrDefault(item => item.Pin == RenderGraphSchema.RendererTypeParameter)?.Value.Column ?? row.Line.WordColumn,
                            $"There is no renderer with the id {renderer:D}. It is kept. There are: {EffectCalls.RendererList}.");
                    return;
                }
                catch (LineSyntaxException error) { Close(row, error.Column, error.Message); }
                catch (InvalidDataException error) { Close(row, row.Line!.WordColumn, error.Message); }
            var parameters = new List<NodeParameterSnapshot> { new(ClosedText, "Json", JsonSerializer.SerializeToElement(row.Raw)) };
            if (row.Data.Count > 0) parameters.Add(new(ClosedData, "Json", Element(row.Data.ToJsonString())));
            row.Node = new(row.Id, new(ClosedPrefix), row.Name, 0, 0, "Float", GraphPortCategory.Parameter, ChildGraph: row.Child, Parameters: parameters);
            row.Pins = NodePins.Of(null, null, all.Name);
        }

        /// <param name="typed">False while only the pins matter: a calculation does not know its type yet.</param>
        private GraphNodeSnapshot Node(Row row, GraphNodeDefinition? definition, bool typed)
        {
            row.Keys = 0;
            if (typed && definition is not null) row.Kind = definition.Kind;
            var link = definition is not null && EffectForm.IsLinked(definition.Kind) && text.Links.TryGetValue(row.Name, out var linked)
                ? linked.ToString("D") : null;
            var layoutName = Text((text.Layout[row.Name] as JsonObject)?[NamedValues.Name]);
            return BuildLineNode(
                row.Line!, definition, row.Kind, row.Name, row.Id, row.Child, all.Name,
                row.Data, _owner, link, layoutName,
                (curved, _) => AddKeyIds(curved, row),
                (saved, name, column) => Components(saved, name, column, row),
                allowData: true, allowHeld: true);
        }

        /// <summary>The keys of a curve have no ids in the text.</summary>
        private void AddKeyIds(JsonNode? curved, Row row)
        {
            foreach (var key in curved?["Curve"]?["Keys"] as JsonArray ?? [])
                if (key is JsonObject saved && !saved.ContainsKey("Id")) saved["Id"] = all.KeyId(path, row.Name, row.Keys++).ToString("D");
        }

        private IReadOnlyList<GroupInstanceComponent> Components(JsonNode? saved, string name, int column, Row row)
        {
            saved = saved?.DeepClone();
            foreach (var component in (saved as JsonObject)?["components"] as JsonArray ?? []) AddKeyIds(component, row);
            try { return (saved as JsonObject)?["components"]?.Deserialize<List<GroupInstanceComponent>>(Options) ?? throw new JsonException("no components"); }
            catch (Exception error) when (error is JsonException or InvalidOperationException or FormatException)
            {
                throw LineParser.Error(column, $"The data of this line has no value for {name} that can be read: {error.Message}");
            }
        }

        // ---- Wires

        private void Connect()
        {
            _wires = [];
            _places = [];
            var signals = new HashSet<(Guid, string?)>();
            var inputs = new HashSet<(Guid, string?)>();
            void Wire(Row source, string? output, Row target, string? input, int column)
            {
                var wire = new GraphConnectionSnapshot(source.Id, target.Id, input, output);
                var signal = target.Pins.Definition is { } to ? to.GetInputPortCategory(input) == GraphPortCategory.Signal
                    : source.Pins.Definition is { } from && from.GetOutputPortCategory(output) == GraphPortCategory.Signal;
                if (signal && !signals.Add((source.Id, output)))
                    throw LineParser.Error(column, $"A Signal goes to one place, and that of '{source.Name}' goes somewhere already. A sequence gives it to several.");
                if (!inputs.Add((target.Id, input)) && !signal && !(target.Kind.Value is "OutputProperty" or "OutputSignal" || SpawnableGroupSchema.IsOutput(target.Kind)) || _wires.Contains(wire))
                    throw LineParser.Error(column, "This pin has a wire already.");
                _wires.Add(wire);
                _places.Add((target, column));
            }
            foreach (var row in _rows.Where(row => !row.IsBlock))
            {
                if (row.Trigger is { } trigger && !trigger.On.IsDead)
                    try
                    {
                        var column = row.Line?.WordColumn ?? 1;
                        var (source, output) = Trigger(trigger.On, trigger.Before);
                        if (trigger.Before is null && signals.Contains((source.Id, output)))
                            throw new BadTriggerException(trigger.On.Line!.Arguments[0].Column, $"A Signal goes to one place, and that of '{source.Name}' goes somewhere already. A sequence gives it to several.");
                        var input = row.Closed is null ? row.Pins.MainSignal ?? throw LineParser.Error(column, "A Signal does not start this node. It stands outside of 'on'.") : "signal";
                        Wire(source, output, row, input, column);
                    }
                    catch (LineSyntaxException error) { Close(row, error.Column, error.Message); }
                    catch (BadTriggerException error)
                    {
                        Close(trigger.On, error.Column, error.Message);
                        trigger.On.IsDead = true;
                        // One that is closed holds nothing, so the next 'on' does not stand inside it.
                        foreach (var inner in _rows.Where(item => item.Nested == trigger.On && !item.IsDead))
                        {
                            (inner.Closed, inner.Nested) = (null, null);
                            _problems.RemoveAll(problem => problem.Line == inner.Number);
                        }
                    }
                if (row.Closed is not null || row.Reads is not null) continue;
                var index = -1;
                foreach (var argument in Arguments(row))
                {
                    index++;
                    if (argument.Value is not WireOperand value) continue;
                    try
                    {
                        var input = Input(row, argument, index);
                        var signal = row.Pins.Definition is { } definition && definition.GetInputPortCategory(input) == GraphPortCategory.Signal;
                        if (!_byName.TryGetValue(value.Name, out var source) || source.IsBlock) throw LineParser.Error(value.Column, $"There is no line '{value.Name}'." + NearLine(value.Name) + Words.TypeHint(value.Name));
                        if (source == row) throw LineParser.Error(value.Column, "A line cannot use its own value.");
                        var output = Output(row, source, value, signal, row.Pins.Definition is null);
                        if (source.Pins.Definition is { } from && row.Pins.Definition is not null && from.GetOutputPortCategory(output) == GraphPortCategory.Signal != signal)
                            throw LineParser.Error(value.Column, signal ? $"This pin takes a Signal, and '{source.Name}' gives a value." : $"This pin takes a value, and '{source.Name}' gives a Signal.");
                        Wire(source, output, row, input, value.Column);
                    }
                    catch (LineSyntaxException error)
                    {
                        Close(row, error.Column, error.Message);
                        break;
                    }
                }
            }
        }

        private sealed class BadTriggerException(int column, string message) : Exception(message)
        {
            public int Column { get; } = column;
        }

        private (Row Source, string? Output) Trigger(Row on, Row? before)
        {
            if (before is not null)
                return before.Pins.First(true, out var next) ? (before, next) : throw LineParser.Error(1, $"'{before.Name}' gives no Signal to go on with. Only one line can follow it on its Signal.");
            var value = (WireOperand)on.Line!.Arguments[0].Value;
            if (!_byName.TryGetValue(value.Name, out var source) || source.IsBlock) throw new BadTriggerException(value.Column, $"There is no line '{value.Name}'." + Words.TypeHint(value.Name));
            try
            {
                var output = Output(on, source, value, true, false);
                if (source.Pins.Definition is { } definition && definition.GetOutputPortCategory(output) != GraphPortCategory.Signal)
                    throw LineParser.Error(value.Column, $"'{value.Name}' gives a value here, and 'on' needs a Signal.");
                return (source, output);
            }
            catch (LineSyntaxException error) { throw new BadTriggerException(error.Column, error.Message); }
        }

        private string? Input(Row row, LineArgument argument, int index)
        {
            var pin = ResolveLineInput(row.Pins, row.Line!.Form, argument, index, allowPinIdNote: true, out var note);
            if (note is not null) Note(row, argument.Column, note);
            return pin;
        }

        private string? Output(Row reader, Row source, WireOperand value, bool signal, bool any)
        {
            var pin = ResolveLineOutput(source.Pins, source.Closed is not null, value, signal, any, allowPinIdNote: true, out var note);
            if (note is not null) Note(reader, value.Column, note);
            return pin;
        }

        // ---- Types, places and the rest

        private GraphSnapshot Finish()
        {
            var rows = _rows.Where(row => !row.IsBlock).ToArray();
            foreach (var row in rows.Where(row => row.Closed is not null))
            {
                var ports = _wires.Where(wire => wire.TargetNodeId == row.Id).Select(wire => "in " + wire.TargetPortId)
                    .Concat(_wires.Where(wire => wire.SourceNodeId == row.Id).Select(wire => "out " + wire.SourcePortId)).Distinct().Order(StringComparer.Ordinal);
                row.Kind = new(ClosedPrefix + Convert.ToHexStringLower(SHA256.HashData(Encoding.UTF8.GetBytes(row.Raw + "\n" + string.Join('\n', ports)))[..16]));
                row.Node = row.Node with { Kind = row.Kind, Parameters = [.. row.Node.Parameters!, new(ClosedReason, "Json", JsonSerializer.SerializeToElement(row.Closed))] };
                if (row.Pack is not null) row.Node = row.Node with { Parameters = [.. row.Node.Parameters!, new(ClosedPack, "Json", JsonSerializer.SerializeToElement(row.Pack))] };
                if (row.Inside > 0) row.Node = row.Node with { Parameters = [.. row.Node.Parameters!, new(ClosedLines, "int", JsonSerializer.SerializeToElement(row.Inside))] };
                if (row.Trigger is not null && _places.All(place => place.Row != row)) row.Node = row.Node with { Parameters = [.. row.Node.Parameters!, new(ClosedInside, "bool", Element("true"))] };
            }
            UnknownNodes.Register(rows.Select(row => (row.Id, row.Kind.Value)), _wires, []); // those of the graphs inside are there since those were read
            foreach (var row in rows.Where(row => row.Closed is not null || row.Definition is null))
            {
                var guess = GraphNodeDefinition.Find(row.Kind)!;
                if (row.Closed is not null || !row.Data.ContainsKey("PortType")) row.Node = row.Node with { PortType = guess.PortType };
                if (row.Closed is not null || !row.Data.ContainsKey("PortCategory")) row.Node = row.Node with { PortCategory = guess.PortCategory };
                if (row.Closed is null) Note(row, row.Line!.WordColumn, $"There is no node '{row.Kind.Value}'. The line is kept, but the effect cannot be exported.");
            }
            Types(rows);
            var nodes = new List<GraphNodeSnapshot>(rows.Length);
            var missing = new HashSet<Guid>();
            foreach (var row in rows)
            {
                var place = text.Layout[row.Name] as JsonObject;
                var node = row.Node;
                if (Number(place?["x"]) is { } x && Number(place?["y"]) is { } y) node = node with { X = x, Y = y };
                else missing.Add(node.Id);
                if (Text(place?["title"]) is { } title && !string.IsNullOrWhiteSpace(title)) node = node with { Name = title };
                if (ReadConstant(place) is { } constant) node = node with { ConstantKind = constant };
                nodes.Add(node);
            }
            for (var index = 0; index < rows.Length; index++)
                if ((code is null ? ReadExpressionOwner(rows[index]) : OwnerInCode(rows[index])) is { } exprOwner) nodes[index] = nodes[index] with { ExpressionOwner = exprOwner };
            if (missing.Count > 0 && code is null) Arrange(nodes, missing); // nobody sees the cards of a text
            Uses(rows, nodes);
            Comments(nodes);
            var byId = rows.ToDictionary(row => row.Id, row => row.Pins.Definition);
            return ExpressionNodes.DropInvalidMarks(
                new(nodes, EffectForm.Wires(nodes, _wires, node => byId.GetValueOrDefault(node.Id))),
                dropChildren: false);
        }

        /// <summary>
        /// The cards that are no lines (<see cref="NamedValues"/>). Each takes over the wires to the pins that it leads to. One that leads to no pin of today is gone: whoever
        /// reads the name now is wired to its line.
        /// </summary>
        private void Uses(Row[] rows, List<GraphNodeSnapshot> nodes)
        {
            var byId = rows.ToDictionary(row => row.Id);
            foreach (var row in rows.Where(row => row.Closed is null))
            {
                if (text.Layout[row.Name] is not JsonObject place) continue;
                var hidden = row.Kind == NamedValues.Declaration ? null : place[NamedValues.Hidden] as JsonObject;
                if ((hidden ?? (row.Kind == NamedValues.Declaration ? place : null))?[NamedValues.Uses] is var listed && hidden is null && listed is null) continue;
                var name = hidden is null ? LineNames.Parameter(row.Node, NamedValues.Name) : Text(hidden[NamedValues.Name]) is { } given && !string.IsNullOrWhiteSpace(given) ? given : row.Name;
                string? port = NamedValues.Out;
                if (hidden is not null)
                    if (Text(hidden[NamedValues.From]) is { } from) port = from == "``" ? null : row.Pins.Output(from) ?? Words.Raw(from);
                    else if (!row.Pins.First(false, out port)) continue;
                if (name is null) continue;
                var ends = new Dictionary<string, int>(StringComparer.Ordinal);
                var former = new Dictionary<string, string>(StringComparer.Ordinal);
                for (var index = 0; index < _wires.Count; index++)
                    if (_wires[index] is var wire && wire.SourceNodeId == row.Id && wire.SourcePortId == port && byId.TryGetValue(wire.TargetNodeId, out var target) && target.Closed is null)
                    {
                        ends.TryAdd(NamedValues.Pin(target.Name, target.Pins, wire.TargetPortId), index);
                        foreach (var (before, today) in target.Pins.Former) former[target.Name + "." + before] = target.Name + "." + today;
                    }
                bool Take(JsonObject card, Guid id)
                {
                    var pins = (card[NamedValues.To] as JsonArray ?? []).Select(Text).OfType<string>().ToArray();
                    var found = 0;
                    foreach (var pin in pins)
                        if (ends.Remove(former.GetValueOrDefault(pin) ?? pin, out var at))
                        {
                            _wires[at] = _wires[at] with { SourceNodeId = id, SourcePortId = NamedValues.Out };
                            found++;
                        }
                    return found > 0 || pins.Length == 0;
                }
                GraphNodeSnapshot Card(GraphNodeKind kind, JsonObject card, Guid id) => NamedValues.Make(kind, id, name, Text(card["title"]), Number(card["x"]) ?? 0, Number(card["y"]) ?? 0);
                var own = hidden is null ? row.Id : all.PartId(path, row.Name, NamedValues.Hidden);
                var leads = hidden is not null && Take(hidden, own) && hidden[NamedValues.To] is JsonArray { Count: > 0 };
                var uses = new List<GraphNodeSnapshot>();
                var cards = listed as JsonArray ?? [];
                for (var index = 0; index < cards.Count; index++)
                    if (cards[index] is JsonObject use && all.PartId(path, row.Name, $"use{index}") is var id && Take(use, id)) uses.Add(Card(NamedValues.Usage, use, id));
                // Nobody reads the name any more, and somebody did.
                if (hidden is not null && !leads && uses.Count == 0 && (cards.Count > 0 || hidden[NamedValues.To] is JsonArray { Count: > 0 })) continue;
                if (hidden is not null)
                {
                    nodes.Add(Card(NamedValues.Declaration, hidden, own));
                    _wires.Add(new(row.Id, own, NamedValues.In, port));
                }
                nodes.AddRange(uses);
            }
        }

        private static double? Number(JsonNode? node) => node is JsonValue value && value.GetValueKind() == JsonValueKind.Number && value.TryGetValue(out double number) && double.IsFinite(number) ? number : null;

        private void Types(Row[] rows)
        {
            GraphSnapshot Graph() => new(rows.Select(row => row.Node).ToArray(), _wires);
            if (owner == GraphLayers.FieldKind || owner == GraphLayers.LocalFieldKind)
            {
                foreach (var row in rows)
                    if (row.Closed is null && GraphPolymorphism.TryFamily(row.Kind, out _)) row.Node = row.Node with { IsPolymorphic = true };
                // Its names may be those of the graph around, whose types are known when that graph is read.
                all.FieldGraphs.Add(around =>
                {
                    _notes.Clear();
                    Types(rows, OuterNames.Of(around, owner));
                    all.Report(_notes.Select(Said).OrderBy(problem => problem.Line).ThenBy(problem => problem.Column));
                });
                return;
            }
            Types(rows, null);
            var fields = all.FieldGraphs.ToArray();
            all.FieldGraphs.Clear();
            foreach (var field in fields) field(Graph());
        }

        private void Types(Row[] rows, OuterNames? outer)
        {
            GraphSnapshot Graph() => new(rows.Select(row => row.Node).ToArray(), _wires);
            IReadOnlyDictionary<Guid, GraphNodeDefinition>? resolved = null;
            try
            {
                foreach (var row in rows)
                    if (row.Closed is null && GraphPolymorphism.TryFamily(row.Kind, out _)) row.Node = row.Node with { IsPolymorphic = true };
                resolved = GraphPolymorphism.Resolve(Graph(), outer);
                var outputs = rows.Where(row => row.Closed is null && row.Line!.Form == LineForm.Output).ToArray();
                foreach (var row in outputs)
                {
                    var wire = _wires.First(item => item.TargetNodeId == row.Id);
                    if (resolved[wire.SourceNodeId].GetOutputPortType(wire.SourcePortId) is { } type && OutputDefinition(type) is { } output) row.Node = Node(row, output, true);
                }
                if (outputs.Length > 0) resolved = GraphPolymorphism.Resolve(Graph(), outer);
            }
            catch (Exception error) when (error is InvalidDataException or KeyNotFoundException or InvalidOperationException)
            {
                _notes.Add(new(path, 0, 0, $"The types of this graph cannot be found: {error.Message}", EffectProblemKind.Wrong));
                return;
            }
            var nodes = rows.ToDictionary(row => row.Id);
            for (var index = 0; index < _wires.Count; index++)
            {
                var (wire, place) = (_wires[index], _places[index]);
                var (source, target) = (nodes[wire.SourceNodeId], nodes[wire.TargetNodeId]);
                if (source.Pins.Definition is null || target.Pins.Definition is null) continue;
                if (WireTypeProblem(resolved, rows.Select(row => row.Node), source.Node, target.Node, wire) is { } problem) Note(place.Row, place.Column, problem);
            }
        }

        private ExpressionOwner? ReadExpressionOwner(Row row)
        {
            if (row.Closed is not null) return null;
            if (text.Layout[row.Name] is not JsonObject place ||
                !place.TryGetPropertyValue(ExpressionKey, out var raw) || raw is not JsonObject mark)
                return null;
            if (Text(mark["node"]) is not { } ownerName || string.IsNullOrWhiteSpace(ownerName) ||
                mark["pin"] is not JsonValue pinValue || !pinValue.TryGetValue(out string? pinText) || pinText is null)
                return null;
            if (!_byName.TryGetValue(ownerName, out var owner) || owner.IsBlock || owner == row ||
                owner.Closed is not null || owner.Pins.Definition is not { } ownerDefinition ||
                UnknownNodes.IsUnknown(ownerDefinition))
                return null;
            var seen = new HashSet<Guid> { row.Id, owner.Id };
            var walk = owner;
            while (text.Layout[walk.Name] is JsonObject walkPlace &&
                walkPlace.TryGetPropertyValue(ExpressionKey, out var nextRaw) && nextRaw is JsonObject walkMark &&
                Text(walkMark["node"]) is { } nextName &&
                _byName.TryGetValue(nextName, out var next))
            {
                if (!seen.Add(next.Id)) return null;
                walk = next;
            }
            if (ownerDefinition.InputPorts is null)
                return pinText.Length == 0 && ownerDefinition.GetInputPortType(null) is not null
                    ? new ExpressionOwner(owner.Id, null) : null;
            if (pinText.Length == 0) return null;
            return owner.Pins.Input(pinText) is { } portId && ownerDefinition.InputPorts.Any(port => port.Id == portId)
                ? new ExpressionOwner(owner.Id, portId) : null;
        }

        /// <summary>Cards without a place: arranged among themselves, below the others.</summary>
        private void Arrange(List<GraphNodeSnapshot> nodes, HashSet<Guid> missing)
        {
            IReadOnlyList<GraphNodeSnapshot> arranged;
            try
            {
                arranged = Services.Project.SnapshotLayout.ArrangeAll(new(nodes.Where(node => missing.Contains(node.Id)).Select(node => node with { ChildGraph = null }).ToArray(),
                    _wires.Where(wire => missing.Contains(wire.SourceNodeId) && missing.Contains(wire.TargetNodeId)).ToArray())).Nodes;
            }
            catch (Exception error) when (error is InvalidDataException or KeyNotFoundException or InvalidOperationException or NullReferenceException) { return; }
            var places = arranged.ToDictionary(node => node.Id);
            var below = nodes.Where(node => !missing.Contains(node.Id)).Select(node => node.Y + 240).DefaultIfEmpty(0).Max();
            for (var index = 0; index < nodes.Count; index++)
                if (places.TryGetValue(nodes[index].Id, out var place)) nodes[index] = nodes[index] with { X = place.X, Y = place.Y + below };
        }

        private void Comments(List<GraphNodeSnapshot> nodes)
        {
            var definition = GraphNodeDefinition.Find(GraphNodeKind.Comment)!;
            for (var index = 0; index < text.Comments.Count; index++)
            {
                var where = $"graphs/{path}/comments: the comment {index + 1}";
                if (text.Comments[index] is not JsonObject comment) throw new InvalidDataException($"{where} is no object.");
                List<NodeParameterSnapshot>? parameters = null;
                foreach (var (name, value) in comment["values"] as JsonObject ?? [])
                {
                    var type = definition.Parameters.FirstOrDefault(item => item.Id == name)?.Type;
                    parameters ??= [];
                    if (value is JsonArray lines && type == "string")
                        parameters.Add(new(name, type, JsonSerializer.SerializeToElement(string.Join('\n', lines.Select(line => Text(line) ?? throw new InvalidDataException($"{where}: {name} has a line that is no text."))))));
                    else if (value is JsonObject typed && Text(typed["type"]) is { } own && typed["value"] is { } given) parameters.Add(new(name, own, Element(given.ToJsonString())));
                    else if (type is not null && value is not null) parameters.Add(new(name, type, Element(value.ToJsonString())));
                    else throw new InvalidDataException($"{where}: {name} cannot be read.");
                    if (!NodeParameter.IsValidValue(parameters[^1].Type, parameters[^1].Value)) throw new InvalidDataException($"{where}: {name} has a value that it does not take.{CurveParameter.Why(parameters[^1].Type, parameters[^1].Value)}");
                }
                nodes.Add(new(all.CommentId(path, index), definition.Kind,
                    Text(comment["title"]) is { } title && !string.IsNullOrWhiteSpace(title) ? title : definition.Name, Number(comment["x"]) ?? 0, Number(comment["y"]) ?? 0,
                    definition.PortType, definition.PortCategory, Parameters: parameters ?? []));
            }
        }
    }

    internal static (GraphNodeDefinition? Definition, GraphNodeKind Kind) IdentifyLine(EffectLine line, GraphNodeKind? owner, bool allowUnknown)
    {
        GraphNodeDefinition Typed(string prefix)
        {
            if (InputDefinition(prefix, line.Word) is { } definition) return definition;
            var types = GraphNodeDefinition.Core.Select(item => EffectCalls.TypeWord(item, prefix)).OfType<string>().Where(Words.IsPlain);
            throw LineParser.Error(line.WordColumn, $"There is no input of the type '{line.Word}' here. There are: {List(types)}.");
        }
        var foundDefinition = line.Form switch
        {
            LineForm.Infix => InfixDefinition(line.Word, owner),
            LineForm.Input or LineForm.Capture => Typed(InputPrefix(line.Form, owner)),
            LineForm.Signal => GraphNodeDefinition.Find(GraphNodeKind.InputSignal),
            LineForm.Named => GraphNodeDefinition.Find(NamedValues.Declaration),
            LineForm.Output => OutputDefinition("Float"), // the type follows from the value
            LineForm.Value => GraphNodeDefinition.Find(line.Arguments[0].Value is LiteralOperand value ? value.Kind switch
            {
                LiteralKind.Number => value.Type == "int" ? new("Int32") : GraphNodeKind.Float,
                LiteralKind.Tuple => new("FloatX" + value.Count),
                LiteralKind.Bool => new("Bool"),
                _ => throw LineParser.Error(value.Column, "Only numbers, vectors, true and false can be a line of their own.")
            } : default),
            _ => EffectCalls.Find(line.Word) is { } called && EffectCalls.Today(called, owner) is { } today
                ? throw LineParser.Error(line.WordColumn, $"There is no call '{line.Word}' here. It is called {today}.") : EffectCalls.Find(line.Word)
        };
        if (foundDefinition is { } known) return (known, known.Kind);
        var kind = new GraphNodeKind(line.Word);
        if (line.Word != EffectCalls.Unknown)
        {
            // Saved graphs find a node by other words too, and those would make this line a node that it does not say.
            if (GraphNodeDefinition.TryFind(line.Word, out var near) && !UnknownNodes.IsUnknown(near!))
                throw LineParser.Error(line.WordColumn, $"There is no call '{line.Word}'. This node is called {EffectCalls.Name(near!.Kind)}.");
            if (!allowUnknown) throw LineParser.Error(line.WordColumn, $"There is no call '{line.Word}'.{(UnknownNodes.PackProblem(line.Word) is { } pack ? " " + pack : "")}");
            return (null, kind);
        }
        if (!allowUnknown) throw LineParser.Error(line.WordColumn, $"There is no call '{line.Word}'.");
        if (line.Arguments.FirstOrDefault() is not { Pin: null, Value: LiteralOperand { Kind: LiteralKind.Text } textKind } ||
            JsonSerializer.Deserialize<string>(textKind.Json) is not { } words || string.IsNullOrWhiteSpace(words))
            throw LineParser.Error(line.WordColumn, "unknown('kind', …) names the kind of the node first.");
        kind = new(words);
        // The definition may be there by now.
        var resolved = GraphNodeDefinition.All.FirstOrDefault(item => !UnknownNodes.IsUnknown(item) && item.Kind.Value == words)
            ?? (GraphNodeDefinition.TryFind(words, out var other) && !UnknownNodes.IsUnknown(other!) ? other : null);
        return (resolved, resolved?.Kind ?? kind);
    }

    internal static IEnumerable<LineArgument> LineArguments(EffectLine line) =>
        line.Form == LineForm.Call && line.Word == EffectCalls.Unknown ? line.Arguments.Skip(1)
        : line.Form == LineForm.On ? [] : line.Arguments;

    internal static GraphNodeSnapshot BuildLineNode(
        EffectLine line,
        GraphNodeDefinition? definition,
        GraphNodeKind kind,
        string name,
        Guid id,
        GraphSnapshot? child,
        Func<Guid, string?> nameOf,
        JsonObject? data,
        GraphNodeDefinition? ownerRenderer,
        string? linkId,
        string? layoutNameOverride,
        Action<JsonNode?, int> addKeyIds,
        Func<JsonNode?, string, int, IReadOnlyList<GroupInstanceComponent>> readComponents,
        bool allowData,
        bool allowHeld)
    {
        var used = new HashSet<string>(StringComparer.Ordinal);
        var parameters = new List<NodeParameterSnapshot>();
        var overrides = new List<GroupInstanceValue>();
        NodePins? own = null;
        NodePins Pins() => own ??= NodePins.Of(definition, child, nameOf);
        // The data of a line may have the ids of the pins too.
        JsonObject Named(JsonNode? saved)
        {
            if (saved is not JsonObject given || given.All(item => Pins().Today(item.Key) == item.Key)) return saved as JsonObject ?? [];
            var today = new JsonObject();
            foreach (var (key, value) in given)
                if (!today.TryAdd(Pins().Today(key), value?.DeepClone())) throw LineParser.Error(line.WordColumn, $"The data of this line has two values for {Pins().Today(key)}.");
            return today;
        }
        var values = Named(allowData ? data?["values"] : null);
        var held = Named(allowHeld ? data?["held"] : null);
        void Add(NodeParameterSnapshot parameter, int column)
        {
            if (parameters.Any(item => item.Id == parameter.Id)) throw LineParser.Error(column, $"'{parameter.Id}' has two values.");
            if (!(definition is null ? NodeParameter.IsValidValue(parameter.Type, parameter.Value) : RenderNodeSchema.IsValidParameterValue(definition, parameter)))
                throw LineParser.Error(column, $"'{parameter.Id}' does not take this value ({parameter.Type}).{CurveParameter.Why(parameter.Type, parameter.Value)}");
            parameters.Add(parameter);
        }
        NodeParameterSnapshot Saved(JsonNode? node, string parameterId, string part, int column) =>
            node is JsonObject saved && Text(saved["type"]) is { } type && saved.ContainsKey("value")
                ? new(parameterId, type, saved["value"] is { } value ? Element(value.ToJsonString()) : Element("null"))
                : throw LineParser.Error(column, $"The data of this line has no {part} for '{parameterId}' ({{\"type\", \"value\"}}).");
        if (line.Form == LineForm.Signal)
        {
            Add(new("name", "string", JsonSerializer.SerializeToElement(line.Name)), 1);
            if (line.Word.Length > 0) Add(ReadChoice(definition!.Parameters.First(item => item.Id == "valueType"), line.Word, line.WordColumn), line.WordColumn);
        }
        if (line.Form == LineForm.Named)
            Add(new(NamedValues.Name, "string", JsonSerializer.SerializeToElement(!string.IsNullOrWhiteSpace(layoutNameOverride) ? layoutNameOverride : line.Name)), 1);
        var index = -1;
        foreach (var argument in LineArguments(line))
        {
            index++;
            var pinName = argument.Pin ?? (line.Form == LineForm.Named ? NamedValues.In : line.Form == LineForm.Infix ? index == 0 ? "a" : "b"
                : definition?.InputPorts is null || line.Form is not LineForm.Call ? definition?.Parameters.FirstOrDefault()?.Id is { } only && index == 0 ? Words.Pin(only) : null
                : Pins().Positional(index));
            if (pinName is not null) pinName = Pins().Today(pinName);
            if (argument.Value is WireOperand)
            {
                // A value that stood here before the wire came; it is back when the wire goes.
                if (allowHeld && pinName is not null && used.Add("held " + pinName) && held.TryGetPropertyValue(pinName, out var under))
                    Add(Saved(under, Pins().Value(pinName)?.Id ?? Words.Raw(pinName) ?? "", "held value", argument.Column), argument.Column);
                continue;
            }
            var value = (LiteralOperand)argument.Value;
            if (pinName is null) throw LineParser.Error(argument.Column, "A value needs the name of its pin here: 'pin: value'.");
            var parameter = Pins().Value(pinName);
            if (parameter is null && value.Type is null && Pins().Item(pinName) is { } item)
            {
                used.Add(pinName);
                if (overrides.Any(other => other.ItemId == item)) throw LineParser.Error(argument.Column, $"{pinName} has two values.");
                overrides.Add(new(item, value.Kind switch
                {
                    LiteralKind.Data when allowData => readComponents(values[pinName], pinName, argument.Column),
                    LiteralKind.Data => throw LineParser.Error(value.Column, "Data values ('@') cannot be written inside an expression."),
                    LiteralKind.Choice => throw LineParser.Error(value.Column, "A choice of a module is written as its number."),
                    _ => [new(Element(value.Json))]
                }));
                continue;
            }
            var parameterId = parameter?.Id ?? Words.Raw(pinName) ?? throw LineParser.Error(argument.Column, "A pin without a name takes no value.");
            if (value.Kind == LiteralKind.Data)
            {
                if (!allowData) throw LineParser.Error(value.Column, "Data values ('@') cannot be written inside an expression.");
                used.Add(pinName);
                Add(Saved(values[pinName], parameterId, "value", argument.Column), argument.Column);
                continue;
            }
            if (parameter is null && value.Type is null && definition is not null)
                throw LineParser.Error(argument.Column, Pins().Input(pinName) is not null ? $"{pinName} takes the value of a line, not a fixed one."
                    : $"This node has no {pinName}. It has: {List(definition.Parameters.Where(entry => !entry.Hidden).Select(entry => Pins().ValueText(entry.Id)).Union(Pins().Inputs).Concat(Pins().Items))}.");
            if (value.Kind == LiteralKind.Choice)
            {
                if (parameter is null || !GraphEnumDefinition.TryGetTypeId(parameter.Type, out _)) throw LineParser.Error(value.Column, $"{pinName} is no choice.");
                Add(ReadChoice(parameter, value.Json, value.Column), value.Column);
                continue;
            }
            if (value is { Kind: LiteralKind.Text, Type: null } && EffectCalls.IsRenderer(definition, parameterId) && JsonSerializer.Deserialize<string>(value.Json) is { } renderer && !IsRendererId(renderer))
            {
                var found = EffectCalls.RendererId(renderer) ??
                    throw LineParser.Error(value.Column, $"There is no renderer '{renderer}'. There are: {EffectCalls.RendererList}.");
                Add(new(parameterId, "string", JsonSerializer.SerializeToElement(found)), value.Column);
                continue;
            }
            // A calculation takes a number or a vector, whatever its own type is.
            var type = value.Type ?? TypeOf(value, parameter?.Type) ?? (line.Form == LineForm.Infix && value.Kind is LiteralKind.Number or LiteralKind.Tuple ? TypeOf(value, null) : null)
                ?? throw LineParser.Error(value.Column, $"{pinName} takes {Say(parameter!.Type)}, not {Say(TypeOf(value, null)!)}.");
            if (value.Type is not null && TypeOf(value, value.Type) is null) throw LineParser.Error(value.Column, $"This is no {value.Type}.");
            Add(new(parameterId, type, Element(value.Json)), value.Column);
        }
        if (allowData)
        {
            foreach (var (valueName, _) in values)
                if (!used.Contains(valueName)) throw LineParser.Error(line.WordColumn, $"The data of this line has a value for {valueName}, which the line does not name ('{valueName}: @').");
            foreach (var (heldName, _) in held)
                if (!used.Contains("held " + heldName)) throw LineParser.Error(line.WordColumn, $"The data of this line holds a value for {heldName}, but no wire ends there.");
        }
        IReadOnlyList<NodeParameterSnapshot> given = parameters;
        if (EffectCalls.IsRenderer(definition, RenderGraphSchema.RendererTypeParameter)) given = EffectForm.WithRenderer(given, ownerRenderer);
        if (definition is not null && EffectForm.IsLinked(definition.Kind) && linkId is not null) given = EffectForm.WithLink(given, linkId);
        var made = new GraphNodeSnapshot(id, kind, name, 0, 0, definition?.PortType ?? "Float", definition?.PortCategory ?? GraphPortCategory.Parameter,
            ChildGraph: child, Parameters: given);
        var rest = allowData && data is not null
            ? new JsonObject(data.Where(pair => pair.Key is not ("values" or "held")).Select(pair => new KeyValuePair<string, JsonNode?>(pair.Key, pair.Value?.DeepClone())))
            : [];
        if (rest.Count > 0)
        {
            foreach (var reserved in new[] { "Id", "Kind", "Name", "X", "Y", "ChildGraph", "Parameters" })
                if (rest.ContainsKey(reserved)) throw LineParser.Error(line.WordColumn, $"The data of this line has {reserved}, which stands in the code.");
            addKeyIds(rest, 0);
            foreach (var item in rest["GroupOverrides"] as JsonArray ?? [])
                foreach (var component in item?["Components"] as JsonArray ?? []) addKeyIds(component, 0);
            rest["Id"] = made.Id.ToString("D");
            rest["Kind"] = made.Kind.Value;
            rest["Name"] = made.Name;
            (rest["X"], rest["Y"]) = (0, 0);
            if (!rest.ContainsKey("PortType")) rest["PortType"] = made.PortType;
            if (!rest.ContainsKey("PortCategory")) rest["PortCategory"] = made.PortCategory.ToString();
            try { made = rest.Deserialize<GraphNodeSnapshot>(Options)! with { ChildGraph = made.ChildGraph, Parameters = made.Parameters }; }
            catch (Exception error) when (error is JsonException or InvalidOperationException or FormatException or InvalidDataException)
            {
                throw LineParser.Error(line.WordColumn, $"The data of this line cannot be read: {error.Message}");
            }
        }
        if (overrides.Count > 0) made = made with { GroupOverrides = overrides };
        if (made.Kind == GraphNodeKind.FloatFCurve && made.Curve is null) throw LineParser.Error(line.WordColumn, "The curve of this line is missing in its data.");
        return made;
    }

    internal static NodeParameterSnapshot ReadChoice(NodeParameterDefinition parameter, string name, int column)
    {
        if (name.StartsWith('#'))
            return int.TryParse(name.AsSpan(1), System.Globalization.CultureInfo.InvariantCulture, out var number) ? new(parameter.Id, parameter.Type, JsonSerializer.SerializeToElement(number))
                : throw LineParser.Error(column, "The number of a choice is a whole one.");
        var values = GraphEnumDefinition.TryGetTypeId(parameter.Type, out var id) && GraphEnumDefinition.All.TryGetValue(id, out var definition) ? definition.Values : [];
        return values.FirstOrDefault(item => item.Name == name) is { } value ? new(parameter.Id, parameter.Type, JsonSerializer.SerializeToElement(value.Value))
            : throw LineParser.Error(column, $"There is no choice '{name}' for {Words.Pin(parameter.Id)}. There are: {List(values.Select(item => item.Name))}.");
    }

    internal static string? ResolveLineInput(NodePins pins, LineForm form, LineArgument argument, int index, bool allowPinIdNote, out string? note)
    {
        note = null;
        if (argument.Pin is not { } name)
        {
            if (form == LineForm.Output) return null;
            if (form == LineForm.Named) return NamedValues.In;
            if (pins.Definition?.InputPorts is null)
                return index == 0 ? null : throw LineParser.Error(argument.Column, "This node has one pin without a name.");
            name = pins.Positional(index)!;
            if (pins.Input(name) is null && !pins.Open) throw LineParser.Error(argument.Column, $"This value needs the name of its pin. There are: {List(pins.Inputs)}.");
        }
        if (pins.Definition is null || pins.Open || name == "``") return Words.Raw(name);
        if (pins.Input(name) is { } input) return input;
        var missing = $"This node has no pin {name}. It has: {List(pins.Inputs)}.";
        if (!allowPinIdNote || !NodePins.IsId(name)) throw LineParser.Error(argument.Column, missing);
        note = missing + " The wire is kept.";
        return Words.Raw(name);
    }

    internal static string? ResolveLineOutput(NodePins sourcePins, bool sourceClosed, WireOperand value, bool signal, bool any, bool allowPinIdNote, out string? note)
    {
        note = null;
        if (value.Pin is null)
        {
            if (sourcePins.First(signal, out var first) || any && sourcePins.First(!signal, out first)) return first;
            throw LineParser.Error(value.Column, signal ? $"'{value.Name}' gives no Signal." : $"'{value.Name}' gives no value.");
        }
        if (sourceClosed) return value.Pin; // word for word, as nobody knows what they mean
        if (sourcePins.Definition is null || value.Pin == "``") return Words.Raw(value.Pin);
        if (sourcePins.Output(value.Pin) is { } output) return output;
        var missing = $"'{value.Name}' has no output {value.Pin}. It has: {List(sourcePins.Outputs)}.";
        if (!allowPinIdNote || !NodePins.IsId(value.Pin)) throw LineParser.Error(value.Column, missing);
        note = missing + " The wire is kept.";
        return Words.Raw(value.Pin);
    }

    internal static string? WireTypeProblem(IReadOnlyDictionary<Guid, GraphNodeDefinition> resolved, IEnumerable<GraphNodeSnapshot> level, GraphNodeSnapshot source,
        GraphNodeSnapshot target, GraphConnectionSnapshot wire, string? said = null)
    {
        var gives = resolved[source.Id].GetOutputPortType(wire.SourcePortId);
        var takes = resolved[target.Id].GetInputPortType(wire.TargetPortId);
        if (gives is null || takes is null || WireTypes.Fits(gives, takes, target.Kind, target.IsPolymorphic, wire.TargetPortId, picture: false) ||
            WireTypes.Fits(gives, takes, target.Kind, target.IsPolymorphic, wire.TargetPortId, PictureGroups.IsPicture(level))) return null;
        return $"This pin takes {GraphNodeDefinition.DisplayPortType(takes)}, and '{said ?? source.Name}' gives {GraphNodeDefinition.DisplayPortType(gives)}.";
    }
}
