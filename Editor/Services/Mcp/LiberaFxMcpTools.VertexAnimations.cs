using System.ComponentModel;
using System.Text.Json;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Bake;
using LiberaFx.ViewModels.Graph;
using ModelContextProtocol;
using ModelContextProtocol.Server;

namespace LiberaFx.Services.Mcp;

// #351 Vertex Animation (docs/design/vertex-animation.md).
public sealed partial class LiberaFxMcpTools
{
    [McpServerTool(Name = "libera_vertex_animation", Destructive = false, OpenWorld = false)]
    [Description("Read an animated .glb into a Vertex Animation node of the current graph, as one undoable edit: a model that moves by itself, read from a texture in the game. Wire the node's value to the Model input of a CPU Model Renderer or of a Direct Draw. file for a new file, without it the node's own file is read again. Moving nodes and shape keys are read, bones not yet. In the help: how to drive the animation yourself.")]
    [McpToolHelp("Read an animated .glb into a Vertex Animation node of the current graph, as one undoable edit: a model that moves by itself, read from a texture in the game, with nothing simulated. Wire the node's value to the Model input of a CPU Model Renderer or of a Direct Draw. It plays with the age of each particle (a Direct Draw: of the effect). To drive it yourself, wire a value from 0 (first frame) to 1 (last frame) to the input 'animation' of the Render Output inside the Model Renderer; the input is there while the renderer's Model is a Vertex Animation. Moving nodes and shape keys are read, bones not yet. The movement may also be in .exr textures that another tool wrote: give the .glb with its second UV as file and the pictures as textures; the layout is found by trying, and the status says when it is not certain. Give file for a new file; without it the node's own file is read again. Returns the animations of the file, the frames, the size in metres and the status.")]
    public static async Task<string> VertexAnimation(
        ActiveGraphProvider activeGraph,
        [Description("The Vertex Animation node's ID.")] string nodeId,
        [Description("The .glb file: a full path, or a path from the saved project's folder. Omit it to read the node's file again.")] string? file = null,
        [Description("The name of the animation in the file. Omit it for the first one.")] string? clip = null,
        [Description("auto (loops when it ends as it began), on or off.")] string? loop = null,
        [Description("together: every copy starts at the first frame. random: each particle starts at its own place of the loop.")] string? start = null,
        [Description("Frames stored for each second, 1 to 240 (default 30). The game blends between them.")] double? frameRate = null,
        [Description("Finished textures of the model: one or two .exr files with a comma between them, the places and then the normals or rotations. An empty text removes them.")] string? textures = null,
        [Description("auto, or the layout of the textures as the status shows it, for example offsets; above; -x,z,-y; 0.01; xyzw; forward.")] string? layout = null)
    {
        // One text, so that the tool stays small.
        IReadOnlyList<string>? files = textures is null ? null : textures.Split(',', StringSplitOptions.RemoveEmptyEntries | StringSplitOptions.TrimEntries);
        if (start is not (null or "together" or "random")) throw new McpException("start is together or random.");
        var settings = new List<(string, string, object)>();
        if (clip is not null) settings.Add((VertexAnimationCard.ClipParameter, "string", clip));
        if (loop is not null) settings.Add((VertexAnimationCard.LoopParameter, "string", loop));
        if (start is not null) settings.Add((VertexAnimationCard.StartParameter, "string", start));
        if (frameRate is { } rate) settings.Add((VertexAnimationCard.RateParameter, "float", rate));
        if (layout is not null) settings.Add((VertexAnimationCard.LayoutParameter, "string", layout));
        try
        {
            var read = await ChatMcpExecution.InvokeAsync(async () =>
            {
                var graph = activeGraph.Graph;
                var node = FindNode(graph, nodeId);
                await graph.ReadVertexAnimationAsync(node, file, files, [.. settings]);
                var info = VertexAnimationCard.Info(graph.CreateCurrentSnapshot().Nodes.Single(item => item.Id == node.Id))!;
                return JsonSerializer.Serialize(new { nodeId, info.Clip, info.Clips, info.Frames, info.FrameRate, info.Seconds, info.Loop, info.Vertices, info.Triangles,
                    pieces = info.PieceCount, info.TextureBytes, sizeInMetres = info.Size, info.Layout, status = graph.VertexAnimationStatus(node) }, JsonOptions);
            });
            return await read;
        }
        catch (Exception exception) when (exception is InvalidDataException or InvalidOperationException or IOException or UnauthorizedAccessException)
        {
            throw new McpException(exception.Message);
        }
    }
}
