using System.ComponentModel;
using System.Text.Json;
using LiberaFx.ViewModels.Graph;
using ModelContextProtocol.Server;

namespace LiberaFx.Services.Mcp;

// #289 (docs/design/instance-tags-and-time.md): the effect's game tags. An edit is one undo step.
[McpServerToolType]
public sealed class GameTagsMcpTools
{
    private static readonly JsonSerializerOptions JsonOptions = new(JsonSerializerDefaults.Web);

    [McpServerTool(Name = "libera_game_tags", Destructive = false, OpenWorld = false)]
    [Description("Read or set the active effect's game tags (effect root only, undoable), by which the game hides, freezes, stops or lists running effects. They are not the effect tags of World Fields. tags: comma or newline separated, empty clears, at most 64; omit to read. In the help: how a query matches and what a stop does.")]
    [McpToolHelp("Read or set the active effect's game tags (effect root only): the team's game rules, kept apart from the effect tags of World Fields (the Field Graph's tags), which they never mix with. Free text with no list (the team keeps its own list; the game may store them as enums, hashes or its engine's tags); trimmed, empty ones dropped, each kept once, at most 64, each at most 255 bytes. \"Battle.Enemy\" also answers a game query for \"Battle\". At run time an instance's game tags are these plus the ones the game gives when it plays the effect; the game's shared effect world can then hide (simulation goes on), hide and freeze, show, or stop every instance a query matches (any of the tags by default, or all; with exclude tags), and list them. Stop takes an optional Signal name: an effect with an input Signal of that name (Game I/O, without a value) receives it once and decides how to end (fade out, or nothing); any other effect, or an empty name, ends at once. LIBERA FX makes no game judgment. Omit tags to read; pass tags (comma or newline separated; empty clears) to set (undoable).")]
    public static async Task<string> GameTags(ActiveGraphProvider graphs,
        [Description("The game tags, comma or newline separated; an empty string clears them; omit to read.")] string? tags = null) =>
        await ChatMcpExecution.InvokeAsync(() =>
        {
            var graph = graphs.Graph;
            if (tags is not null) graph.SetRootGameTags(Models.Graph.GameTags.Parse(tags));
            return JsonSerializer.Serialize(new { tags = graph.GameTags ?? [] }, JsonOptions);
        });
}
