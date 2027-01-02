using System.ComponentModel;
using System.Text.Json;
using LiberaFx.Models.Graph;
using LiberaFx.ViewModels.Graph;
using ModelContextProtocol;
using ModelContextProtocol.Server;

namespace LiberaFx.Services.Mcp;

// #416 (docs/design/game-seed.md): the effect's Use Seed. An edit is one undo step.
[McpServerToolType]
public sealed class SeedMcpTools
{
    private static readonly JsonSerializerOptions JsonOptions = new(JsonSerializerDefaults.Web);

    [McpServerTool(Name = "libera_seed", Destructive = false, OpenWorld = false)]
    [Description("Read or set where the active effect's random numbers start (effect root only, undoable). from: 'fixed' (default; seed gives another look), 'shared' (the next seed of the running game) or 'trulyRandom'. Omit both to read; seed alone sets 'fixed'. A Particle, a Spawnable Group, an Effect node and a Random node have a choice of their own: parameter seedFrom.")]
    [McpToolHelp("Read or set where the active effect's random numbers start from (effect root only, undoable). from 'fixed' (default, seed 0; Use Seed in the editor): every play looks the same, another seed gives another look. 'shared': each play takes the next seed of the running game, so the game can repeat its looks; for effects that should vary. 'trulyRandom': another look at every play. A placed effect can set its own seed instead. CPU and GPU particles draw the same numbers. One CPU or GPU Particle can differ with its own parameter seedFrom (0 the effect's seed, 1 always the same, 2 truly random at every play). Omit both to read; seed alone sets 'fixed'.")]
    public static async Task<string> Seed(ActiveGraphProvider graphs,
        [Description("'fixed', 'shared' or 'trulyRandom'; omit to keep.")] string? from = null,
        [Description("The number, 0 to 4294967295 (only with 'fixed').")] uint? seed = null) =>
        await ChatMcpExecution.InvokeAsync(() =>
        {
            var graph = graphs.Graph;
            if (from is not null || seed is not null)
            {
                var source = SeedSource.Fixed;
                if (from is not null && !(from.All(char.IsAsciiLetter) && Enum.TryParse(from, true, out source)))
                    throw new McpException("from is 'fixed', 'shared' or 'trulyRandom'.");
                if (source != SeedSource.Fixed && seed is not null) throw new McpException("Only 'fixed' has a seed.");
                graph.SetRootSeed(new(source, seed ?? (graph.Seed.Source == source ? graph.Seed.Number : 0)));
            }
            return JsonSerializer.Serialize(new { from = JsonNamingPolicy.CamelCase.ConvertName(graph.Seed.Source.ToString()), seed = graph.Seed.Number }, JsonOptions);
        });
}
