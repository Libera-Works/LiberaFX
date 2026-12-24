using System.ComponentModel;
using System.Text.Json;
using Avalonia.Threading;
using LiberaFx.Services.Preview;
using ModelContextProtocol;
using ModelContextProtocol.Protocol;
using ModelContextProtocol.Server;

namespace LiberaFx.Services.Mcp;

/// <summary>The last pictures each call returned, for the next call's compare (one editor, one memory).</summary>
public sealed class PreviewPictureHistory
{
    private readonly object _sync = new();
    private PreviewPictures? _last;

    /// <summary>Keeps the new pictures and gives back the ones before them.</summary>
    public PreviewPictures? Replace(PreviewPictures pictures)
    {
        lock (_sync)
        {
            var before = _last;
            _last = pictures;
            return before;
        }
    }
}

// #354 (docs/design/preview-pictures.md).
[McpServerToolType]
public sealed class PreviewPicturesMcpTools
{
    private static readonly double[] DefaultTimes = [0, 0.03, 0.07, 0.1, 0.2, 0.3];

    [McpServerTool(Name = "libera_preview_pictures", ReadOnly = true, OpenWorld = false)]
    [Description("Look at the open effect: a connected engine plays it from the start in an empty world and returns pictures at the given times as one PNG contact sheet. The same effect gives the same sheet: use it after every change of the look. compare=true puts the previous pictures above the new ones. Needs an engine that advertises previewPictures in libera_preview_clients. In the help: what is not in the pictures, and which background to choose.")]
    [McpToolHelp("Look at the open effect: a connected engine plays it from the start in an empty world and returns pictures at the given times as one PNG contact sheet, each with its time. Time steps and seed are fixed, so the same effect gives the same sheet and an edit can be judged. Use it after every change of the look, not only at the end. The preview the user is watching does not move. compare=true puts the previous call's pictures above the new ones (same settings only). Needs an engine that advertises previewPictures in libera_preview_clients (Godot now). Signals sent by hand, preview motion and the user's scene are not in the pictures; '(ended)' means that the effect was over at that time. A grey background shows dark smoke and glow alike; on black, smoke is not seen.")]
    public static async Task<CallToolResult> Pictures(PreviewAssetStore engine, PreviewPictureHistory history,
        [Description("Seconds after the start, rising, 1 to 16 of them, at most 30 s; rounded to 1/60 s. Default 0, 0.03, 0.07, 0.1, 0.2, 0.3: the clock of a hit mark. For a loop choose for example 0.5, 1, 1.5, 2.")] double[]? times = null,
        [Description("Edge of each square picture in pixels, 64 to 512.")] int size = 256,
        [Description("Put the previous call's pictures above these.")] bool compare = false,
        [Description("Camera place in effect space, metres: X right, Y up, Z forward. Default [0, 0, -10]; the field of view is 45 degrees, so 10 m away shows about 8 m.")] double[]? camera = null,
        [Description("The point the camera looks at, metres. Default the effect's origin.")] double[]? target = null,
        [Description("Background colour, three sRGB numbers from 0 to 1. Default a middle grey.")] double[]? background = null,
        [Description("Instance seed; another number shows another variation, whatever the effect's Use Seed says.")] uint seed = 1,
        [Description("Optional editor peer GUID from libera_preview_clients.")] string? clientId = null)
    {
        Guid? peer = clientId is null ? null : Guid.TryParseExact(clientId, "D", out var id) ? id : throw new McpException("Invalid clientId.");
        if (!engine.AnyDrawsPictures)
            throw new McpException("No connected engine draws preview pictures. Connect the Godot editor (LIBERA FX panel, Connect to LIBERA FX), then ask again.");
        times ??= DefaultTimes;
        if (times.Any(time => !double.IsFinite(time) || time is < 0 or > 30)) throw new McpException("Times are seconds from 0 to 30.");
        var frames = times.Select(time => (int)Math.Round(time * PreviewPictureSettings.FramesPerSecond)).ToArray();
        var settings = new PreviewPictureSettings(frames, size, seed, background ?? [0.35, 0.35, 0.35], camera ?? [0, 0, -10], target ?? [0, 0, 0]);
        PreviewPictures pictures;
        try { pictures = await engine.PicturesAsync(settings, peer); }
        catch (Exception ex) when (ex is ArgumentException or InvalidOperationException or InvalidDataException) { throw new McpException(ex.Message); }
        catch (TimeoutException) { throw new McpException("The engine did not send the pictures in time. Ask for earlier times or fewer of them."); }
        var before = history.Replace(pictures);
        var comparable = compare && before is not null && before.Settings.SameView(settings);
        var sheet = await Dispatcher.UIThread.InvokeAsync(() => PreviewPictureSheet.Create(pictures, comparable ? before : null));
        var note = JsonSerializer.Serialize(new
        {
            seconds = frames.Select(frame => Math.Round(frame / PreviewPictureSettings.FramesPerSecond, 4)), ended = pictures.Ended,
            pictures.ProgramSequence, compared = comparable,
            compareNote = compare && !comparable ? "Nothing to compare with: the previous call had other settings, or there was none." : null
        }, JsonSerializerOptions.Web);
        return new CallToolResult { Content = [new TextContentBlock { Text = note }, ImageContentBlock.FromBytes(sheet, "image/png")] };
    }
}
