using System.ComponentModel;
using System.Text.Json;
using LiberaFx.Models.Graph;
using LiberaFx.Converter.Cpu;
using LiberaFx.ViewModels.Graph;
using ModelContextProtocol;
using ModelContextProtocol.Server;

namespace LiberaFx.Services.Mcp;

// #128 (docs/site/render-graph.md "Orientation presets"): what drives a renderer's orientation, and presets that rewire it.
[McpServerToolType]
public sealed class RenderGraphPresetMcpTools
{
    private static readonly JsonSerializerOptions JsonOptions = new(JsonSerializerDefaults.Web);

    [McpServerTool(Name = "libera_render_graph_orientation", ReadOnly = true, OpenWorld = false)]
    [Description("Read what drives a renderer's orientation: for each orientation pin of its Render Output (sprite Right / Up, model X / Y / Z Axis, ribbon Normal) the upstream nodes (empty = not connected: the pin's default), the Render Particle / Render View / Render Context values they read, and for a ribbon the Ribbon renderer's own facing that points without a Normal fall back to (camera, fixedUp or crossRibbon). A connected pin always wins over the renderer's own facing. Also lists the presets the renderer offers.")]
    public static Task<string> Read(ActiveGraphProvider graphs,
        [Description("Renderer node GUID in the open graph (CPU / GPU sprite, model or ribbon renderer, Direct Draw renderer card).")] string nodeId) =>
        Execute(() => Describe(graphs.Graph, Node(graphs.Graph, nodeId)));

    [McpServerTool(Name = "libera_render_graph_preset", Destructive = false, OpenWorld = false)]
    [Description("Apply an orientation preset to a renderer's Render Graph as one undoable edit; only its orientation pins are wired anew. Sprites: cameraBillboard, particleFacing, stretchBySpeed, targetLookAt. Models: drawMatrixOrientation, targetLookAt. Ribbons: faceCamera, faceTarget, alongGround, drawFacing. target: the position for target presets. In the help: what each wires, and how to make streaks longer.")]
    [McpToolHelp("Apply an orientation preset to a renderer's Render Graph as one undoable edit. It rewires only the orientation pins of Render Output with ordinary nodes (Facing, Roll Axes, Orient Axes, Ribbon Facing, vector math) and removes nodes that fed only those pins; other pins stay. Sprites: cameraBillboard (Facing Camera, roll by Rotation), particleFacing (Facing Velocity), stretchBySpeed (Facing Velocity plus Size x (1, 1 + speed x 0.05): streaks longer when fast; it also rewires Size. 0.05 suits fast sparks: at 2 m/s the streak is only 10 % longer, so for slow ones raise b of the Multiply node, for example to 1), targetLookAt (Facing Target). Models: drawMatrixOrientation (Orient Axes, the default), targetLookAt (Z toward the target, Y up). Ribbons (CPU and GPU particle ribbons, Direct Draw ribbon cards): faceCamera, faceTarget, alongGround (Ribbon Facing Axis (0, 1, 0): flat on the ground), drawFacing (Normal unconnected: the Ribbon renderer's Camera facing / Fixed up). target: the Target position for target presets (effect space, default 0, 1, 0). Returns the new orientation summary.")]
    public static Task<string> Apply(ActiveGraphProvider graphs,
        [Description("Renderer node GUID in the open graph.")] string nodeId,
        [Description("Preset id, for example faceCamera.")] string preset,
        [Description("Target position [x, y, z] for targetLookAt / faceTarget; omit for (0, 1, 0).")] double[]? target = null) =>
        Execute(() =>
        {
            var graph = graphs.Graph;
            var node = Node(graph, nodeId);
            graph.ApplyRenderGraphPreset(node, preset, target);
            return Describe(graph, node);
        });

    private static GraphNodeViewModel Node(GraphWorkspaceViewModel graph, string nodeId) =>
        Guid.TryParse(nodeId, out var id) && graph.Nodes.FirstOrDefault(node => node.Id == id) is { } node
            ? node : throw new ArgumentException("nodeId must be the GUID of a node in the open graph.");

    private static object Describe(GraphWorkspaceViewModel graph, GraphNodeViewModel node)
    {
        var snapshot = new GraphNodeSnapshot(node.Id, node.BaseDefinition.Kind, node.Name, node.X, node.Y,
            node.BaseDefinition.PortType, node.BaseDefinition.PortCategory, node.Curve, node.ChildGraph, node.Parameters);
        var summary = RenderGraphOrientationSummary.Describe(snapshot)
            ?? throw new ArgumentException($"'{node.Name}' has no orientation pins (no sprite, model or ribbon Render Graph).");
        return new
        {
            nodeId = node.Id,
            slots = summary.Slots.Select(slot => new { id = slot.Id, name = slot.Name, connected = slot.Sources.Count != 0, sources = slot.Sources }),
            reads = summary.Reads,
            ribbonFallback = summary.RibbonFallback,
            presets = RenderGraphPresets.For(node.Definition.Kind).Select(preset => new { id = preset.Id, name = preset.Name })
        };
    }

    private static async Task<string> Execute(Func<object> action) =>
        await ChatMcpExecution.InvokeAsync(() =>
        {
            try { return JsonSerializer.Serialize(action(), JsonOptions); }
            catch (Exception ex) when (ex is ArgumentException or InvalidOperationException or InvalidDataException)
            { throw new McpException(ex.Message); }
        });
}
