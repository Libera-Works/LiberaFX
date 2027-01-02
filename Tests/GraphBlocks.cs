using System.Text.Json;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Project;

/// <summary>
/// The blocks of a graph that a test makes (#358), as a person divides a large graph: each block has a comment frame
/// with a title, and a value that another block uses goes there by name (a Named Reroute), not by a long wire. A node that only
/// reads the particle or the emitter is repeated in each block that uses it.
/// </summary>
internal sealed class GraphBlocks
{
    private readonly List<(string Title, string Text)> _blocks = [];
    private readonly Dictionary<Guid, string> _block = [];
    private string? _current;

    public void Begin(string title, string text)
    {
        if (_blocks.All(block => block.Title != title)) _blocks.Add((title, text));
        _current = title;
    }

    public void Take(Guid node) { if (_current is { } title) _block[node] = title; }

    public GraphSnapshot Build(IReadOnlyList<GraphNodeSnapshot> all, IReadOnlyList<GraphConnectionSnapshot> wires)
    {
        if (_blocks.Count == 0) return new(SnapshotLayout.Arrange(all, wires), wires.ToArray());
        // The nodes from before the first block, such as the output of the stage, end in the last one.
        var comment = GraphNodeDefinition.Find(GraphNodeKind.Comment)!;
        var frames = _blocks.ToDictionary(block => block.Title, block => new GraphNodeSnapshot(Guid.NewGuid(), comment.Kind, block.Title, 0, 0, comment.PortType, comment.PortCategory,
            Parameters: [new("text", "string", JsonSerializer.SerializeToElement(block.Text))]));
        var cards = all.Select(node => node with { X = 0, Y = 0 }).ToArray();
        return GraphDivision.Divide(new([.. cards, .. _blocks.Select(block => frames[block.Title])], wires.ToArray()),
            cards.Where(node => node.Kind != GraphNodeKind.Comment).ToDictionary(node => node.Id, node => frames[_block.GetValueOrDefault(node.Id, _blocks[^1].Title)].Id), [], true, out _);
    }
}
