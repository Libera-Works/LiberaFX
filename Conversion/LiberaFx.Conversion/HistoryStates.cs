using System.Text.Json;
using System.Text.Json.Nodes;

namespace LiberaFx.Conversion;

/// <summary>The states of a block of the Undo history that was written by an earlier version. A state is converted when somebody goes
/// back to it: that costs one graph, and the other states stay as they are, in the file, too.</summary>
/// <param name="data">The compressed block (#417).</param>
/// <param name="version">The version of the graphs in the block.</param>
public sealed class HistoryStates(ConversionChain chain, byte[] data, int uncompressedBytes, int version)
{
    private readonly List<HistoryBlock.Entry> _entries = HistoryBlock.Read(data, uncompressedBytes);

    public int Count => _entries.Count;

    /// <summary>The state in today's form as JSON; null when it is damaged. It takes the changes since the last whole state.</summary>
    public byte[]? Read(int index)
    {
        if (index < 0 || index >= Count) return null;
        var first = index;
        while (first > 0 && !_entries[first].Whole) first--;
        try
        {
            JsonObject? graph = null;
            for (var at = first; at <= index; at++)
            {
                if (_entries[at].Data is not { } state) return null; // nothing can stand on a state that is damaged
                var json = JsonNode.Parse(state, null, ConversionChain.Reading)!.AsObject();
                graph = at == first ? json : GraphDelta.Apply(graph!, json);
            }
            chain.ConvertGraph(graph!, version);
            return JsonSerializer.SerializeToUtf8Bytes(graph, ConversionChain.Writing);
        }
        // A change that does not fit the state before it. The author can still go back to the other states.
        catch (Exception ex) when (ex is not OutOfMemoryException) { return null; }
    }
}
