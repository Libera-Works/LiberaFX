using System.ComponentModel;
using System.Text.Json;
using LiberaFx.ViewModels.Graph;
using ModelContextProtocol;
using ModelContextProtocol.Server;

namespace LiberaFx.Services.Mcp;

// #399 Add spray and Add foam, as the right click on a water does it.
[McpServerToolType]
public sealed class SprayMcpTools
{
    private static readonly JsonSerializerOptions JsonOptions = new(JsonSerializerDefaults.Web);

    [McpServerTool(Name = "libera_add_spray", Destructive = false, OpenWorld = false)]
    [Description("Give a Fluid 3D with water spray: adds Event Points of the water to the Attribute Graph and a GPU particle whose drops start there, fall, and end back in the water; or foam, which lies on the water and goes with it. One undoable edit.")]
    [McpToolHelp("Give a Fluid 3D with water spray, as a right click on its card does: Event Points (Events: Spray of water) and a Point Set Output in the Attribute Graph, and a GPU Particle in the Effect Graph (30 drops for each point, Stretch by Speed, the module End in Water) with its material. One undoable edit; everything is ordinary nodes. foam true: Events is Foam of water, and the particles are patches of foam (the module Stay on Water, holes that grow with the age). Call it twice for both. The water must stand outside Spawnable Groups. Change how much is thrown with Amount and From speed of the Event Points.")]
    public static async Task<string> AddSpray(ActiveGraphProvider graphs,
        [Description("Node id of the Fluid 3D with water (it is in the Local Field graph).")] string fluidNodeId,
        [Description("true: foam in place of spray.")] bool foam = false) =>
        await ChatMcpExecution.InvokeAsync(() =>
        {
            var graph = graphs.Graph.Document;
            if (!Guid.TryParse(fluidNodeId, out var id) || graph.WaterOf(id) is not { } water)
                throw new McpException("fluidNodeId is not a Fluid 3D with water of this document.");
            if (graph.SprayProblem(id) is { } problem) throw new McpException(problem);
            var drops = graph.AddSpray(id, foam);
            return JsonSerializer.Serialize(new { water = water.Name, gpuParticleNodeId = drops, runtimeExecuted = false }, JsonOptions);
        });
}
