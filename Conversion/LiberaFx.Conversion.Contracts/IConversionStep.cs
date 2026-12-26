using System.Text.Json.Nodes;

namespace LiberaFx.Conversion;

/// <summary>
/// #564: turns a file of one version into the next one, one node at a time, on the raw JSON. What it needs to know about nodes it
/// carries as a frozen table of its own. The rules: docs/design/file-conversion.md.
/// </summary>
public interface IConversionStep
{
    /// <summary>A short name for the report and for sealed cards. It never changes after a release.</summary>
    string Id { get; }

    /// <summary>One line for the author: what this step changes.</summary>
    string Title { get; }

    /// <summary>
    /// Whether this node has the form that the step converts. Until the RC, when every file says version 1, this is all that finds old
    /// nodes, so it must be false for what <see cref="Convert"/> makes.
    /// </summary>
    bool IsOldForm(JsonObject node);

    /// <summary>
    /// Converts <paramref name="node"/>, a node of <paramref name="level"/> that <see cref="IsOldForm"/> accepts. Its inner graphs are
    /// converted already. It may change the node, the graph inside, the nodes and wires beside it. The node's id and the pins that its
    /// wires use stay, or a line of the report names the node. An exception (best a <see cref="CouldNotConvertException"/>, whose
    /// message the author reads) puts everything back, and the node becomes a sealed card.
    /// </summary>
    void Convert(GraphLevel level, JsonObject node);
}

/// <summary>The step cannot convert this node. The message is for the author, in English, and says why.</summary>
public sealed class CouldNotConvertException(string message) : Exception(message);

public enum ConversionNoteKind
{
    /// <summary>Converted, and it plays the same.</summary>
    Changed,
    /// <summary>Converted, but the author should look at it.</summary>
    PleaseCheck,
    /// <summary>Kept as a sealed card. Only the frame writes this one.</summary>
    CouldNotConvert
}
