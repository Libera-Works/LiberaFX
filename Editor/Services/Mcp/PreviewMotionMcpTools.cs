using System.ComponentModel;
using System.Text.Json;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Preview;
using LiberaFx.ViewModels.Graph;
using ModelContextProtocol;
using ModelContextProtocol.Server;

namespace LiberaFx.Services.Mcp;

// #179 the preview motion: how the preview moves the effect's owner, saved in the project.
[McpServerToolType]
public sealed class PreviewMotionMcpTools
{
    private static readonly JsonSerializerOptions JsonOptions = new(JsonSerializerDefaults.Web);

    [McpServerTool(Name = "libera_preview_motion", Destructive = false, OpenWorld = false)]
    [Description("Read or set how the preview moves the active effect's owner, for example to see Spawn per Unit Distance and Inherit Velocity. kind: 'stationary' (default), 'circle', 'sphere', 'drag', 'path' or 'scatter' (several copies). Saved in the project, never in a package; undoable. Omitted arguments keep their value; no arguments: read. In the help: the arguments of each kind.")]
    [McpToolHelp("Read or set how the editor preview moves the active effect's owner (it reaches the effect through its Owner Matrix, so Spawn per Unit Distance and Inherit Velocity react). kind: 'stationary' (default), 'circle' / 'sphere' (orbit the origin: radius metres, speed radians/second), 'drag' (the user drags the owner by hand on the motion pad in the Preview motion panel; release 'stay' or 'return' to the origin; dragX/dragY/dragZ move it now, like a drag, without saving), 'path' (travel through points [[x,y,z],...] in metres with Catmull-Rom curves at pathSpeed metres/second; pathEnd 'loop' closes the path, 'pingPong' goes back the same way; pathOrient turns the owner to face along the path), 'scatter' (scatterCount 1-64 copies of the same effect play at once, each at a random place inside ±scatterSize [x,y,z] metres around the origin, scatterYaw adds a random turn around Y, scatterSeed; the places are drawn again on every timeline loop; each copy is its own instance placed by its own Owner Matrix; the copies and the previewed effect step together in the engine's shared effect world, so they write to and read from World Fields together like game instances, and a change of count restarts them all together). Circle, sphere and path follow the timeline, so scrubbing shows the same place. The settings are saved in the .lfxproj (never in a package) so everyone who opens the file previews the same motion; changes are undoable. Omitted arguments keep their current value; call with no arguments to read. The result includes the current owner matrices of every instance (row-major, column vectors, effect space).")]
    public static async Task<string> PreviewMotion(ActiveGraphProvider graphs, EditorPlayback playback,
        [Description("'stationary', 'circle', 'sphere', 'drag', 'path', 'scatter' or 'graph'; omit to keep. 'graph' makes the document's Motion graph when it has none: enter it with the node tools through graphNodeId.")] string? kind = null,
        [Description("Circle/sphere radius in metres (0-1000).")] double? radius = null,
        [Description("Circle/sphere speed in radians per second (0-100).")] double? speed = null,
        [Description("Drag: 'stay' or 'return' when the drag ends.")] string? release = null,
        [Description("Path points in metres, e.g. [[0,0,0],[4,0,0],[4,0,4]] (at most 64).")] double[][]? points = null,
        [Description("Path speed in metres per second (0-1000).")] double? pathSpeed = null,
        [Description("Path end: 'loop' or 'pingPong'.")] string? pathEnd = null,
        [Description("Path: face along the path.")] bool? pathOrient = null,
        [Description("Scatter and graph: how many copies play at once (1-64).")] int? scatterCount = null,
        [Description("Scatter: the box half size [x, y, z] in metres.")] double[]? scatterSize = null,
        [Description("Scatter: also turn each copy by a random angle around Y.")] bool? scatterYaw = null,
        [Description("Scatter: the random seed.")] int? scatterSeed = null,
        [Description("Drag: move the owner to this X now (metres; live, not saved).")] double? dragX = null,
        [Description("Drag: Y (metres).")] double? dragY = null,
        [Description("Drag: Z (metres).")] double? dragZ = null,
        [Description("true: turn the present circle, sphere or scatter into the Motion graph, to change it there (replaces the graph).")] bool? asGraph = null) =>
        await ChatMcpExecution.InvokeAsync(() =>
        {
            var document = graphs.Graph.Document;
            var motion = document.PreviewMotion ?? new PreviewMotion();
            try
            {
                if (kind is not null) motion = motion with { Kind = ParseEnum<PreviewMotionKind>(kind, "kind") };
                if (radius is { } r) motion = motion with { Radius = r };
                if (speed is { } s) motion = motion with { Speed = s };
                if (release is not null) motion = motion with { DragRelease = ParseEnum<PreviewDragRelease>(release, "release") };
                if (points is not null)
                {
                    if (points.Any(point => point is null || point.Length != 3))
                        throw new McpException("Each path point needs three numbers [x, y, z].");
                    motion = motion with { PathPoints = points.Select(point => new PreviewPoint(point[0], point[1], point[2])).ToArray() };
                }
                if (pathSpeed is { } ps) motion = motion with { PathSpeed = ps };
                if (pathEnd is not null) motion = motion with { PathEnd = ParseEnum<PreviewPathEnd>(pathEnd, "pathEnd") };
                if (pathOrient is { } orient) motion = motion with { PathOrient = orient };
                if (scatterCount is { } count) motion = motion with { ScatterCount = count };
                if (scatterSize is not null)
                {
                    if (scatterSize.Length != 3) throw new McpException("scatterSize needs three numbers [x, y, z].");
                    motion = motion with { ScatterSize = new PreviewPoint(scatterSize[0], scatterSize[1], scatterSize[2]) };
                }
                if (scatterYaw is { } yaw) motion = motion with { ScatterRandomYaw = yaw };
                if (scatterSeed is { } seed) motion = motion with { ScatterSeed = seed };
                var ready = motion.Kind is PreviewMotionKind.Circle or PreviewMotionKind.Sphere or PreviewMotionKind.Scatter;
                if (asGraph == true && !ready) throw new McpException("asGraph needs kind circle, sphere or scatter.");
                if (motion.Kind != PreviewMotionKind.Graph && asGraph != true) document.SetRootPreviewMotion(motion);
                else
                    document.History.RunCompound(Settings.LocalizationService.Shared.Get("Messages.History.PreviewMotion"), () =>
                    {
                        document.SetRootPreviewMotion(motion);
                        if (!document.UsePreviewMotionGraph()) throw new McpException("The document is read-only and has no Motion graph.");
                    });
            }
            catch (InvalidDataException ex) { throw new McpException(ex.Message); }
            // The editor's playback follows the document; outside the editor (tests) apply it here.
            playback.ApplyDocumentMotion(document.PreviewMotion, document.MotionGraph);
            if (dragX is not null || dragY is not null || dragZ is not null)
            {
                var place = playback.DragPosition ?? default;
                var next = new PreviewPoint(dragX ?? place.X, dragY ?? place.Y, dragZ ?? place.Z);
                if (!Models.Graph.PreviewMotion.InRange(next.X) || !Models.Graph.PreviewMotion.InRange(next.Y) ||
                    !Models.Graph.PreviewMotion.InRange(next.Z))
                    throw new McpException("dragX, dragY and dragZ must be finite and within ±1000 m.");
                playback.PlaceDrag(next);
            }
            return JsonSerializer.Serialize(Describe(playback, PreviewMotionGraph.Find(document.CreateSnapshot())?.Id), JsonOptions);
        });

