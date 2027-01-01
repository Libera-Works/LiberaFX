using System.ComponentModel;
using System.Text.Json;
using LiberaFx.Models.Graph;
using LiberaFx.Converter.Cpu;
using LiberaFx.ViewModels.Graph;
using ModelContextProtocol;
using ModelContextProtocol.Server;

namespace LiberaFx.Services.Mcp;

// #128 (docs/site/render-graph.md "Which way it faces"): what drives a renderer's orientation. Only read: a graph is wired by its author (#347).
[McpServerToolType]
public sealed class RenderGraphOrientationMcpTools
{
    private static readonly JsonSerializerOptions JsonOptions = new(JsonSerializerDefaults.Web);

    [McpServerTool(Name = "libera_render_graph_orientation", ReadOnly = true, OpenWorld = false)]
    [Description("Read what drives a renderer's orientation: for each orientation pin of its Render Output (sprite Right / Up, model X / Y / Z Axis, ribbon Normal) the upstream nodes (empty = not connected: the pin's default), the Render Particle / Render View / Render Context values they read, and for a ribbon the Ribbon renderer's own facing that points without a Normal fall back to (camera, fixedUp or crossRibbon). A connected pin always wins over the renderer's own facing. Also lists the presets the renderer offers.")]
    public static Task<string> Read(ActiveGraphProvider graphs,
        [Description("Renderer node GUID in the open graph (CPU / GPU sprite, model or ribbon renderer, Direct Draw renderer card).")] string nodeId) =>
        Execute(() => Describe(graphs.Graph, Node(graphs.Graph, nodeId)));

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
            ribbonFallback = summary.RibbonFallback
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
