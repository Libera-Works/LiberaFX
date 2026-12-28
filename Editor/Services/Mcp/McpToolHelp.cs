using System.ComponentModel;
using System.Reflection;
using System.Text.Json;
using System.Text.Json.Nodes;
using ModelContextProtocol;
using ModelContextProtocol.Protocol;
using ModelContextProtocol.Server;

namespace LiberaFx.Services.Mcp;

/// <summary>
/// #466: the whole text about a tool. A client reads tools/list at the start of every conversation, so the list has only what is
/// needed to choose the tool and to call it in the usual way; libera_tool_help gives this text.
/// </summary>
[AttributeUsage(AttributeTargets.Method)]
public sealed class McpToolHelpAttribute(string text) : Attribute
{
    public string Text { get; } = text;
}

[McpServerToolType]
public static class McpToolHelp
{
    /// <summary>A longer description belongs in the help.</summary>
    public const int LongestDescription = 700;
    private const string Pointer = " Help: libera_tool_help.";

    private static readonly Lazy<IReadOnlyDictionary<string, (string Short, string? Help)>> Tools = new(() =>
        typeof(McpToolHelp).Assembly.GetTypes().SelectMany(type => type.GetMethods(
                BindingFlags.Public | BindingFlags.NonPublic | BindingFlags.Static | BindingFlags.Instance | BindingFlags.DeclaredOnly))
            .Where(method => method.GetCustomAttribute<McpServerToolAttribute>()?.Name is not null)
            .ToDictionary(method => method.GetCustomAttribute<McpServerToolAttribute>()!.Name!,
                method => (method.GetCustomAttribute<DescriptionAttribute>()?.Description ?? "", method.GetCustomAttribute<McpToolHelpAttribute>()?.Text),
                StringComparer.Ordinal));

    [McpServerTool(Name = "libera_tool_help", ReadOnly = true, OpenWorld = false)]
    [Description("The whole text about one tool of this editor: tool is its name. The descriptions in tools/list are short; one that names a help has more here: every value, limit and special case. Read it before you use a tool in a way that its description does not explain.")]
    public static string Help([Description("Name of the tool, for example libera_quality_lod.")] string tool)
    {
        if (Tools.Value.TryGetValue(tool.Trim(), out var known)) return known.Help ?? known.Short;
        var words = tool.Split('_', StringSplitOptions.RemoveEmptyEntries).Where(word => word is not "libera" and not "graph").ToArray();
        var near = Tools.Value.Keys.Where(name => words.Any(word => name.Contains(word, StringComparison.OrdinalIgnoreCase))).Order(StringComparer.Ordinal).Take(12).ToArray();
        throw new McpException($"There is no tool '{tool}'." + (near.Length > 0 ? " Similar: " + string.Join(", ", near) + "." : ""));
    }

    /// <summary>Makes tools/list smaller without a loss: says which tools have a help, and leaves out what a schema says by itself.</summary>
    internal static McpRequestHandler<ListToolsRequestParams, ListToolsResult> Filter(McpRequestHandler<ListToolsRequestParams, ListToolsResult> next) =>
        async (request, cancellation) =>
        {
            var result = await next(request, cancellation);
            result.Tools = [.. result.Tools.Select(Listed)];
            return result;
        };

    // A copy: the arguments of a call are checked against the tool's own schema (McpArguments).
    private static Tool Listed(Tool tool)
    {
        var copy = JsonSerializer.Deserialize<Tool>(JsonSerializer.SerializeToUtf8Bytes(tool, McpJsonUtilities.DefaultOptions), McpJsonUtilities.DefaultOptions)!;
        if (Tools.Value.TryGetValue(tool.Name, out var known) && known.Help is not null) copy.Description += Pointer;
        var schema = JsonNode.Parse(tool.InputSchema.GetRawText())!;
        Shorten(schema);
        copy.InputSchema = JsonSerializer.SerializeToElement(schema);
        return copy;
    }

    // An argument that is not required may be left out; "default": null and a "null" beside its type say the same again.
    private static void Shorten(JsonNode? schema)
    {
        if (schema is not JsonObject node) return;
        if (node["properties"] is JsonObject properties)
        {
            var required = node["required"] is JsonArray names ? names.Select(name => name!.GetValue<string>()).ToHashSet(StringComparer.Ordinal) : [];
            foreach (var (name, value) in properties)
            {
                if (value is not JsonObject property) continue;
                if (!required.Contains(name))
                {
                    if (property.ContainsKey("default") && property["default"] is null) property.Remove("default");
                    if (property["type"] is JsonArray types && types.Select(type => type!.GetValue<string>()).Where(type => type != "null").ToArray() is [var only])
                        property["type"] = only;
                }
                Shorten(property);
            }
        }
        if (node["items"] is { } items) Shorten(items);
        if (node["additionalProperties"] is { } more) Shorten(more);
    }
}
