using System.Text.Json;
using LiberaFx.Models.Graph;

namespace LiberaFx.ViewModels.Graph;

// The line for people on the overview page (#138, #628). It is no data of its own: it is the first line of the top comment card of the Effect Graph.
// A comment with cards inside (a frame, #358) speaks of these cards, not of the effect, and is passed over.
public sealed partial class GraphWorkspaceViewModel
{
    private GraphNodeSnapshot? EffectCommentCard
    {
        get
        {
            var nodes = _document.CreateSnapshot().Nodes;
            return nodes.Where(node => node.Kind == GraphNodeKind.Comment && CommentLine(node).Text.Length > 0 && !IsFrame(node))
                .OrderBy(node => node.Y).ThenBy(node => node.X).FirstOrDefault();

            bool IsFrame(GraphNodeSnapshot comment)
            {
                var area = new Avalonia.Rect(comment.X, comment.Y, Number(comment, "width"), Number(comment, "height"));
                return nodes.Any(node => node.Kind != GraphNodeKind.Comment && !GraphLayers.IsHidden(node.Kind) && area.Contains(new Avalonia.Point(node.X, node.Y)));
            }
        }
    }

    private static double Number(GraphNodeSnapshot card, string id) =>
        (card.Parameters?.FirstOrDefault(value => value.Id == id)?.Value ?? GraphNodeDefinition.Find(card.Kind)!.Parameters.First(value => value.Id == id).DefaultValue).GetDouble();

    public string EffectComment => EffectCommentCard is { } card ? CommentLine(card).Text : "";

    /// <summary>The page itself is the canvas of the document's root. A line of HTML is changed in its card.</summary>
    public bool CanEditEffectComment => IsRootOverview && !IsReadOnly && (EffectCommentCard is not { } card || Format(card) != CommentFormat.Html);

    public void SetEffectComment(string text)
    {
        text = text.ReplaceLineEndings(" ").Trim();
        if (!CanEditEffectComment || text == EffectComment) return;
        if (EffectCommentCard is { } card)
        {
            var (_, index, before) = CommentLine(card);
            var lines = Source(card).Split('\n').ToList();
            if (text.Length > 0) lines[index] = before + text;
            else lines.RemoveAt(index);
            var node = GetNode(card.Id);
            if (lines.All(string.IsNullOrWhiteSpace)) DeleteNode(node);
            else node.CommentText = string.Join('\n', lines);
            return;
        }
        // Above the graph, at its left.
        var cards = CreateSnapshot().Nodes.Where(node => !GraphLayers.IsHidden(node.Kind)).ToArray();
        var (x, y) = cards.Length == 0 ? (0, 0) : (cards.Min(node => node.X), cards.Min(node => node.Y) - 40 -
            GraphNodeDefinition.Find(GraphNodeKind.Comment)!.Parameters.First(value => value.Id == "height").DefaultValue.GetDouble());
        ApplyPlan(new([new("comment", GraphNodeKind.Comment, "Comment", x, y) { Values = new Dictionary<string, JsonElement> { ["text"] = JsonSerializer.SerializeToElement(text) } }],
            [], GraphLayoutMode.Manual));
        SelectNode(null);
    }

    private static string Source(GraphNodeSnapshot card) =>
        card.Parameters?.FirstOrDefault(value => value.Id == "text")?.Value is { ValueKind: JsonValueKind.String } text ? text.GetString()! : "";

    private static CommentFormat Format(GraphNodeSnapshot card) =>
        card.Parameters?.FirstOrDefault(value => value.Id == "format")?.Value is { ValueKind: JsonValueKind.Number } format && format.TryGetInt32(out var value) &&
        Enum.IsDefined((CommentFormat)value) ? (CommentFormat)value : CommentFormat.Text;

    /// <summary>The first line with text, where it stands, and the marks before it that belong to Markdown ("## ").</summary>
    private static (string Text, int Index, string Before) CommentLine(GraphNodeSnapshot card)
    {
        var format = Format(card);
        var source = Source(card);
        if (format == CommentFormat.Html)
            return (CommentMarkup.Parse(source, format).Select(block => string.Concat(block.Spans.Select(span => span.Text)).Trim()).FirstOrDefault(line => line.Length > 0) ?? "", 0, "");
        var lines = source.Split('\n');
        var index = Array.FindIndex(lines, line => line.Trim().Length > 0);
        if (index < 0) return ("", 0, "");
        var text = lines[index].Trim();
        if (format == CommentFormat.Text) return (text, index, "");
        var plain = text.TrimStart('#', '>', ' ');
        return (string.Concat(CommentMarkup.Parse(plain, format).SelectMany(block => block.Spans).Select(span => span.Text)).Trim(), index, text[..^plain.Length]);
    }
}
