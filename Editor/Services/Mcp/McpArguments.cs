using System.Text.Json;
using ModelContextProtocol;
using ModelContextProtocol.Protocol;
using ModelContextProtocol.Server;

namespace LiberaFx.Services.Mcp;

/// <summary>
/// Checks the arguments of every tool call against the tool's own schema, before the tool runs. The server library ignores an
/// argument that it does not know and answers a missing or unreadable one without a reason; an AI cannot repair a call with that.
/// </summary>
public static class McpArguments
{
    private const int MaxDepth = 16;

    // Words that callers use for the same thing. Names that look alike need no entry.
    private static readonly string[][] SameMeaning =
    [
        ["query", "search", "text", "filter", "keyword", "keywords", "term", "terms", "words", "q"],
        ["path", "file", "filename", "destination", "output"],
        ["nodeId", "id", "node", "guid"],
        ["kind", "type", "nodeType"],
        ["style", "sample", "name"],
        ["parameterId", "parameter", "property", "key"],
        ["limit", "count", "max", "pageSize"],
        ["times", "time", "seconds"]
    ];

    public static McpRequestHandler<CallToolRequestParams, CallToolResult> Filter(McpRequestHandler<CallToolRequestParams, CallToolResult> next) =>
        async (request, cancellation) =>
        {
            if (request.MatchedPrimitive is McpServerTool tool)
                Check(tool.ProtocolTool.InputSchema, request.Params?.Arguments);
            try { return await next(request, cancellation); }
            catch (JsonException ex) { throw new McpException("A JSON value could not be read: " + ex.Message, ex); } // for example a number too large for its type
            // The library shows the text of an McpException only. These say why the editor refuses an edit; a tool that forgets to pass one on still answers with it.
            catch (Exception ex) when (ex is ArgumentException or InvalidOperationException or InvalidDataException or NotSupportedException or
                KeyNotFoundException or IOException or UnauthorizedAccessException)
            { throw new McpException(ex is ArgumentException { ParamName: { } name } ? ex.Message.Replace($" (Parameter '{name}')", "") : ex.Message, ex); }
        };

    /// <summary>Throws with every fault of the call at once. A null for an optional argument counts as left out.</summary>
    internal static void Check(JsonElement schema, IDictionary<string, JsonElement>? arguments)
    {
        var known = Properties(schema);
        var required = Required(schema);
        arguments ??= new Dictionary<string, JsonElement>();
        foreach (var name in arguments.Where(item => item.Value.ValueKind == JsonValueKind.Null && !required.Contains(item.Key) &&
            known.TryGetValue(item.Key, out var expected) && !Types(expected).Contains("null") && Types(expected).Length > 0).Select(item => item.Key).ToArray())
            arguments.Remove(name);

        var faults = new List<string>();
        CheckObject(schema, arguments.Select(item => (item.Key, item.Value)).ToArray(), "", StringComparer.Ordinal, faults, 0);
        if (faults.Count == 0) return;
        throw new McpException(string.Join(" ", faults) + " " + (known.Count == 0 ? "This tool takes no arguments."
            : "Arguments of this tool: " + string.Join(", ", known.Select(item =>
                $"{item.Key} ({Describe(item.Value)}{(required.Contains(item.Key) ? ", required" : "")})")) + "."));
    }

    private static void CheckObject(JsonElement schema, IReadOnlyList<(string Name, JsonElement Value)> given, string path, StringComparer comparer,
        List<string> faults, int depth)
    {
        var known = Properties(schema);
        if (known.Count == 0 && depth > 0) return; // a free object
        var missing = Required(schema).Where(name => !given.Any(item => comparer.Equals(item.Name, name))).ToArray();
        foreach (var (name, value) in given)
        {
            var match = known.Keys.FirstOrDefault(item => comparer.Equals(item, name));
            if (match is not null)
            {
                CheckValue(known[match], value, path + name, faults, depth);
                continue;
            }
            var free = known.Keys.Where(item => !given.Any(other => comparer.Equals(other.Name, item))).ToArray();
            var near = Nearest(name, free, missing);
            faults.Add($"Unknown argument '{path}{name}'." + (near is not null ? $" Did you mean '{near}'?" : "") +
                (near is null && depth > 0 ? $" Known here: {string.Join(", ", known.Keys)}." : ""));
        }
        foreach (var name in missing)
            faults.Add($"Missing argument '{path}{name}': expected {Describe(known.TryGetValue(name, out var expected) ? expected : default)}.");
    }

    private static void CheckValue(JsonElement schema, JsonElement value, string path, List<string> faults, int depth)
    {
        var types = Types(schema);
        if (types.Length > 0 && !types.Any(type => Fits(type, value)))
        {
            faults.Add($"Argument '{path}' must be {Describe(schema)}, but is {Shown(value)}.");
            return;
        }
        if (depth >= MaxDepth) return;
        if (value.ValueKind == JsonValueKind.Array && schema.TryGetProperty("items", out var items))
        {
            var index = 0;
            foreach (var item in value.EnumerateArray()) CheckValue(items, item, $"{path}[{index++}]", faults, depth + 1);
        }
        // Inside an object the reader takes names in any case.
        else if (value.ValueKind == JsonValueKind.Object && types.Contains("object"))
            CheckObject(schema, value.EnumerateObject().Select(item => (item.Name, item.Value)).ToArray(), path + ".", StringComparer.OrdinalIgnoreCase, faults, depth + 1);
    }

