using System.ComponentModel;
using System.Text.Json;
using System.Text.Json.Nodes;
using LiberaFx.Converter.Language;
using LiberaFx.Models.Graph;
using LiberaFx.ViewModels.Graph;
using ModelContextProtocol;
using ModelContextProtocol.Server;

namespace LiberaFx.Services.Mcp;

// #612: a Code node for an assistant is its text and its pins. The nodes behind it follow from the text, so no tool shows or changes them.
public sealed partial class LiberaFxMcpTools
{
    [McpServerTool(Name = "libera_graph_set_code", Destructive = false, OpenWorld = false)]
    [Description("Write the whole text of a Code node, as one undoable edit: a calculation as lines instead of many cards. Without nodeId a new one is made, or the one whose text is open takes it. A text with a mistake changes nothing; the answer names every mistake with its line and column. Returns the node ID and its pins with the IDs for libera_graph_connect_nodes.")]
    [McpToolHelp("One line for each value. 'name : input Type = value' is an input (Scalar, Int, Bool, Vector2, Vector3, Vector4, Color, Matrix), 'output name = value' an output, 'name = value' a value that other lines read by its name; the order of the lines does not matter. // begins a comment. Calculations: + - * /, brackets, calls of nodes such as clamp(x, 0, 1) or noise3d(position, frequency: 2), vectors (x, y, z), parts such as velocity.x. Conditions: < <= == != >= >, and, or, not, and 'condition ? a : b', which calculates both sides. Turns: sum 8 { n = index + 1; sin(x * n) / n }, also average, min and max: 1 to 64 turns, index from 0, the last line is the value of a turn, a line break or ; between lines. In the graph of a Procedural Texture or Material every value is a picture: the same calls mean the image nodes (sin(x), max(a, b), vector2(x, y)), what only a picture has begins with image. (image.uv, image.textureSample(uv: …), image.noise(…)), s.alpha or s.x is one channel, and there are no conditions: step(x, edge) gives 1 from the edge on. No Signals, no curves and no nodes with a graph inside: put their cards outside and bring the value in by an input. A pin keeps its ID and its wires while its name stays; a wire whose pin is gone is removed and returned in lostWires. libera_graph_read shows the text of a Code node as childGraph.code.")]
    public static Task<string> SetCode(ActiveGraphProvider activeGraph,
        [Description("The complete text, with \\n between the lines.")] string code,
        [Description("GUID of a Code node in the current graph. Omit it to make a new one.")] string? nodeId = null,
        [Description("Name of the card. Omit it to keep the name.")] string? name = null,
        [Description("Horizontal graph coordinate of a new node.")] double? x = null,
        [Description("Vertical graph coordinate of a new node.")] double? y = null) =>
        EditGraph(activeGraph, graph =>
        {
            if (string.IsNullOrWhiteSpace(code)) throw new McpException("code is the whole text and must not be empty.");
            if (x.HasValue != y.HasValue) throw new McpException("Provide both x and y, or neither.");
            Guid[] path;
            IReadOnlyList<string> lost = [];
            if (nodeId is null && !graph.IsCodeGraph)
            {
                if (!graph.CanCreateCode) throw new McpException("A Code node cannot be made in the open graph.");
                RequireCode(code, Guid.NewGuid(), null, graph.CurrentPlace);
                var made = graph.CreateCodeNode(code, x, y, name);
                path = [.. graph.GraphPath, made.Id];
            }
            else
            {
                if (x is not null) throw new McpException("x and y are for a new node; libera_graph_move_node moves one.");
                path = nodeId is null ? [.. graph.GraphPath] : graph.CodePath(FindNode(graph, nodeId)) ??
                    throw new McpException($"'{nodeId}' is no Code node. Omit nodeId to make a new one.");
                RequireCode(code, path[^1], graph.CodeAt(path), graph.CodePlaceOf(path));
                lost = graph.SetWholeCode(path, code, name);
            }
            var answer = EncodeCode(graph.CodeAt(path)!, withText: false);
            answer["nodeId"] = path[^1];
            if (lost.Count > 0) answer["lostWires"] = new JsonArray([.. lost.Select(wire => (JsonNode)wire)]);
            return answer.ToJsonString(JsonOptions);
        });

