using System.Text.Json;
using System.Text.Json.Nodes;

namespace LiberaFx.Conversion;

/// <summary>The states of a block of the Undo history that was written by an earlier version. A state is converted when somebody goes
/// back to it: that costs one graph, and the other states stay as they are, in the file, too.</summary>
public sealed class HistoryStates
{
    private readonly ConversionChain _chain;
    private readonly List<HistoryBlock.Entry> _entries;
    private readonly int _version;

    private HistoryStates(ConversionChain chain, List<HistoryBlock.Entry> entries, int version) => (_chain, _entries, _version) = (chain, entries, version);

    /// <summary>The block, or null when its graphs are in today's form and the normal reader takes them.</summary>
    /// <param name="data">The compressed block (#417).</param>
    /// <param name="version">The version of the graphs in the block.</param>
    public static HistoryStates? OpenOld(ConversionChain chain, byte[] data, int uncompressedBytes, int version)
    {
        if (version == chain.CurrentVersion && !chain.HasPractice) return null;
        chain.CheckVersion(version);
        var entries = HistoryBlock.Read(data, uncompressedBytes);
        // The numbers say nothing until the RC, so the nodes have to be looked at: those that a state brought are enough.
        return version != chain.CurrentVersion || entries.Any(entry => Parse(entry) is { } json && GraphDelta.NodesIn(json, entry.Whole).Any(chain.IsPracticeForm))
            ? new(chain, entries, version) : null;
    }

    public int Count => _entries.Count;

    /// <summary>Whether the bytes of the state are whole. It may still fail to convert.</summary>
    public bool Has(int index)
    {
        if (index < 0 || index >= Count) return false;
        for (var at = index; ; at--)
        {
            if (_entries[at].Data is null) return false;
            if (_entries[at].Whole) return true;
            if (at == 0) return false;
        }
    }

    /// <summary>Whether a text stands anywhere in the block, for example the name of a kind of node.</summary>
    public bool Mentions(string text)
    {
        var bytes = System.Text.Encoding.UTF8.GetBytes(text);
        return _entries.Any(entry => entry.Data.AsSpan().IndexOf(bytes) >= 0);
    }

    /// <summary>The state in today's form as JSON; null when it is damaged.</summary>
    public byte[]? Read(int index)
    {
        if (!Has(index)) return null;
        var first = index;
        while (!_entries[first].Whole) first--;
        JsonObject? graph = null;
        for (var at = first; at <= index; at++)
            if ((graph = Next(graph, _entries[at])) is null) return null;
        return Convert(graph!);
    }

    /// <summary>All states, one after the other, null where the block is damaged. This converts everything and takes time.</summary>
    public IEnumerable<byte[]?> ReadAll()
    {
        JsonObject? graph = null;
        foreach (var entry in _entries)
        {
            graph = entry.Whole || graph is not null ? Next(graph, entry) : null;
            yield return graph is null ? null : Convert(graph.DeepClone().AsObject());
        }
    }

    private byte[]? Convert(JsonObject graph)
    {
        try
        {
            _chain.ConvertGraph(graph, _version);
            return JsonSerializer.SerializeToUtf8Bytes(graph, ConversionChain.Writing);
        }
        catch (Exception ex) when (ex is not OutOfMemoryException) { return null; }
    }

    // Null when the change does not fit the state before it. The author can still go back to the other states.
    private static JsonObject? Next(JsonObject? graph, HistoryBlock.Entry entry)
    {
        try { return Parse(entry) is not { } json ? null : entry.Whole ? json : GraphDelta.Apply(graph!, json); }
        catch (Exception ex) when (ex is not OutOfMemoryException) { return null; }
    }

    private static JsonObject? Parse(HistoryBlock.Entry entry)
    {
        try { return entry.Data is null ? null : JsonNode.Parse(entry.Data, null, ConversionChain.Reading) as JsonObject; }
        catch (JsonException) { return null; }
    }
}