    // As lenient as the reader behind it: a number may come as text.
    private static bool Fits(string type, JsonElement value) => type switch
    {
        "null" => value.ValueKind == JsonValueKind.Null,
        "string" => value.ValueKind == JsonValueKind.String,
        "boolean" => value.ValueKind is JsonValueKind.True or JsonValueKind.False,
        "array" => value.ValueKind == JsonValueKind.Array,
        "object" => value.ValueKind == JsonValueKind.Object,
        "integer" => value.ValueKind == JsonValueKind.Number ? value.TryGetInt64(out _) || value.TryGetUInt64(out _)
            : value.ValueKind == JsonValueKind.String && long.TryParse(value.GetString(), System.Globalization.NumberStyles.AllowLeadingSign,
                System.Globalization.CultureInfo.InvariantCulture, out _),
        "number" => value.ValueKind == JsonValueKind.Number || value.ValueKind == JsonValueKind.String &&
            double.TryParse(value.GetString(), System.Globalization.NumberStyles.Float, System.Globalization.CultureInfo.InvariantCulture, out _),
        _ => true
    };

    private static string? Nearest(string name, IReadOnlyList<string> free, IReadOnlyList<string> missing)
    {
        // A missing required argument is the likelier one when several are equally near.
        var candidates = free.OrderBy(item => missing.Contains(item) ? 0 : 1).ToArray();
        string Plain(string text) => text.Replace("_", "").Replace("-", "").ToLowerInvariant();
        var plain = Plain(name);
        var spelled = candidates.Select(item => (Item: item, Distance: Distance(plain, Plain(item))))
            .Where(item => item.Distance <= Math.Min(plain.Length, item.Item.Length) / 3).OrderBy(item => item.Distance).FirstOrDefault().Item;
        if (spelled is not null) return spelled;
        var meanings = SameMeaning.Where(group => group.Any(word => Plain(word) == plain)).ToArray();
        return candidates.FirstOrDefault(item => meanings.Any(group => group.Any(word => Plain(word) == Plain(item)))) ??
            (plain.Length < 3 ? null : candidates.FirstOrDefault(item => Plain(item).Contains(plain) || Plain(item).Length >= 3 && plain.Contains(Plain(item))));
    }

    // Levenshtein.
    private static int Distance(string a, string b)
    {
        var row = Enumerable.Range(0, b.Length + 1).ToArray();
        for (var i = 1; i <= a.Length; i++)
        {
            var corner = row[0];
            row[0] = i;
            for (var j = 1; j <= b.Length; j++)
            {
                var above = row[j];
                row[j] = Math.Min(Math.Min(row[j] + 1, row[j - 1] + 1), corner + (a[i - 1] == b[j - 1] ? 0 : 1));
                corner = above;
            }
        }
        return row[b.Length];
    }

    private static Dictionary<string, JsonElement> Properties(JsonElement schema) =>
        schema.ValueKind == JsonValueKind.Object && schema.TryGetProperty("properties", out var properties)
            ? properties.EnumerateObject().ToDictionary(item => item.Name, item => item.Value, StringComparer.Ordinal) : [];

    private static HashSet<string> Required(JsonElement schema) =>
        schema.ValueKind == JsonValueKind.Object && schema.TryGetProperty("required", out var required)
            ? required.EnumerateArray().Select(item => item.GetString()!).ToHashSet(StringComparer.Ordinal) : [];

    private static string[] Types(JsonElement schema) =>
        schema.ValueKind != JsonValueKind.Object || !schema.TryGetProperty("type", out var type) ? []
            : type.ValueKind == JsonValueKind.String ? [type.GetString()!] : type.EnumerateArray().Select(item => item.GetString()!).ToArray();

    private static string Describe(JsonElement schema)
    {
        var types = Types(schema).Where(type => type != "null").ToArray();
        if (types.Length == 0) return "a JSON value";
        return string.Join(" or ", types.Select(type => type switch
        {
            "integer" => "a whole number",
            "number" => "a number",
            "boolean" => "true or false",
            "string" => "text",
            "array" => schema.TryGetProperty("items", out var items) && Types(items).Any(item => item != "null")
                ? "a list, each item " + Describe(items) : "a list",
            "object" => Properties(schema) is { Count: > 0 } properties ? $"an object with {string.Join(", ", properties.Keys)}" : "an object",
            _ => type
        }));
    }

    private static string Shown(JsonElement value)
    {
        var text = value.GetRawText();
        return value.ValueKind switch
        {
            JsonValueKind.Null => "null",
            JsonValueKind.Array => "a list",
            JsonValueKind.Object => "an object",
            JsonValueKind.String => "the text " + (text.Length > 60 ? text[..60] + "...\"" : text),
            _ => text.Length > 60 ? text[..60] + "..." : text
        };
    }
}
