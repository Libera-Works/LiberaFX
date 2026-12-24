using System.ComponentModel;
using System.Text.Json;
using LiberaFx.Services.Bake;
using LiberaFx.Services.Preview;
using LiberaFx.ViewModels.Graph;
using LiberaFx.ViewModels.Main;
using Microsoft.Extensions.DependencyInjection;
using ModelContextProtocol;
using ModelContextProtocol.Server;

namespace LiberaFx.Services.Mcp;

// #400, #425 (docs/design/fluid-images.md): what the window Write pictures does.
[McpServerToolType]
public sealed class WritePicturesMcpTools
{
    [McpServerTool(Name = "libera_write_pictures", Destructive = false, OpenWorld = false)]
    [Description("Write a Fluid 2D, a Fluid 3D or a Procedural Texture of the open effect as pictures that follow each other: one PNG sheet or one PNG a frame, plus <name>.pictures.json. A fluid needs a connected engine. The settings stay with the card (one undo step), so nodeId and replace write it again. Written into the project of a connected engine, a sheet is imported at once (asset is its path there). In the help: importing the PNG yourself, brightness, and spriteData for a Sprite renderer.")]
    [McpToolHelp("Write a Fluid 2D, a Fluid 3D or a Procedural Texture of the open effect as pictures that follow each other: one PNG sheet of tiles or one PNG for each frame, with transparency, plus <name>.pictures.json that describes them. A connected engine draws a fluid, alone and from its start; the editor draws a texture itself, without an engine, and one that does not change with time gives one frame. The settings stay with the card (one undo step): what you leave out is as it was the last time, so nodeId and replace write a changed card again. The PNG holds light up to 1: multiply the sprite's colour by the returned brightness. A sheet written into the project of a connected engine is imported at once, and asset is its path there. Otherwise import the PNG as sRGB with straight alpha. spriteData in the answer is the value of a Sprite renderer's spriteData parameter: one cell for each tile, one frame of duration 1 for each picture; the cell named Dark, if there is one, is empty: use it for a frame that shows nothing.")]
    public static async Task<string> Write(ActiveGraphProvider activeGraph, PreviewAssetStore engine, IServiceProvider services,
        [Description("The ID of the Fluid 2D, Fluid 3D or Procedural Texture node. A Spawnable Group around a fluid plays once, from the start.")] string nodeId,
        [Description("Name of the files. Default: the node's name.")] string? name = null,
        [Description("Folder, a full path. Default: the folder LiberaPictures in the connected engine's project (Assets/LiberaPictures in Unity), else the folder Baked beside the saved project.")] string? folder = null,
        [Description("sheet (one picture with tiles, the default) or files (one PNG for each frame).")] string? output = null,
        [Description("Width of one frame in pixels, 16 to 2048, default 256; a sheet is at most 8192 a side.")] int? width = null,
        [Description("Height of one frame in pixels, default 256.")] int? height = null,
        [Description("Number of frames, 1 to 512 on a sheet; for a fluid at most 60 for each second. Default: 64 for a fluid, 15 for a texture.")] int? frames = null,
        [Description("Length in seconds, up to 30. Frame k of n shows start + k x length / n. Default: 2 for a fluid, 1 for a texture.")] double? seconds = null,
        [Description("The time of the first frame in seconds, default 0. For a fluid: the time in which it fills its box.")] double? start = null,
        [Description("Blend the end into the start, default false. Only for what keeps going and does not repeat by itself.")] bool? loop = null,
        [Description("Fluids only: front, side or top. Default: the only side of a Fluid 2D, the front of a Fluid 3D.")] string? view = null,
        [Description("straight (the default) or premultiplied. Sprites of LIBERA take straight.")] string? alpha = null,
        [Description("Keep one tile of the sheet empty for dark frames. Default: true for a texture, false for a fluid.")] bool? emptyTile = null,
        [Description("Replace the pictures that were written before under this name.")] bool replace = false,
        [Description("Also open the sheet in the sprite editor. The timing there stays when the same number of pictures was written again. A track that holds something else is replaced.")] bool openInSpriteEditor = false,
        [Description("Optional editor peer GUID from libera_preview_clients, for a fluid.")] string? clientId = null,
        CancellationToken cancellation = default)
    {
        Guid? peer = clientId is null ? null : Guid.TryParseExact(clientId, "D", out var id) ? id : throw new McpException("Invalid clientId.");
        if (!Guid.TryParse(nodeId, out var source)) throw new McpException("Invalid nodeId.");
        try
        {
            var graph = activeGraph.Graph;
            var project = ChatMcpExecution.HasProjectFileAccess ? engine.ProjectPicturesFolder : null;
            var (effect, node, last) = await ChatMcpExecution.InvokeAsync(() =>
            {
                var snapshot = graph.Document.CreateSnapshot();
                var found = PictureWriting.Find(snapshot, source);
                return (snapshot, found, graph.PictureFolder(found, project));
            });
            var texture = PictureWriting.IsTexture(node.Kind);
            if (!texture && !engine.AnyDrawsPictureSequences)
                throw new McpException("No connected engine draws these pictures. Connect the Godot editor (LIBERA FX panel, Connect to LIBERA FX), then ask again.");
            if (texture && view is not null) throw new McpException("view is for fluids.");
            var before = PictureWriting.Settings(node);
            var settings = before with
            {
                Name = name ?? before.Name, Output = output is null ? before.Output : Choice<PictureOutput>(output, "output"),
                Width = width ?? before.Width, Height = height ?? before.Height, Frames = frames ?? before.Frames, Seconds = seconds ?? before.Seconds,
                Start = start ?? before.Start, Loop = loop ?? before.Loop, EmptyTile = emptyTile ?? before.EmptyTile,
                Alpha = alpha is null ? before.Alpha : Choice<PictureAlpha>(alpha, "alpha")
            };
            if (openInSpriteEditor && settings is not { Output: PictureOutput.Sheet, Alpha: PictureAlpha.Straight })
                throw new McpException("The sprite editor takes one sheet with straight alpha.");
            var main = services.GetService<MainViewModel>();
            if (openInSpriteEditor && main is null) throw new McpException("The sprite editor is not available here.");
            var target = folder ?? last ?? throw new McpException("Save the project first, or give a folder.");
            // A folder outside of the project was chosen by the user or by a call that was allowed to; the effect's file may come from elsewhere.
            if (folder is not null || !string.Equals(target, graph.PictureFolder(), StringComparison.OrdinalIgnoreCase)) ChatMcpExecution.RequireProjectFileAccess();
            if (!Path.IsPathFullyQualified(target)) throw new McpException("The folder must be a full path.");
            var from = view is null ? texture ? null : PictureCardSettings.Read(node)?.View : Choice<FluidPictureView>(view, "view");
            var request = new PictureWriteRequest(source, settings, target, replace, from);
            var result = await PictureWriting.WriteAsync(effect, request, engine, peer, null, cancellation);
            var pictures = result.Pictures;
            var track = await ChatMcpExecution.InvokeAsync(() =>
            {
                graph.KeepPictureSettings(request);
                return openInSpriteEditor ? main!.OpenPicturesInSpriteEditor(pictures.DescriptionFile)?.ToString().ToLowerInvariant() ?? "no sprite editor in this layout" : null;
            });
            return JsonSerializer.Serialize(new
            {
                files = pictures.Files.Count > 8 ? pictures.Files.Take(8).Append($"... {pictures.Files.Count} in all").ToArray() : pictures.Files,
                description = pictures.DescriptionFile, pictures.Description.Columns, pictures.Description.Rows, pictures.Description.Frames,
                pictures.Description.FramesPerSecond, pictures.Description.Brightness, pictures.Description.WidthMetres, pictures.Description.HeightMetres,
                cutAtEdge = pictures.CutAtEdge, movedToOrigin = result.MovedToOrigin, wiredInputsUseCardValues = result.WiredInputs,
                noAlpha = result.NoAlpha, valuesBelowZeroCut = result.CutValues, asset = result.Imported, importError = result.ImportError, spriteEditorTrack = track,
                spriteData = pictures.Description is { Output: PictureOutput.Sheet, Alpha: PictureAlpha.Straight } sheet ? sheet.Animation() : null
            }, JsonSerializerOptions.Web);
        }
        catch (Exception ex) when (ex is ArgumentException or InvalidOperationException or InvalidDataException or IOException or
            UnauthorizedAccessException or NotSupportedException or DllNotFoundException or EntryPointNotFoundException or BadImageFormatException)
        { throw new McpException(ex.Message); }
        catch (TimeoutException) { throw new McpException("The engine stopped sending pictures. Look at its log, then try fewer or smaller frames."); }
    }

    private static T Choice<T>(string value, string name) where T : struct, Enum =>
        Enum.TryParse<T>(value, true, out var found) && Enum.IsDefined(found) && !int.TryParse(value, out _) ? found
            : throw new McpException($"{name} is one of: {string.Join(", ", Enum.GetNames<T>().Select(item => item.ToLowerInvariant()))}.");
}