    /// <summary>Reads a text and names all of its mistakes, in English as every answer of a tool.</summary>
    private static CodeRead RequireCode(string code, Guid card, GraphSnapshot? before, NodePlace? place, string where = "")
    {
        var read = CodeText.Read(code, card, before, place);
        if (!read.HasMistakes) return read;
        throw new McpException($"{where}The text has mistakes, and nothing was changed.\n" + string.Join('\n', read.Problems.Where(problem => problem.Kind != EffectProblemKind.Note)
            .Select(problem => $"line {problem.Line}, column {problem.Column}: {problem.Message}")));
    }

    /// <summary>A Code node as an assistant reads it.</summary>
    private static JsonObject EncodeCode(GraphSnapshot graph, bool withText = true)
    {
        JsonArray Pins(Func<GraphNodeKind, bool> isPin, Func<Guid, string> id) => new([.. graph.Nodes.Where(node => isPin(node.Kind))
            .Select(node => (JsonNode)new JsonObject { ["id"] = id(node.Id), ["name"] = node.Name, ["type"] = node.PortType })]);
        var result = new JsonObject();
        if (withText) result["code"] = graph.Code;
        result["inputs"] = Pins(GroupBoundarySchema.IsInput, GroupBoundarySchema.InputPortId);
        result["outputs"] = Pins(GroupBoundarySchema.IsOutput, GroupBoundarySchema.OutputPortId);
        if (graph.Nodes.Any(node => EffectReader.IsClosed(node.Kind)) && ReadAgain(graph) is { HasMistakes: true } read)
            result["mistakes"] = new JsonArray([.. read.Problems.Where(problem => problem.Kind != EffectProblemKind.Note).Select(problem => (JsonNode)$"line {problem.Line}, column {problem.Column}: {problem.Message}")]);
        return result;
    }

    // An answer has the graph and not its place, and a text whose calls are all mistakes has no node that tells it. The reading that gives the nodes of the graph is the right one.
    private static CodeRead ReadAgain(GraphSnapshot graph)
    {
        foreach (var place in new[] { NodePlace.CpuUpdate, NodePlace.ProceduralMaterial, NodePlace.ProceduralTexture })
            if (CodeText.Read(graph.Code!, Guid.Empty, graph, place) is var read && read.Graph.Nodes.Select(node => node.Kind).SequenceEqual(graph.Nodes.Select(node => node.Kind))) return read;
        return CodeText.Read(graph.Code!, Guid.Empty, graph);
    }

    /// <summary>The id of a pin that a plan names by what the text calls it.</summary>
    private static string? CodePort(GraphSnapshot? code, string? port, bool isInput)
    {
        if (code is null) return port;
        var pins = code.Nodes.Where(node => isInput ? GroupBoundarySchema.IsInput(node.Kind) : GroupBoundarySchema.IsOutput(node.Kind)).ToArray();
        string Id(GraphNodeSnapshot node) => isInput ? GroupBoundarySchema.InputPortId(node.Id) : GroupBoundarySchema.OutputPortId(node.Id);
        if (port is null) return pins is [var only] ? Id(only) : throw new McpException($"The Code node has more than one {(isInput ? "input" : "output")}: name one of {string.Join(", ", pins.Select(pin => pin.Name))}.");
        return pins.FirstOrDefault(node => node.Name == port) is { } named ? Id(named)
            : throw new McpException($"The Code node has no {(isInput ? "input" : "output")} '{port}'. It has: {string.Join(", ", pins.Select(pin => pin.Name))}.");
    }
}
