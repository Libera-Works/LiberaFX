using System.Text;
using System.Text.Encodings.Web;
using System.Text.Json;
using System.Text.Json.Nodes;

namespace LiberaFx.Converter.Language;

/// <summary>One graph of an effect as text (#395, docs/design/effect-ir.md section 1.1). Everything is found by the name of a line.</summary>
public sealed class EffectGraphText
{
    /// <summary>What counts for the result: one node is one line.</summary>
    public List<string> Code { get; init; } = [];
    /// <summary>Where the cards stand, and their titles. Nothing in it changes what the effect does.</summary>
    public JsonObject Layout { get; init; } = [];
    /// <summary>The comment cards, which are no lines.</summary>
    public JsonArray Comments { get; init; } = [];
    /// <summary>What is no calculation: curves, links to modules, long texts, tables. A line says <c>pin: @</c> for a value that stands here.</summary>
    public JsonObject Data { get; init; } = [];
    /// <summary>The settings of the graph itself (not of the outermost one: <see cref="EffectFile.Settings"/>).</summary>
    public JsonObject Settings { get; init; } = [];
    /// <summary>The ids of nodes that do not follow from the path of their line (name of the line → id).</summary>
    public Dictionary<string, Guid> Ids { get; init; } = new(StringComparer.Ordinal);
    /// <summary>The ids by which renderers find particle parameters (name of the line → id).</summary>
    public Dictionary<string, Guid> Links { get; init; } = new(StringComparer.Ordinal);
    /// <summary>Members that this version does not know.</summary>
    public JsonObject Rest { get; init; } = [];
}

/// <summary>An effect as text: its graphs by their paths, and the JSON beside them.</summary>
public sealed class EffectFile
{
    public const string Main = "main";
    public Guid? AssetId { get; set; }
    public JsonObject Settings { get; set; } = [];
    public Dictionary<string, EffectGraphText> Graphs { get; } = new(StringComparer.Ordinal);
    /// <summary>A module of a library: its name, its revision and whether it is locked. Null for a project.</summary>
    public JsonObject? Module { get; set; }
    /// <summary>What the project needs besides itself.</summary>
    public JsonNode? Dependencies { get; set; }
    /// <summary>The Undo history. It stands last, as it is long and nobody reads it.</summary>
    public JsonNode? History { get; set; }
    /// <summary>Members that this version does not know.</summary>
    public JsonObject Rest { get; set; } = [];

    /// <summary>False for a file of the form before this one, which said <c>FormatVersion</c>. The conversion reads that one.</summary>
    public static bool Is(ReadOnlySpan<byte> file)
    {
        var reader = new Utf8JsonReader(WithoutMark(file), new JsonReaderOptions { MaxDepth = 256 });
        try
        {
            if (!reader.Read() || reader.TokenType != JsonTokenType.StartObject) return true;
            while (reader.Read() && reader.TokenType == JsonTokenType.PropertyName)
            {
                if (reader.ValueTextEquals("format"u8)) return true;
                if (reader.ValueTextEquals("FormatVersion"u8)) return false;
                reader.Skip();
            }
        }
        catch (JsonException) { } // damaged: Read says where
        return true;
    }

    private static ReadOnlySpan<byte> WithoutMark(ReadOnlySpan<byte> file) => file.StartsWith("\uFEFF"u8) ? file[3..] : file;

    /// <summary>The path of the graph inside a line, and of a line, from which its id follows.</summary>
    public static string Path(string graph, string line)
    {
        var name = line.Replace("~", "~0", StringComparison.Ordinal).Replace("/", "~1", StringComparison.Ordinal);
        return graph == Main ? name : graph + "/" + name;
    }

    private static readonly JsonSerializerOptions Plain = new() { Encoder = JavaScriptEncoder.UnsafeRelaxedJsonEscaping, MaxDepth = 256 };

    /// <summary>The same file always gives the same text.</summary>
    public string Write()
    {
        var root = new JsonObject { ["format"] = 1 };
        if (Module is not null) root["module"] = Module.DeepClone();
        if (AssetId is { } id) root["assetId"] = id.ToString("D");
        if (Settings.Count > 0) root["settings"] = Settings.DeepClone();
        var graphs = new JsonObject();
        foreach (var (path, graph) in Graphs)
        {
            var item = new JsonObject { ["code"] = new JsonArray([.. graph.Code.Select(line => (JsonNode?)JsonValue.Create(line))]) };
            void Add(string name, JsonNode node, int count)
            {
                if (count > 0) item[name] = node.DeepClone();
            }
            Add("settings", graph.Settings, graph.Settings.Count);
            Add("data", graph.Data, graph.Data.Count);
            Add("layout", graph.Layout, graph.Layout.Count);
            Add("comments", graph.Comments, graph.Comments.Count);
            Add("ids", Table(graph.Ids), graph.Ids.Count);
            Add("links", Table(graph.Links), graph.Links.Count);
            foreach (var (name, value) in graph.Rest) item[name] = value?.DeepClone();
            graphs[path] = item;
        }
        root["graphs"] = graphs;
        if (Dependencies is not null) root["dependencies"] = Dependencies.DeepClone();
        foreach (var (name, value) in Rest) root[name] = value?.DeepClone();
        if (History is not null) root["history"] = History.DeepClone();
        var text = new StringBuilder();
        Write(text, root, 0);
        return text.Append('\n').ToString();
    }

    private static JsonObject Table(Dictionary<string, Guid> ids) => new(ids.Select(pair => new KeyValuePair<string, JsonNode?>(pair.Key, pair.Value.ToString("D"))));

