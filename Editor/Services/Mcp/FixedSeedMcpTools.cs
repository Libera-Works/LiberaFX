using System.ComponentModel;
using System.Text.Json;
using LiberaFx.ViewModels.Graph;
using ModelContextProtocol.Server;

namespace LiberaFx.Services.Mcp;

// #213 (docs/design/shared-random.md, "Instance seeds"): the effect's Fixed Seed. An edit is one undo step.
[McpServerToolType]
public sealed class FixedSeedMcpTools
{
    private static readonly JsonSerializerOptions JsonOptions = new(JsonSerializerDefaults.Web);

    [McpServerTool(Name = "libera_fixed_seed", Destructive = false, OpenWorld = false)]
    [Description("Read or set the active effect's Fixed Seed (effect root only). Off (default): each instance gets its own instance seed (the game's seed for a placed effect, a per-spawn seed for spawned effects), so instances vary; the same instance seed always gives the same result, and CPU and GPU particles draw the same random numbers for it. On: every instance uses this seed, for demos and comparisons. Omit both to read; pass enabled=false to turn it off, or seed (0 to 4294967295) to turn it on with that value (undoable).")]
    public static async Task<string> FixedSeed(ActiveGraphProvider graphs,
        [Description("false turns the Fixed Seed off; omit to keep.")] bool? enabled = null,
        [Description("The fixed instance seed (turns it on); omit to keep.")] uint? seed = null) =>
        await ChatMcpExecution.InvokeAsync(() =>
        {
            var graph = graphs.Graph;
            if (enabled == false) graph.SetRootFixedSeed(null);
            else if (seed is not null) graph.SetRootFixedSeed(seed);
            else if (enabled == true && graph.FixedSeed is null) graph.SetRootFixedSeed(0);
            return JsonSerializer.Serialize(new { enabled = graph.FixedSeed is not null, seed = graph.FixedSeed ?? 0 }, JsonOptions);
        });
}
