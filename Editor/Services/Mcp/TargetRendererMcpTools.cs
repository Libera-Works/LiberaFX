using System.ComponentModel;
using System.Text.Json;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;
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
                try { TargetRenderers.Read(renderers, profiles.Active.Settings.EffectiveTargetRenderers); }
                catch (InvalidDataException wrong) { throw new McpException(wrong.Message); }
                if (!profiles.SaveTargetRenderers(profiles.Active.Id, before => TargetRenderers.Read(renderers, before))) throw new McpException(profiles.Status);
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

    [McpServerTool(Name = "libera_graph_not_drawn", ReadOnly = true, OpenWorld = false)]
    [Description("List what the project's target renderers do not draw in the active effect: one entry per renderer with the number of nodes and whether the effect starts, and every such node with its path, the reason and what happens. Choose the renderers with libera_target_renderers. checkedRenderers is empty when none of the effect's engines is checked.")]
    public static async Task<string> NotDrawn(ActiveGraphProvider activeGraph)
    {
        var root = await ChatMcpExecution.InvokeAsync(() => activeGraph.Graph.DocumentSnapshot());
        var found = RendererReport.Found(root);
        return JsonSerializer.Serialize(new
        {
            checkedRenderers = found?.Judge.Renderers.Select(renderer => renderer.Id) ?? [],
            renderers = RendererReport.Of(root).Select(line => new { id = line.Renderer.Id, notDrawn = line.Count, effectStarts = !line.Stops, text = line.English }),
            nodes = found?.Nodes.Select(item => new { id = item.Node.Id, path = item.Path.SkipLast(1), name = item.Node.Name, kind = item.Node.Kind.Value, notDrawnIn = Answers(item.Verdict) })
        }, JsonOptions);
    }

    /// <summary>Who does not draw it, what happens there and why.</summary>
    internal static object[] Answers(RendererVerdict verdict) => [.. verdict.NotDrawn.Select(answer => new
    {
        renderers = answer.Renderers.Select(renderer => renderer.Id), feature = answer.Feature.Id, then = answer.Support.Then,
        why = answer.Support.Why is { } why ? LocalizationService.Shared.GetEnglishOrDefault(why, why) : null
    })];
}
