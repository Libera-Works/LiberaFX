using System.ComponentModel;
using System.Text.Json;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Preview;
using LiberaFx.ViewModels.Graph;
using ModelContextProtocol;
using ModelContextProtocol.Server;

namespace LiberaFx.Services.Mcp;

// #178 the preview time range: Auto (play until the effect ends, then start over) or a range saved in the project.
[McpServerToolType]
public sealed class PreviewRangeMcpTools
{
    private static readonly JsonSerializerOptions JsonOptions = new(JsonSerializerDefaults.Web);

    [McpServerTool(Name = "libera_preview_range", Destructive = false, OpenWorld = false)]
    [Description("Read or set the active effect's preview time range. mode 'auto' (default) plays until the effect ends and starts over; 'custom' loops start to end (seconds) and is saved in the project (undoable). Omit mode to read; length.reason says why an effect never ends. In the help: how the length is measured.")]
    [McpToolHelp("Read or set the active effect's preview time range. mode 'auto' (default): the preview plays until the effect ends (the runtime's root finishes), then starts over; the length is measured on the native runtime (AutoDestroyWhenIdle does not matter), and GPU particles end at last spawn + their longest constant Lifetime. An effect that never ends on its own (a continuous emitter, a root Draw, a Signal wait, a GPU fluid, GPU particles at a rate or with an unbounded Lifetime, no end within 60 s) keeps playing; length.reason says why. mode 'custom' with start and end in seconds: the preview loops that range, and the range is saved in the .lfxproj so everyone who opens the file gets it (undoable). The result reports the mode, the range and, for auto, the measured length (kind ends / neverEnds / unknown / unavailable). Omit mode to read.")]
    public static async Task<string> PreviewRange(ActiveGraphProvider graphs, EditorPlayback playback,
        [Description("'auto' or 'custom'; omit to read.")] string? mode = null,
        [Description("Custom range start in seconds.")] double? start = null,
        [Description("Custom range end in seconds (after start).")] double? end = null) =>
        await ChatMcpExecution.InvokeAsync(() =>
        {
            var document = graphs.Graph.Document;
            try
            {
                switch (mode)
                {
                    case null: break;
                    case "auto": document.SetRootPreviewRange(null); break;
                    case "custom":
                        if (start is null || end is null) throw new McpException("mode 'custom' needs start and end (seconds).");
                        document.SetRootPreviewRange(new PreviewTimeRange(start.Value, end.Value));
                        break;
                    default: throw new McpException("mode must be 'auto' or 'custom'.");
                }
            }
            catch (InvalidDataException ex) { throw new McpException(ex.Message); }
            // The editor's playback follows the document; outside the editor (tests) apply it here.
            playback.ApplyDocumentRange(document.PreviewRange);
            return JsonSerializer.Serialize(Describe(document, playback), JsonOptions);
        });

    private static object Describe(GraphWorkspaceViewModel document, EditorPlayback playback) => new
    {
        mode = document.PreviewRange is null ? "auto" : "custom",
        start = document.PreviewRange?.Start ?? playback.RangeStartSeconds,
        end = document.PreviewRange?.End ?? (playback.IsEndless ? (double?)null : playback.RangeEndSeconds),
        endless = document.PreviewRange is null && playback.IsEndless,
        length = new
        {
            kind = playback.AutoLength.Kind switch
            {
                EffectLengthKind.Ends => "ends",
                EffectLengthKind.NeverEnds => "neverEnds",
                EffectLengthKind.Unavailable => "unavailable",
                _ => "unknown"
            },
            seconds = playback.AutoLength.Kind == EffectLengthKind.Ends ? playback.AutoLength.Seconds : (double?)null,
            reason = playback.AutoLength.Reason,
            failure = playback.AutoLength.Failure?.Describe(document.CreateSnapshot())
        }
    };
}
