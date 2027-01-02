using System.ComponentModel;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Figures;
using LiberaFx.ViewModels.Graph;
using ModelContextProtocol.Server;

namespace LiberaFx.Services.Mcp;

// #362: an assistant says what a figure shows, in numbers; LIBERA FX draws it.
[McpServerToolType]
public sealed class CommentFigureMcpTools
{
    [McpServerTool(Name = "libera_comment_set_figure", Destructive = false, OpenWorld = false)]
    [Description("Draw a figure in a comment node of the active editing level, as one undoable edit: you give what to draw, LIBERA FX draws it. figure is JSON, for example {\"title\":\"Fade\",\"x\":[0,1],\"items\":[{\"plot\":\"1 - x * x\",\"label\":\"alpha\"}]}; empty removes it. In the help: lines, points, arrows, texts, colours and limits.")]
    [McpToolHelp("figure is one object or a list of up to 4, drawn one below the other. An object has \"items\" (1 to 32) and, if wanted, \"title\", \"x\" and \"y\" (the ranges of the axes, [low, high]; without them they fit what is drawn), \"axes\" (true; false for a sketch without scales) and \"equal\" (false; true for the same scale on both axes, so that a circle is round). An item is one of: {\"plot\": \"sin(x * 3) * 0.5\"}, a formula of x in the language of the fields, which gives one number and needs \"x\" of the figure; {\"line\": [[0, 0], [1, 1]]} with 2 to 512 places; {\"points\": [[0, 0]]} with 1 to 512; {\"arrow\": [[0, 0], [1, 1]]}, from and to; {\"text\": \"start\", \"at\": [0, 0]}. All but a text can have a \"label\", written in its colour above the figure; a text stands above its place. \"color\" is accent (the usual one), red, green, blue or grey; they follow the theme. All figures of a comment together are at most 16384 characters. A figure is small, 160 to 320 pixels wide with the width of the comment: a few lines and short labels. The image of a comment stays. The data is in the parameter figure of the node (libera_graph_read), so a figure can be changed later. Make the comment first with libera_graph_create_node, kind Comment, and put its text in text.")]
    public static Task<string> Set(ActiveGraphProvider graphs,
        [Description("GUID of the comment node.")] string nodeId,
        [Description("The figure as JSON; empty removes it.")] string figure) =>
        ChatMcpExecution.AnswerAsync(() =>
        {
            var graph = graphs.Graph;
            if (!Guid.TryParse(nodeId, out var id) || graph.Nodes.FirstOrDefault(node => node.Id == id) is not { } comment)
                throw new ArgumentException("nodeId is not a node of the active editing level.");
            if (!comment.IsComment) throw new ArgumentException($"'{comment.Name}' is no comment.");
            var figures = CommentFigure.Parse(figure);
            foreach (var plot in figures.SelectMany(item => item.Items).Where(item => item.Shape == FigureShape.Plot)) FigurePlot.Check(plot.Text);
            graph.SetParameter(comment, CommentFigure.ParameterId, CommentFigure.ToValue(figures));
            return new { nodeId = comment.Id, figures = figures.Count, items = figures.Sum(item => item.Items.Count) };
        });
}
