using System.ComponentModel;
using System.Text.Json;
using LiberaFx.Models.Graph;
using LiberaFx.ViewModels.Graph;
using ModelContextProtocol;
using ModelContextProtocol.Server;

namespace LiberaFx.Services.Mcp;

// #180/#184 (docs/design/effect-node.md): Effect nodes reference another effect file played inside the active one.
[McpServerToolType]
public sealed class EffectNodeMcpTools
{
    private static readonly JsonSerializerOptions JsonOptions = new(JsonSerializerDefaults.Web);

    [McpServerTool(Name = "libera_effect_node_add", Destructive = false, OpenWorld = false)]
    [Description("Place an Effect node in the current graph: it plays another effect file (.lfxproj) inside this one, spawned by its Spawn signal. The child's Game I/O becomes pins. Refused: an effect that contains this one, or one with Field/Topology/Attribute graphs or On Destroy. Returns the new node id and its pins. In the help: which pins appear, and what happens with a missing file.")]
    [McpToolHelp("Place an Effect node in the current graph of the active effect: it plays another effect file (.lfxproj) inside this one, spawned like a Spawnable Group by its Spawn signal, with Then (immediate) and Destroy (natural) pins. The child's Game I/O inputs and outputs become pins (Float/Vector/Color/Bool/Matrix and Signals; a Signal with a value has a second pin 'name: value'), also those inside its groups; global cards and Current Camera make no pin, and its Matrix pin places it (unconnected = this effect's owner). The child ends by itself when idle, as it does on its own. The node references the file: this project saves only the reference and the pins, the content always comes from the file (edits to it reach this node), and packages include it at build time. A missing file is found again by its asset id in this project's folder; otherwise the node keeps its pins and the build fails until the file is back. Refused: an effect that contains this one (cycle), or one with Field/Topology/Attribute graphs or On Destroy. Returns the new node id and its pins.")]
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
                    inputs = node.Definition.InputPorts?.Select(port => new { id = port.Id, port.Name, type = port.PortType }),
                    outputs = node.Definition.OutputPorts?.Select(port => new { id = port.Id, port.Name, type = port.PortType })
                }, JsonOptions);
            }
            catch (Exception ex) when (ex is InvalidDataException or IOException or ArgumentException or InvalidOperationException or UnauthorizedAccessException)
            {
                throw new McpException(ex.Message);
            }
        });

    [McpServerTool(Name = "libera_effect_node_status", ReadOnly = true, Destructive = false, OpenWorld = false)]
    [Description("List the Effect nodes of the active effect (any depth) with their source file, whether the file is missing (the effect cannot be built then), and whether the file changed since the node was last expanded (updateAvailable; it is taken when the document is shown again, or with libera_effect_node_update).")]
    public static async Task<string> Status(ActiveGraphProvider graphs) =>
        await ChatMcpExecution.InvokeAsync(() => JsonSerializer.Serialize(graphs.Graph.EffectStatuses(), JsonOptions));

    [McpServerTool(Name = "libera_effect_node_update", Destructive = false, OpenWorld = false)]
    [Description("Read the Effect nodes' files again now (they are also read when the document is opened or shown again, and when another document is saved). With nodeId: only that node's file; makeUnique true copies the effect's content into this project as an ordinary, editable Spawnable Group that no longer references the file (one undoable edit). Wires keep their pins by Game I/O name; a pin the file no longer has drops its wires. Returns the statuses afterwards.")]
    public static async Task<string> Update(ActiveGraphProvider graphs,
        [Description("The Effect node id; omit for all.")] string? nodeId = null,
        [Description("true: Make Unique (needs nodeId).")] bool makeUnique = false) =>
        await ChatMcpExecution.InvokeAsync(() =>
        {
            var graph = graphs.Graph;
            try
            {
                Guid? id = nodeId is null ? null : Guid.TryParse(nodeId, out var parsed) ? parsed
                    : throw new McpException("nodeId is not a GUID.");
                if (makeUnique && id is null) throw new McpException("makeUnique needs nodeId.");
                if (makeUnique) graph.MakeEffectUnique(id!.Value);
                else graph.RefreshEffectNodes(id);
                return JsonSerializer.Serialize(graph.EffectStatuses(), JsonOptions);
            }
            catch (Exception ex) when (ex is InvalidDataException or IOException or InvalidOperationException or UnauthorizedAccessException)
            {
                throw new McpException(ex.Message);
            }
        });
}
