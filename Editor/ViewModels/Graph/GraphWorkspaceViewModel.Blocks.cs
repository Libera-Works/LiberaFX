using System.Text.Json;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Project;
using LiberaFx.Services.Settings;

namespace LiberaFx.ViewModels.Graph;

public sealed partial class GraphWorkspaceViewModel
{
    /// <summary>A part of the open graph that gets a frame: what it is called, what it does, and its cards.</summary>
    public sealed record GraphBlock(string Title, string Text, IReadOnlyList<Guid> Nodes);

    /// <summary>What <see cref="DivideIntoBlocks"/> has made: the frames, the names that go between them, and how many cards are in no frame.</summary>
    public sealed record GraphBlocksMade(IReadOnlyList<Guid> Frames, IReadOnlyList<string> Names, int Outside);

    /// <summary>Whether two frames of the open graph hold cards, so that it can be divided by them.</summary>
    public bool CanDivideByFrames => !IsReadOnly && !IsCodeGraph && Nodes.Any(node => node.IsComment) && FramesOfCards().Values.Distinct().Skip(1).Any();

    // As a comment that is moved takes its cards along (GetMoveTargets). Of two frames in each other the smaller one.
    private Dictionary<Guid, Guid> FramesOfCards()
    {
        var comments = Nodes.Where(node => node.IsComment).OrderBy(node => node.CommentWidth * node.CommentHeight).ToArray();
        var frames = new Dictionary<Guid, Guid>();
        foreach (var node in Nodes)
            if (!node.IsComment && !node.IsExpressionNode && comments.FirstOrDefault(comment => node.X >= comment.X && node.Y >= comment.Y &&
                    node.X + node.RenderedWidth <= comment.X + comment.CommentWidth && node.Y + node.RenderedHeight <= comment.Y + comment.CommentHeight) is { } frame)
                frames[node.Id] = frame.Id;
        return frames;
    }

    /// <summary>
    /// #358: the frames that are drawn become the parts of the graph: their values go to each other by name and not by wire, and the
    /// cards are placed anew. <paramref name="more"/> draws frames first, around cards named by ID. One undo step; what the graph
    /// calculates stays the same (<see cref="GraphDivision"/>).
    /// </summary>
    public GraphBlocksMade DivideIntoBlocks(IReadOnlyList<GraphBlock>? more = null)
    {
        if (!CanCreateNode(new("NamedRerouteUsage"), out var reason)) throw new InvalidOperationException(reason);
        var document = CreateSnapshot();
        var level = OpenLevel(document);
        var frames = FramesOfCards();
        var nodes = level.Nodes.ToList();
        var comment = GraphNodeDefinition.Find(GraphNodeKind.Comment)!;
        var named = new HashSet<Guid>();
        // The new frames stand below the old ones, in the given order.
        var bottom = nodes.Select(node => node.Y).DefaultIfEmpty(0).Max() + 1;
        foreach (var block in more ?? [])
        {
            if (string.IsNullOrWhiteSpace(block.Title)) throw new ArgumentException("Every block needs a title.");
            if (block.Nodes.Count == 0) throw new ArgumentException($"Block '{block.Title}' has no node.");
            var frame = new GraphNodeSnapshot(Guid.NewGuid(), comment.Kind, block.Title, nodes.Min(node => node.X), bottom++, comment.PortType, comment.PortCategory,
                Parameters: [new("text", "string", JsonSerializer.SerializeToElement(block.Text))]);
            foreach (var id in block.Nodes)
            {
                var card = Nodes.FirstOrDefault(node => node.Id == id) ?? throw new ArgumentException($"Block '{block.Title}': the open graph has no node {id}.");
                if (card.IsComment) throw new ArgumentException($"Block '{block.Title}': '{card.Name}' is a comment. Name the cards that stand in the block.");
                if (!named.Add(id)) throw new ArgumentException($"'{card.Name}' is in two blocks.");
                frames[id] = frame.Id;
            }
            nodes.Insert(0, frame);
        }
        if (frames.Values.Distinct().Count() < 2)
            throw new InvalidOperationException(LocalizationService.Shared.Get("Messages.DivideNeedsFrames"));
        var divided = GraphDivision.Divide(level with { Nodes = nodes }, frames, [], true, out var inside);
        ValidateSnapshot(ReplaceGraph(document, _graphPath, 0, divided));
        ReplaceLevel(document, divided, LocalizationService.Shared.Get("Messages.History.DivideGraph"));
        var made = new GraphBlocksMade([.. divided.Nodes.Where(node => inside.Values.Contains(node.Id)).OrderBy(node => node.Y).ThenBy(node => node.X).Select(node => node.Id)],
            [.. divided.Nodes.Where(node => node.Kind.Value == "NamedRerouteUsage").Select(node => node.Parameters!.Single(value => value.Id == "name").Value.GetString()!).Distinct()],
            divided.Nodes.Count(node => node.Kind != GraphNodeKind.Comment && node.ExpressionOwner is null && !inside.ContainsKey(node.Id)));
        ReportStatus(LocalizationService.Shared.Get(made.Outside == 0 ? "Messages.GraphDivided" : "Messages.GraphDividedOutside", made.Frames.Count, made.Names.Count, made.Outside));
        return made;
    }
}
