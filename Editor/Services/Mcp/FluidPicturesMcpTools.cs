using System.ComponentModel;
using System.Text.Json;
using LiberaFx.Services.Bake;
using LiberaFx.Services.Preview;
using LiberaFx.ViewModels.Graph;
using ModelContextProtocol;
using ModelContextProtocol.Server;

namespace LiberaFx.Services.Mcp;

// #400 (docs/design/fluid-images.md).
[McpServerToolType]
public sealed class FluidPicturesMcpTools
{
    [McpServerTool(Name = "libera_fluid_pictures", Destructive = false, OpenWorld = false)]
    [Description("Write one Fluid 2D or Fluid 3D of the open effect as pictures that follow each other: one PNG sheet of tiles or one PNG for each frame, with transparency, plus <name>.pictures.json that describes them. A connected engine draws the fluid alone from its start; everything else of the effect still runs, so wind still pushes it. The effect does not change. The PNG holds light up to 1: multiply the sprite's colour by the returned brightness. Import the PNG into the engine as sRGB with straight alpha and play it with a sprite as wide and high as widthMetres x heightMetres.")]
    public static async Task<string> Write(ActiveGraphProvider activeGraph, PreviewAssetStore engine,
        [Description("The Fluid 2D or Fluid 3D node's ID. A Spawnable Group around it plays once, from the start.")] string nodeId,
        [Description("Name of the files. Default: the node's name.")] string? name = null,
        [Description("Folder, a full path. Default: the folder Baked beside the saved project.")] string? folder = null,
        [Description("sheet (one picture with tiles) or files (one PNG for each frame).")] string output = "sheet",
        [Description("Width of one frame in pixels, 16 to 2048; a sheet is at most 8192 a side.")] int width = 256,
        [Description("Height of one frame in pixels.")] int height = 256,
        [Description("Number of frames, 1 to 512 on a sheet, at most 60 for each second.")] int frames = 64,
        [Description("Length in seconds, up to 30.")] double seconds = 2,
        [Description("Seconds to skip at first, while the fluid fills its box.")] double start = 0,
        [Description("Blend the end into the start. Only for a fluid that keeps going.")] bool loop = false,
        [Description("front, side or top. Default: the only side of a Fluid 2D, the front of a Fluid 3D.")] string? view = null,
        [Description("straight or premultiplied. Sprites of LIBERA take straight.")] string alpha = "straight",
        [Description("Replace the pictures that were written before under this name.")] bool replace = false,
        [Description("Optional editor peer GUID from libera_preview_clients.")] string? clientId = null,
        CancellationToken cancellation = default)
    {
        Guid? peer = clientId is null ? null : Guid.TryParseExact(clientId, "D", out var id) ? id : throw new McpException("Invalid clientId.");
        if (!Guid.TryParse(nodeId, out var fluid)) throw new McpException("Invalid nodeId.");
        var from = view is null ? (FluidPictureView?)null : Choice<FluidPictureView>(view, "view");
        if (!engine.AnyDrawsPictureSequences)
            throw new McpException("No connected engine draws these pictures. Connect the Godot editor (LIBERA FX panel, Connect to LIBERA FX), then ask again.");
        try
        {
            var (effect, baked) = await ChatMcpExecution.InvokeAsync(() => (activeGraph.Graph.Document.CreateSnapshot(), activeGraph.Graph.PictureFolder()));
            var settings = new PictureSequenceSettings
            {
                Name = name ?? FluidPictures.Find(effect, fluid).Name, Output = Choice<PictureOutput>(output, "output"),
                Width = width, Height = height, Frames = frames, Seconds = seconds, Start = start, Loop = loop, Alpha = Choice<PictureAlpha>(alpha, "alpha")
            };
            var target = folder ?? baked ?? throw new McpException("Save the project first, or give a folder.");
            if (folder is not null) ChatMcpExecution.RequireProjectFileAccess();
            if (!Path.IsPathFullyQualified(target)) throw new McpException("The folder must be a full path.");
            var result = await FluidPictures.WriteAsync(effect, new(fluid, settings, target, replace, from), engine, peer, null, cancellation);
            var pictures = result.Pictures;
            return JsonSerializer.Serialize(new
            {
                files = pictures.Files.Count > 8 ? pictures.Files.Take(8).Append($"... {pictures.Files.Count} in all").ToArray() : pictures.Files,
                description = pictures.DescriptionFile, pictures.Description.Columns, pictures.Description.Rows, pictures.Description.Frames,
                pictures.Description.FramesPerSecond, pictures.Description.Brightness, pictures.Description.WidthMetres, pictures.Description.HeightMetres,
                cutAtEdge = pictures.CutAtEdge, movedToOrigin = result.MovedToOrigin
            }, JsonSerializerOptions.Web);
        }
        catch (Exception ex) when (ex is ArgumentException or InvalidOperationException or InvalidDataException or IOException or
            UnauthorizedAccessException or NotSupportedException) { throw new McpException(ex.Message); }
        catch (TimeoutException) { throw new McpException("The engine stopped sending pictures. Look at its log, then try fewer or smaller frames."); }
    }

    private static T Choice<T>(string value, string name) where T : struct, Enum =>
        Enum.TryParse<T>(value, true, out var found) && Enum.IsDefined(found) && !int.TryParse(value, out _) ? found
            : throw new McpException($"{name} is one of: {string.Join(", ", Enum.GetNames<T>().Select(item => item.ToLowerInvariant()))}.");
}
