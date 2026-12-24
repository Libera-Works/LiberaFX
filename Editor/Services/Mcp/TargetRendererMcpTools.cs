using System.ComponentModel;
using System.Text.Json;
using LiberaFx.Models.Graph;
using LiberaFx.ViewModels.Main;
using ModelContextProtocol;
using ModelContextProtocol.Server;

namespace LiberaFx.Services.Mcp;

// #391 (docs/design/target-renderers.md): the renderers the project is made for, for AI clients.
[McpServerToolType]
public sealed class TargetRendererMcpTools
{
    private static readonly JsonSerializerOptions JsonOptions = new(JsonSerializerDefaults.Web);

    [McpServerTool(Name = "libera_target_renderers", Destructive = false, OpenWorld = false)]
    [Description("Read or choose the renderers the active project is made for. Omit renderers to read; pass the whole list to save it, or an empty string for none. Choose every renderer that may occur, on every platform and quality level: the editor then says what one of them cannot draw. In the help: the Feature Level (id=level) and the fields of the answer.")]
    [McpToolHelp("Read or choose the renderers the active project is made for (Settings > Project > Target Renderers, saved in its Project settings file). Not every renderer can draw everything. Choose every renderer that may occur, on every platform and quality level. Omit renderers to read; pass the whole list to save it, or an empty string for none (nothing is checked then). Each renderer has a Feature Level, 1 minimal, 2 reduced or 3 full (LIBERA FX's own scale, not the engine's feature level), which its engine definition gives and the project can change with id=level; it only groups renderers in the Quality and LOD table and says nothing about single features. Returns renderers: id (engine id/renderer id), name, used, featureLevel, defaultFeatureLevel (the definition's), installed (false: the project lists it, and no engine definition on this PC knows it; it stays until you leave it out), notChecked (the features of which nobody knows yet whether this renderer draws them) and features (each known one: is yes, limited or no, with then for a no: leftOut = the rest of the effect plays, effectDoesNotStart).")]
    public static async Task<string> Renderers(MainViewModel documents,
        [Description("Omit to read. The whole list of ids, comma-separated, as read returns them; \"\" for none. id=1, id=2 or id=3 also sets the Feature Level; without it a renderer keeps the one it has.")] string? renderers = null) =>
        await ChatMcpExecution.InvokeAsync(() =>
        {
            var profiles = documents.TeamProfiles;
            if (renderers is not null)
            {
                var list = new List<string>();
                var levels = new Dictionary<string, int>(StringComparer.Ordinal);
                foreach (var part in renderers.Split(',', StringSplitOptions.RemoveEmptyEntries | StringSplitOptions.TrimEntries))
                {
                    var pair = part.Split('=', 2, StringSplitOptions.TrimEntries);
                    list.Add(pair[0]);
                    if (pair.Length == 1) continue;
                    if (!int.TryParse(pair[1], out var level) || !LiberaFeatureLevels.IsValid(level)) throw new McpException($"'{part}': a Feature Level is 1 (minimal), 2 (reduced) or 3 (full).");
                    levels[pair[0]] = level;
                }
                // An id that is not installed is refused as a slip of the pen, unless the project has it already.
                var known = TargetRenderers.Choices(profiles.Active.Settings.EffectiveTargetRenderers).Select(choice => choice.Id).ToArray();
                if (list.Except(known).ToArray() is { Length: > 0 } wrong)
                    throw new McpException($"Not a renderer: {string.Join(", ", wrong)}. Known: {string.Join(", ", known)}.");
                if (!profiles.SaveTargetRenderers(profiles.Active.Id, before =>
                        levels.Aggregate(TargetRenderers.With(before, list), (now, item) => TargetRenderers.WithFeatureLevel(now, item.Key, item.Value)))) throw new McpException(profiles.Status);
            }
            return JsonSerializer.Serialize(new
            {
                renderers = TargetRenderers.Choices(profiles.Active.Settings.EffectiveTargetRenderers).Select(choice => new
                {
                    id = choice.Id,
                    name = choice.Name,
                    used = choice.Used,
                    featureLevel = choice.LiberaFeatureLevel,
                    defaultFeatureLevel = choice.Renderer?.LiberaFeatureLevel,
                    installed = choice.Renderer is not null,
                    notChecked = choice.NotChecked.Select(feature => feature.Id),
                    features = EngineFeatures.All.Select(feature => (feature.Id, Support: choice.Renderer?.Support(feature.Id)))
                        .Where(item => item.Support is { Is: not EngineFeatureSupport.NotKnown })
                        .ToDictionary(item => item.Id, item => item.Support!.Then is { } then ? $"{item.Support.Is}: {then}" : item.Support.Is)
                })
            }, JsonOptions);
        });
}
