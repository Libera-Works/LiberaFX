using System.ComponentModel;
using System.Text.Json;
using LiberaFx.Models.Graph;
using LiberaFx.ViewModels.Graph;
using ModelContextProtocol;
using ModelContextProtocol.Server;

namespace LiberaFx.Services.Mcp;

// #147 (docs/design/time-determinism.md, "Fixed step"): the effect's fixed-step simulation. An edit is one undo step.
[McpServerToolType]
public sealed class FixedStepMcpTools
{
    private static readonly JsonSerializerOptions JsonOptions = new(JsonSerializerDefaults.Web);

    [McpServerTool(Name = "libera_fixed_step", Destructive = false, OpenWorld = false)]
    [Description("Read or set the active effect's fixed-step simulation (effect root only, undoable). rate 0 = off (default), or 30, 60 or 120 steps a second, so that the result is the same at any frame rate; maxSteps (1-16, default 4) is the most steps in one frame. Omit both to read. In the help: interpolated drawing and what follows the owner every frame.")]
    [McpToolHelp("Read or set the active effect's fixed-step simulation (effect root only). rate 0 = off (default): the simulation takes one step per frame. rate 30, 60 or 120: the whole simulation (CPU particles, CPU topology, World Field, timeline, spawns, and in the engines GPU particles and fluids, run once per step with that step's inputs) runs in whole steps of 1/rate s of effect time, so the same effect gives the same result at any frame rate. maxSteps (1-16, default 4): the most steps one frame may run; time beyond that is dropped and the effect falls behind. Drawing is interpolated between the last two steps (one step of delay; the game can turn it off per effect); a renderer whose Draw Matrix is the Owner Matrix (or Owner Matrix in a Matrix Multiply or Transform Parent) is drawn at the owner's present pose every frame, while particles emitted at the owner in world space are placed once per step. The timeline's Game FPS previews the effect at a game frame rate. Omit both to read; pass rate and/or maxSteps to set (undoable).")]
    public static async Task<string> FixedStep(ActiveGraphProvider graphs,
        [Description("0 (off), 30, 60 or 120; omit to keep.")] int? rate = null,
        [Description("1 to 16; omit to keep.")] int? maxSteps = null) =>
        await ChatMcpExecution.InvokeAsync(() =>
        {
            var graph = graphs.Graph;
            try
            {
                if (rate is not null || maxSteps is not null)
                    graph.SetRootFixedStep(rate ?? graph.FixedStepRate, maxSteps ?? graph.FixedStepMaxSteps);
            }
            catch (InvalidDataException ex) { throw new McpException(ex.Message); }
            return JsonSerializer.Serialize(Describe(graph), JsonOptions);
        });

    private static object Describe(GraphWorkspaceViewModel graph) => new
    {
        rate = graph.FixedStepRate,
        maxSteps = graph.FixedStepMaxSteps,
        stepSeconds = graph.FixedStepRate == FixedStepSettings.Off ? 0 : 1.0 / graph.FixedStepRate,
        rates = FixedStepSettings.Rates.Prepend(FixedStepSettings.Off)
    };
}