    private static void Write(StringBuilder text, JsonNode? node, int depth)
    {
        const int width = 160;
        // The file, a graph and the parts of a graph are never on one line; each line of code always has its own.
        var flat = depth < 4 && node is JsonObject { Count: > 0 } or JsonArray { Count: > 0 } ? "" : node is null ? "null" : node.ToJsonString(Plain);
        var open = depth < 4 || flat.Length > width;
        if (open && node is JsonObject { Count: > 0 } members)
        {
            text.Append('{');
            var first = true;
            foreach (var (name, value) in members)
            {
                Indent(text, depth + 1, ref first);
                text.Append(JsonSerializer.Serialize(name, Plain)).Append(": ");
                Write(text, value, depth + 1);
            }
            Close(text, depth, '}');
        }
        else if (open && node is JsonArray { Count: > 0 } items && items.Any(item => item is not JsonValue value || value.GetValueKind() != JsonValueKind.Number))
        {
            text.Append('[');
            var first = true;
            foreach (var value in items)
            {
                Indent(text, depth + 1, ref first);
                Write(text, value, depth + 1);
            }
            Close(text, depth, ']');
        }
        else text.Append(flat.Length > 0 ? flat : node!.ToJsonString(Plain));
    }

    private static void Indent(StringBuilder text, int depth, ref bool first)
    {
        if (!first) text.Append(',');
        first = false;
        text.Append('\n').Append(' ', depth * 2);
    }

    private static void Close(StringBuilder text, int depth, char sign) => text.Append('\n').Append(' ', depth * 2).Append(sign);

    /// <summary>Reads the JSON around the code. Throws InvalidDataException, with line and column or the name of the member, when it is damaged: what
    /// is no code is not guessed.</summary>
    public static EffectFile Read(string json) => Read(Encoding.UTF8.GetBytes(json));

    public static EffectFile Read(ReadOnlySpan<byte> json)
    {
        json = WithoutMark(json);
        JsonObject root;
        try
        {
            root = JsonNode.Parse(json, documentOptions: new() { MaxDepth = 256, AllowDuplicateProperties = false }) as JsonObject ??
                throw new InvalidDataException("The effect is no JSON object.");
        }
        catch (JsonException error)
        {
            if (Conflict(json) is > 0 and var line)
                throw new InvalidDataException($"Two versions of this file were merged, and the conflict in line {line} is not solved. Keep one side there and delete the lines with <<<<<<<, ======= and >>>>>>>.", error);
            throw new InvalidDataException($"The effect is no whole JSON: line {error.LineNumber + 1}, column {error.BytePositionInLine + 1}. {error.Message}", error);
        }
        if (Take(root, "format") is not JsonValue format || !format.TryGetValue(out int version)) throw new InvalidDataException("The effect does not say its format.");
        if (version != 1) throw new InvalidDataException($"The effect has format {version}; this version of LIBERA FX reads format 1.");
        var file = new EffectFile();
        if (Take(root, "assetId") is { } asset) file.AssetId = Id(asset, "assetId");
        file.Module = Member<JsonObject>(root, "module", "");
        file.Dependencies = Take(root, "dependencies");
        file.History = Take(root, "history");
        file.Settings = Member<JsonObject>(root, "settings", "") ?? [];
        var graphs = Member<JsonObject>(root, "graphs", "") ?? throw new InvalidDataException("The effect has no graphs.");
        foreach (var (path, value) in graphs)
        {
            var where = $"graphs/{path}/";
            var item = value as JsonObject ?? throw new InvalidDataException($"graphs/{path} is no object.");
            item = (JsonObject)item.DeepClone();
            var code = Member<JsonArray>(item, "code", where) ?? throw new InvalidDataException($"{where}code is missing.");
            file.Graphs.Add(path, new()
            {
                Code = [.. code.Select((line, index) => line is JsonValue text && text.TryGetValue(out string? words) ? words
                    : throw new InvalidDataException($"{where}code: line {index + 1} is no text."))],
                Settings = Member<JsonObject>(item, "settings", where) ?? [], Data = Member<JsonObject>(item, "data", where) ?? [],
                Layout = Member<JsonObject>(item, "layout", where) ?? [], Comments = Member<JsonArray>(item, "comments", where) ?? [],
                Ids = Table(item, "ids", where), Links = Table(item, "links", where), Rest = item
            });
        }
        file.Rest = root;
        return file;
    }

    private static Dictionary<string, Guid> Table(JsonObject from, string name, string where) =>
        (Member<JsonObject>(from, name, where) ?? []).ToDictionary(pair => pair.Key, pair => Id(pair.Value, $"{where}{name}/{pair.Key}"), StringComparer.Ordinal);

    /// <summary>The first line with a mark that Git leaves in a file, or 0.</summary>
    private static int Conflict(ReadOnlySpan<byte> file)
    {
        var line = 0;
        foreach (var range in file.Split((byte)'\n'))
        {
            line++;
            if (file[range].StartsWith("<<<<<<< "u8) || file[range].StartsWith("======="u8) || file[range].StartsWith(">>>>>>> "u8)) return line;
        }
        return 0;
    }

    private static JsonNode? Take(JsonObject from, string name)
    {
        if (!from.TryGetPropertyValue(name, out var value)) return null;
        from.Remove(name);
        return value;
    }

    private static T? Member<T>(JsonObject from, string name, string where) where T : JsonNode =>
        Take(from, name) switch { null => null, T value => value, _ => throw new InvalidDataException($"{where}{name} is no {(typeof(T) == typeof(JsonArray) ? "list" : "object")}.") };

    private static Guid Id(JsonNode? value, string where) => value is JsonValue text && text.TryGetValue(out string? words) && Guid.TryParseExact(words, "D", out var id) &&
        id != Guid.Empty ? id : throw new InvalidDataException($"{where} is no id.");
}
