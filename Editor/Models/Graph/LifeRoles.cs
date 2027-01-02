namespace LiberaFx.Models.Graph;

/// <summary>Which Signals a card only passes on (node JSON "passes" at an output, #648).</summary>
public static class SignalPasses
{
    /// <summary>The inputs whose Signal comes out at this output; none: a Signal starts here. An output that the file does not list,
    /// such as a further one of Sequence, and no output at all stand for every output of the card.</summary>
    public static IReadOnlyList<string> Of(GraphNodeKind kind, string? output = null)
    {
        var ports = GraphNodeDefinition.Find(kind)?.OutputPorts ?? [];
        return ports.FirstOrDefault(port => port.Id == output) is { } listed ? listed.Passes : [.. ports.SelectMany(port => port.Passes).Distinct()];
    }
}
