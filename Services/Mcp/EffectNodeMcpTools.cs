using System.ComponentModel;
using System.Text.Json;
using LiberaFx.Models.Graph;
using LiberaFx.ViewModels.Graph;
using ModelContextProtocol;
using ModelContextProtocol.Server;

namespace LiberaFx.Services.Mcp;

// #180 (docs/design/effect-node.md): Effect nodes, another effect file played inside the active one. Edits are one undo step.
[McpServerToolType]
public sealed class EffectNodeMcpTools
{
    private static readonly JsonSerializerOptions JsonOptions = new(JsonSerializerDefaults.Web);

    [McpServerTool(Name = "libera_effect_node_add", Destructive = false, OpenWorld = false)]
    [Description("Place an Effect node in the current graph of the active effect: it plays another effect file (.lfxproj) inside this one, spawned like a Spawnable Group by its Spawn signal, with Then (immediate) and Destroy (natural) pins. The child's Game I/O inputs and outputs become pins (Float/Vector/Color/Bool/Matrix and Signals), and its Matrix pin places it (unconnected = this effect's owner). The child ends by itself when idle, as it does on its own. The node holds a copy of the file; unlocked it follows the file. Refused: an effect that contains this one (cycle), or one with Field/Topology/Attribute graphs or On Destroy. Returns the new node id and its pins.")]
    public static async Task<string> Add(ActiveGraphProvider graphs,
        [Description("Absolute path of the effect file (.lfxproj) to play.")] string path,
        [Description("Canvas X.")] double x = 0,
        [Description("Canvas Y.")] double y = 0) =>
        await ChatMcpExecution.InvokeAsync(() =>
        {
            try
            {
                var node = graphs.Graph.AddEffectNode(path, x, y);
                return JsonSerializer.Serialize(new
                {
                    nodeId = node.Id,
                    name = node.Name,
                    inputs = node.Definition.InputPorts?.Select(port => new { id = port.Id, port.Name, type = port.PortType.ToString() }),
                    outputs = node.Definition.OutputPorts?.Select(port => new { id = port.Id, port.Name, type = port.PortType.ToString() })
                }, JsonOptions);
            }
            catch (Exception ex) when (ex is InvalidDataException or IOException or ArgumentException or InvalidOperationException or UnauthorizedAccessException)
            {
                throw new McpException(ex.Message);
            }
        });

    [McpServerTool(Name = "libera_effect_node_status", ReadOnly = true, Destructive = false, OpenWorld = false)]
    [Description("List the Effect nodes of the active effect (any depth) with their source file, whether they are locked, whether the file is missing, and whether the file changed since the copy was made (updateAvailable).")]
    public static async Task<string> Status(ActiveGraphProvider graphs) =>
        await ChatMcpExecution.InvokeAsync(() => JsonSerializer.Serialize(graphs.Graph.EffectStatuses(), JsonOptions));

    [McpServerTool(Name = "libera_effect_node_update", Destructive = false, OpenWorld = false)]
    [Description("Update Effect nodes from their files (one undoable edit). With nodeId: take that node's file now, also when locked; lock true/false locks or unlocks it instead; makeUnique true removes the link and keeps the copy as an ordinary, editable Spawnable Group. Without nodeId: every unlocked Effect node whose file changed. Wires keep their pins by Game I/O name; a pin the file no longer has drops its wires. Returns the statuses afterwards.")]
    public static async Task<string> Update(ActiveGraphProvider graphs,
        [Description("The Effect node id; omit for all unlocked ones.")] string? nodeId = null,
        [Description("true locks, false unlocks (needs nodeId); omit to update.")] bool? @lock = null,
        [Description("true: Make Unique (needs nodeId).")] bool makeUnique = false) =>
        await ChatMcpExecution.InvokeAsync(() =>
        {
            var graph = graphs.Graph;
            try
            {
                Guid? id = nodeId is null ? null : Guid.TryParse(nodeId, out var parsed) ? parsed
                    : throw new McpException("nodeId is not a GUID.");
                if ((@lock is not null || makeUnique) && id is null) throw new McpException("lock and makeUnique need nodeId.");
                if (makeUnique) graph.MakeEffectUnique(id!.Value);
                else if (@lock is { } locked) graph.SetEffectLocked(id!.Value, locked);
                else graph.RefreshEffectNodes(id);
                return JsonSerializer.Serialize(graph.EffectStatuses(), JsonOptions);
            }
            catch (Exception ex) when (ex is InvalidDataException or IOException or InvalidOperationException or UnauthorizedAccessException)
            {
                throw new McpException(ex.Message);
            }
        });
}
