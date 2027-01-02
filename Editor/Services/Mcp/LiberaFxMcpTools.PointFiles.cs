using System.ComponentModel;
using System.Text.Json;
using LiberaFx.Models.Graph;
using LiberaFx.Services.PointSets.Files;
using LiberaFx.ViewModels.Graph;
using ModelContextProtocol;
using ModelContextProtocol.Server;

namespace LiberaFx.Services.Mcp;

// #115 Point File (docs/design/point-files.md).
public sealed partial class LiberaFxMcpTools
{
    [McpServerTool(Name = "libera_point_file", Destructive = false, OpenWorld = false)]
    [Description("Read an OBJ, PLY, glTF (.glb, .gltf) or binary FBX file into a Point File node (kind PointSetFile) of the current Attribute graph, as one undoable edit; the points stay in the project. file for a new file, without it the node's own file is read again. OBJ and PLY need up, front and metresPerUnit: ask the user, or look at the data. Returns counts, size in metres (check it), values and status. In the help: usual axes, surface points, values that become attributes.")]
    [McpToolHelp("Read an OBJ, PLY, glTF (.glb, .gltf) or binary FBX file into a Point File node (kind PointSetFile) of the current Attribute graph, as one undoable edit. The points stay in the project: the exported effect and other PCs do not need the file. A model keeps its faces (Surface picks spread by area), a cloud has points only; pointsFrom surface gives a model a chosen number of points instead, spread evenly over its faces, for one particle on each point; pointsFrom inside spreads them through the inside of a closed model, for a body of metaballs. Give file for a new file; without it the node's own file is read again (after it changed, or with other settings). glTF fixes its axes and unit, and an FBX says its own: leave up, front and metresPerUnit out for them; all the parts of their scene are placed. OBJ and PLY do not say theirs, so a new one needs up, front and metresPerUnit: ask the user, or look at the data. Usual values: OBJ up +y front +z, PLY up +z front -y, 1 metre. A PLY, and a glTF by names that begin with _, can give each point more numbers (values such as intensity): the answer lists them with their type, and values chooses those that become attributes for Read Point Attribute. Returns the counts, the size in metres (right, up, front: check it), the values, what cannot be read, and the status.")]
    public static async Task<string> PointFile(
        ActiveGraphProvider activeGraph,
        [Description("The Point File node's ID.")] string nodeId,
        [Description("The file: a full path, or a path from the saved project's folder. Omit it to read the node's file again.")] string? file = null,
        [Description("The axis of the file that points up: +x, -x, +y, -y, +z or -z.")] string? up = null,
        [Description("The axis of the file that the front of the model looks along: +x, -x, +y, -y, +z or -z.")] string? front = null,
        [Description("How many metres one unit of the file is: 1 for metres, 0.01 for centimetres.")] double? metresPerUnit = null,
        [Description("true for a file from a left-handed tool (it would stand mirrored).")] bool? mirror = null,
        [Description("Where the zero lies: file (as in the file), middle, or bottom (the middle of the underside). Use middle or bottom for a scan far from its zero.")] string? origin = null,
        [Description("The most points taken from a cloud, 1 to 1000000 (default 100000); it is thinned evenly.")] int? mostPoints = null,
        [Description("vertices (the points of the file, default), surface (count points spread evenly over the faces) or inside (count points spread evenly through the inside of a closed model; the first ones of them alone are even too). Spread points have no faces, and count and seed always give the same ones.")] string? pointsFrom = null,
        [Description("How many points are spread, 1 to 1000000 (default 10000), at most 100000 with inside. Only with pointsFrom surface or inside.")] int? count = null,
        [Description("Another whole number spreads the points another way (default 0).")] int? seed = null,
        [Description("The values of the file that become attributes of the points: all of them, each as \"value\" or \"Attribute=value\" to give it another name; an empty list for none. Omit it to keep the choice. The names Velocity (3 numbers), Rotation (4, a quaternion x y z w) and Radius (1) are turned and scaled with the axes and the unit; any other name is taken as it is.")] string[]? values = null)
    {
        if (file is not null && !PointFiles.SaysAxes(file) && (up is null || front is null || metresPerUnit is null))
        {
            var usual = PointFileSettings.Usual(file);
            throw new McpException("The file does not say its axes or its unit. Which axis of it points up, which way does its front look, and how many metres is one unit? " +
                $"Pass up, front and metresPerUnit. Usual for this format: up {PointFileSettings.AxisName(usual.Up)}, front {PointFileSettings.AxisName(usual.Front)}, metresPerUnit 1.");
        }
        try
        {
            var choice = new PointFileChoice(file, up is null ? null : PointFileSettings.Axis(up), front is null ? null : PointFileSettings.Axis(front),
                metresPerUnit, mirror, origin is null ? null : PointFileCard.Origin(origin), mostPoints,
                values is null ? null : PointFilePick.Text(PointFilePick.Parse(string.Join('\n', values))), pointsFrom is null ? null : PointFileCard.Places(pointsFrom), count, seed);
            var read = await ChatMcpExecution.InvokeAsync(async () =>
            {
                var graph = activeGraph.Graph;
                var node = FindNode(graph, nodeId);
                await graph.ReadPointFileAsync(node, choice);
                var info = PointFileCard.Info(graph.CreateCurrentSnapshot().Nodes.Single(item => item.Id == node.Id))!;
                return JsonSerializer.Serialize(new { nodeId, info.Points, info.InFile, info.Triangles, info.Lines, sizeInMetres = info.Size, values = graph.PointFileValues(node).Select(item => new { item.Value.Name, type = PointAttributeColumns.Types[item.Value.Width - 1], item.Attribute }),
                    notRead = info.Unread, info.UnsureFaces,
                    status = graph.PointFileStatus(node) }, JsonOptions);
            });
            return await read;
        }
        catch (Exception exception) when (exception is InvalidDataException or InvalidOperationException or IOException or UnauthorizedAccessException)
        {
            throw new McpException(exception.Message);
        }
    }
}
