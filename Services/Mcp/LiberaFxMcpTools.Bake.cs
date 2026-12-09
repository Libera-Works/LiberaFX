using System.ComponentModel;
using System.Text.Json;
using LiberaFx.ViewModels.Graph;
using ModelContextProtocol;
using ModelContextProtocol.Server;

namespace LiberaFx.Services.Mcp;

// #110 Bake (docs/design/bake.md).
public sealed partial class LiberaFxMcpTools
{
    [McpServerTool(Name = "libera_field_bake", Destructive = false, OpenWorld = false)]
    [Description("Bake a Simulation Field node of the current graph (the World Field graph): runs the effect headless from 0 s at 1/60 s steps for the node's Bake Seconds, stores the velocity grid on the node as LFBK baked data and turns Play Baked on (one undoable edit). Something in the effect must read the field while baking. clear=true removes the baked data and plays live again. Returns the bake status.")]
    public static async Task<string> BakeField(
        ActiveGraphProvider activeGraph,
        [Description("The Simulation Field node's ID.")] string nodeId,
        [Description("true: remove the baked data instead of baking.")] bool clear = false)
    {
        try
        {
            var bake = await ChatMcpExecution.InvokeAsync(async () =>
            {
                var graph = activeGraph.Graph;
                var node = FindNode(graph, nodeId);
                if (!graph.CanBakeField(node)) throw new McpException("Only a Simulation Field node in an editable graph can be baked.");
                if (clear) graph.ClearFieldBake(node);
                else await graph.BakeFieldAsync(node);
                return JsonSerializer.Serialize(new { nodeId, baked = !clear, status = graph.FieldBakeStatus(node) }, JsonOptions);
            });
            return await bake;
        }
        catch (Exception ex) when (ex is InvalidDataException or InvalidOperationException or IOException or DllNotFoundException)
        {
            throw new McpException(ex.Message);
        }
    }
}
