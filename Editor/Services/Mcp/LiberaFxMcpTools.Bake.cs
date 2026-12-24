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
    [Description("Bake a node of the current graph as one undoable edit: a Simulation Field (velocity grid), an SDF Field (distance grid), a Flow Map Field (a PNG beside the saved project) or a Point Set Output (its points at 0 s). clear=true goes back to live. Returns the bake status or the PNG path. In the help: what each kind stores and which sets cannot be frozen.")]
    [McpToolHelp("Bake a Simulation Field node of the current graph (the World Field graph): runs the effect headless from 0 s at 1/60 s steps for the node's Bake Seconds, stores the velocity grid on the node as LFBK baked data and turns Play Baked on (one undoable edit). Something in the effect must read the field while baking. clear=true removes the baked data and plays live again. An SDF Field node bakes its SDF Shape chain (or its bakeMesh OBJ file, relative to the saved project) into a distance grid and sets source to Baked; clear sets it back to Shapes. A Flow Map Field node instead samples its Bake from World Field at Bake at time over its world rectangle and writes Baked/<node>.png next to the saved project (RG signed-normalized, 0.5 = zero) and sets its Scale; import the PNG into the engine (linear) and set Texture. A Point Set Output node (Attribute graph) freezes its set as built at 0 s (positions, normals, colours after Point Attributes, uv0, primitives) into frozenData and turns useFrozen on, so the package carries those points instead of the source; curves and engine-fed sets (Engine Mesh, Skeletal Mesh, Engine Spline, External Points) cannot be frozen; clear turns useFrozen off. Returns the bake status or the PNG path.")]
    public static async Task<string> BakeField(
        ActiveGraphProvider activeGraph,
        [Description("The Simulation Field, SDF Field, Flow Map Field or Point Set Output node's ID.")] string nodeId,
        [Description("true: remove the baked data instead of baking.")] bool clear = false)
    {
        try
        {
            var bake = await ChatMcpExecution.InvokeAsync(async () =>
            {
                var graph = activeGraph.Graph;
                var node = FindNode(graph, nodeId);
                if (graph.CanBakeFlowMap(node))
                {
                    if (clear) throw new McpException("A Flow Map bake is a texture file; there is nothing to clear.");
                    var png = await graph.BakeFlowMapAsync(node);
                    return JsonSerializer.Serialize(new { nodeId, baked = true, texture = png,
                        next = "Import the PNG into the engine as a linear texture and set the node's Texture (assetPath) to it." }, JsonOptions);
                }
                if (!graph.CanBakeField(node)) throw new McpException("Only a Simulation Field, SDF Field, Flow Map Field or Point Set Output node in an editable graph can be baked.");
                if (clear) graph.ClearFieldBake(node);
                else await graph.BakeFieldAsync(node);
                return JsonSerializer.Serialize(new { nodeId, baked = !clear, status = graph.FieldBakeStatus(node) }, JsonOptions);
            });
            return await bake;
        }
        catch (Exception ex) when (ex is InvalidDataException or InvalidOperationException or IOException or UnauthorizedAccessException or DllNotFoundException)
        {
            throw new McpException(ex.Message);
        }
    }
}