    private static TEnum ParseEnum<TEnum>(string text, string name) where TEnum : struct, Enum =>
        Enum.TryParse<TEnum>(text, ignoreCase: true, out var value) && Enum.IsDefined(value)
            ? value
            : throw new McpException($"{name} must be one of: {string.Join(", ", Enum.GetNames<TEnum>().Select(Camel))}.");

    private static string Camel(string name) => char.ToLowerInvariant(name[0]) + name[1..];

    private static object Describe(EditorPlayback playback, Guid? graphNode)
    {
        var motion = playback.MotionSettings;
        return new
        {
            kind = Camel(motion.Kind.ToString()),
            radius = motion.Radius,
            speed = motion.Speed,
            release = Camel(motion.DragRelease.ToString()),
            points = motion.PathPoints.Select(point => new[] { point.X, point.Y, point.Z }).ToArray(),
            pathSpeed = motion.PathSpeed,
            pathEnd = Camel(motion.PathEnd.ToString()),
            pathLength = PreviewMotionEvaluator.PathLength(motion),
            pathOrient = motion.PathOrient,
            scatterCount = motion.ScatterCount,
            scatterSize = new[] { motion.ScatterSize.X, motion.ScatterSize.Y, motion.ScatterSize.Z },
            scatterYaw = motion.ScatterRandomYaw,
            scatterSeed = motion.ScatterSeed,
            graphNodeId = graphNode?.ToString("D"),
            problem = playback.MotionProblem,
            drag = playback.DragPosition is { } drag ? new[] { drag.X, drag.Y, drag.Z } : null,
            offset = EditorPlayback.PreviewOffset(playback.Snapshot),
            instances = EditorPlayback.PreviewInstances(playback.Snapshot)
        };
    }
}
