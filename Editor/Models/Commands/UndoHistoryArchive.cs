using System.Buffers.Binary;
using System.IO.Compression;
using System.Security.Cryptography;
using System.Text.Json;
using System.Text.Json.Serialization;
using LiberaFx.Conversion;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Project;

namespace LiberaFx.Models.Commands;

/// <summary>#417: up to 200 states of an undo history as one compressed block. A whole state stands at the start and after every
/// <see cref="WholeEvery"/> states, and between them only what changed (<see cref="GraphChange"/>). Each state has a check value
/// over its bytes and the check before it, so damage is seen, and it reaches no further than the next whole state.</summary>
/// <param name="Recent">The block was only made to save the file: its states are open again after loading, not a closed block.</param>
/// <param name="Version">The version of the graphs in it (#564), nothing for 1. A block of an earlier version stays as it is, in the file, too; each
/// state is converted when somebody goes back to it (docs/design/file-conversion.md).</param>
public sealed record UndoHistoryArchive(Guid Id, int Count, int UncompressedBytes,
    [property: JsonConverter(typeof(UndoHistoryArchive.DataConverter))] byte[] Data,
    [property: JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingDefault)] bool Recent = false,
    [property: JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)] int? Version = null)
{
    public const int WholeEvery = 100;
    public const int MaximumStates = 200;
    private const int MaximumBytes = 64 * 1024 * 1024;
    private const int CheckBytes = 8;
    private const int HeaderBytes = 1 + sizeof(int) + CheckBytes; // whole or change, length, check value
    private WeakReference<GraphSnapshot?[]>? _cache;
    private GraphSnapshot?[]? _expanded;
    private (HistoryStates? States, bool Known) _old;
    private long _expandedBytes;
    private readonly object _sync = new();
    private UndoHistoryArchive(UndoHistoryArchive original)
    {
        _sync = new();
        Id = original.Id; Count = original.Count; UncompressedBytes = original.UncompressedBytes; Data = original.Data; Recent = original.Recent; Version = original.Version;
        // A record 'with' may replace compressed bytes or metadata; never copy decoded caches.
    }

    /// <param name="states">Null for a state that is lost: its place stays, and it reads as damaged.</param>
    public static UndoHistoryArchive Compress(IReadOnlyList<GraphSnapshot?> states, CancellationToken cancellationToken = default,
        bool recent = false)
    {
        cancellationToken.ThrowIfCancellationRequested();
        if (states.Count is < 1 or > MaximumStates) throw new InvalidDataException("Invalid history archive size.");
        using var memory = new MemoryStream();
        int bytes;
        using (var compressor = new BrotliStream(memory, CompressionLevel.Optimal, leaveOpen: true))
        using (var counted = new BudgetWriteStream(compressor, cancellationToken))
        {
            GraphSnapshot? before = null;
            Span<byte> header = stackalloc byte[HeaderBytes];
            for (var index = 0; index < states.Count; index++)
            {
                if (states[index] is not { } given)
                {
                    header.Clear(); // no check value is zero
                    counted.Write(header);
                    before = null;
                    continue;
                }
                var whole = before is null || index % WholeEvery == 0;
                var state = GraphSharing.Share(before, given);
                var data = whole ? JsonSerializer.SerializeToUtf8Bytes(state, GraphSharing.Json)
                    : JsonSerializer.SerializeToUtf8Bytes(GraphChange.Between(before!, state), GraphSharing.Json);
                if (whole) header.Clear(); // the check values start again
                header[0] = whole ? (byte)1 : (byte)0;
                BinaryPrimitives.WriteInt32LittleEndian(header[1..], data.Length);
                Check(header, data).CopyTo(header[^CheckBytes..]);
                counted.Write(header);
                counted.Write(data);
                before = state;
            }
            bytes = counted.Bytes;
        }
        cancellationToken.ThrowIfCancellationRequested();
        return new(Guid.NewGuid(), states.Count, bytes, memory.ToArray(), recent, FormatVersions.Project == 1 ? null : FormatVersions.Project);
    }

    /// <summary>One block of as many of these states as fit the size of a block.</summary>
    internal static UndoHistoryArchive CompressFirst(IReadOnlyList<GraphSnapshot> states, CancellationToken cancellationToken = default,
        bool recent = false)
    {
        for (var count = states.Count; ; count = Math.Max(1, count / 2))
            try { return Compress(count == states.Count ? states : states.Take(count).ToArray(), cancellationToken, recent); }
            catch (InvalidDataException) when (count > 1) { }
    }

    // Over the kind and length, the check of the state before (the header still holds it) and the bytes.
    private static byte[] Check(ReadOnlySpan<byte> header, byte[] data)
    {
        using var hash = IncrementalHash.CreateHash(HashAlgorithmName.SHA256);
        hash.AppendData(header);
        hash.AppendData(data);
        return hash.GetHashAndReset()[..CheckBytes];
    }

    /// <summary>This block with every state passed through <paramref name="rewrite"/>, under the same identity; the block
    /// itself when no state changes (the function then returns its argument).</summary>
    /// <param name="mark">A text that every state to change holds. A block of an earlier version without it stays as it is; one that has it is converted.</param>
    internal UndoHistoryArchive Rewrite(Func<GraphSnapshot, GraphSnapshot> rewrite, string mark)
    {
        if (Old is { } old && !old.Mentions(mark)) return this;
        var before = Old is { } states ? states.ReadAll().Select(Typed).ToArray() : ReadAll();
        var after = before.Select(state => state is null ? null : rewrite(state)).ToArray();
        if (before.Zip(after).All(pair => ReferenceEquals(pair.First, pair.Second))) return this;
        return With(after);
    }

    /// <summary>#564: this block with all its states in today's form, under the same identity. It takes time.</summary>
    /// <param name="converted">Called after each state, on the thread of the caller, with false when it is lost.</param>
    internal UndoHistoryArchive Renew(Action<bool>? converted = null) => Old is not { } old ? this : With(old.ReadAll().Select(json =>
    {
        var state = Typed(json);
        converted?.Invoke(state is not null);
        return state;
    }).ToArray());

    private UndoHistoryArchive With(GraphSnapshot?[] states)
    {
        if (states.All(state => state is null)) return this;
        var block = Compress(states);
        return this with { UncompressedBytes = block.UncompressedBytes, Data = block.Data, Version = block.Version };
    }
    internal long MemoryBytes
    {
        get
        {
            lock (_sync)
            {
                return (Data?.Length ?? 0) + (_expanded is not null ? _expandedBytes : 0) + 128L;
            }
        }
    }
    public GraphSnapshot Read(int index)
    {
        if (index < 0 || index >= Count) throw new InvalidDataException("Invalid archived history index.");
        if (Old is { } old) return Typed(old.Read(index)) ?? throw new InvalidDataException("This history entry is damaged.");
        return ReadAll()[index] ?? throw new InvalidDataException("This history entry is damaged.");
    }

    /// <summary>All states, null where the block is damaged. Hold the result while you go through them.</summary>
    internal IReadOnlyList<GraphSnapshot?> States => IsUsable && Old is null ? ReadAll() : [];

    /// <summary>The states when they are in the form of an earlier version. They are not converted all at once.</summary>
    internal HistoryStates? Old
    {
        get
        {
            lock (_sync)
            {
                if (_old.Known) return _old.States;
                try { _old = (IsUsable && Data is not null ? HistoryStates.OpenOld(FileConversion.Chain, Data, UncompressedBytes, Version ?? 1) : null, true); }
                catch (InvalidDataException) { _old = (null, true); } // from a newer version; its file does not open at all
                return _old.States;
            }
        }
    }

    // A sealed card has a kind of its own, so what the state holds is made known here and not when the file opens.
    private static GraphSnapshot? Typed(byte[]? json)
    {
        if (json is null) return null;
        try
        {
            var state = JsonSerializer.Deserialize<GraphSnapshot>(json, GraphSharing.Json)!;
            UnknownNodes.Register([], [], [state]);
            return state;
        }
        catch (Exception ex) when (ex is JsonException or ArgumentException or InvalidOperationException or NullReferenceException) { return null; }
    }
    internal bool IsUsable => Id != Guid.Empty && Count is >= 1 and <= MaximumStates;

    internal void SetExpanded(bool expanded)
    {
        if (Old is not null) return; // its states are read one by one
        lock (_sync)
        {
            _expanded = expanded ? ReadAll() : null;
            _expandedBytes = 0;
            GraphSnapshot? before = null;
            foreach (var state in _expanded ?? [])
            {
                if (state is null) continue;
                _expandedBytes += UndoRedoManager.EstimateBytes(state, before);
                before = state;
            }
        }
    }
    private GraphSnapshot?[] ReadAll()
    {
        lock (_sync)
        {
            if (!IsUsable) throw new InvalidDataException("Invalid compressed history block.");
            if (_expanded is not null) return _expanded;
            if (_cache?.TryGetTarget(out var cached) == true) return cached;
            var states = Decode();
            _cache = new(states);
            return states;
        }
    }

    private GraphSnapshot?[] Decode()
    {
        var states = new GraphSnapshot?[Count];
        var bytes = Decompress();
        GraphSnapshot? before = null, last = null;
        Span<byte> header = stackalloc byte[HeaderBytes];
        var place = 0;
        for (var index = 0; index < Count && place + HeaderBytes <= bytes.Length; index++)
        {
            var written = bytes.AsSpan(place, HeaderBytes);
            var whole = written[0] == 1;
            var length = BinaryPrimitives.ReadInt32LittleEndian(written[1..]);
            place += HeaderBytes;
            if (length < 0 || length > bytes.Length - place) break; // where the next state starts is not known
            var data = bytes.AsSpan(place, length).ToArray();
            place += length;
            if (whole) header.Clear();
            written[..(1 + sizeof(int))].CopyTo(header);
            var good = Check(header, data).AsSpan().SequenceEqual(written[^CheckBytes..]);
            written[^CheckBytes..].CopyTo(header[^CheckBytes..]);
            if (!good || !whole && before is null) { before = null; continue; }
            try
            {
                before = whole ? GraphSharing.Share(last, JsonSerializer.Deserialize<GraphSnapshot>(data, GraphSharing.Json)!)
                    : JsonSerializer.Deserialize<GraphChange>(data, GraphSharing.Json)!.Apply(before!);
            }
            catch (Exception ex) when (ex is JsonException or ArgumentException or InvalidOperationException or NullReferenceException)
            {
                before = null; // what the check passes was written like this: a node that this version cannot read
                continue;
            }
            states[index] = last = before;
        }
        return states;
    }

    // As far as the data can be read: damage in the middle leaves the states before it.
    private byte[] Decompress()
    {
        if (Data is null || Data.Length is < 1 or > MaximumBytes || UncompressedBytes is < 1 or > MaximumBytes) return [];
        using var input = new MemoryStream(Data, writable: false);
        using var decompressor = new BrotliStream(input, CompressionMode.Decompress);
        using var output = new MemoryStream();
        var buffer = new byte[64 * 1024];
        try
        {
            int read;
            while (output.Length < UncompressedBytes &&
                   (read = decompressor.Read(buffer, 0, (int)Math.Min(buffer.Length, UncompressedBytes - output.Length))) != 0)
                output.Write(buffer, 0, read);
        }
        catch (Exception ex) when (ex is InvalidDataException or InvalidOperationException or IOException) { } // the states that came out are used
        return output.ToArray();
    }

    /// <summary>Base64, and nothing instead of an error when the text is damaged: the project still opens.</summary>
    internal sealed class DataConverter : JsonConverter<byte[]>
    {
        public override byte[] Read(ref Utf8JsonReader reader, Type type, JsonSerializerOptions options) =>
            reader.TokenType == JsonTokenType.String && reader.TryGetBytesFromBase64(out var bytes) ? bytes : [];
        public override void Write(Utf8JsonWriter writer, byte[] value, JsonSerializerOptions options) => writer.WriteBase64StringValue(value);
    }

    private sealed class BudgetWriteStream(Stream destination, CancellationToken cancellationToken) : Stream
    {
        public int Bytes { get; private set; }
        public override bool CanRead => false;
        public override bool CanSeek => false;
        public override bool CanWrite => true;
        public override long Length => Bytes;
        public override long Position { get => Bytes; set => throw new NotSupportedException(); }
        public override void Flush() => destination.Flush();
        public override void Write(byte[] buffer, int offset, int count) => Write(buffer.AsSpan(offset, count));
        public override void Write(ReadOnlySpan<byte> buffer)
        {
            cancellationToken.ThrowIfCancellationRequested();
            if (buffer.Length > MaximumBytes - Bytes) throw new InvalidDataException("History block exceeds the compression budget.");
            destination.Write(buffer); Bytes += buffer.Length;
        }
        public override int Read(byte[] buffer, int offset, int count) => throw new NotSupportedException();
        public override long Seek(long offset, SeekOrigin origin) => throw new NotSupportedException();
        public override void SetLength(long value) => throw new NotSupportedException();
    }
}

/// <summary>One state of the history. Its graph is not written here: it stands in a compressed block, or it is the project's own
/// graph (the current entry).</summary>
public sealed record UndoRedoHistoryEntry
{
    public Guid Id { get; init; }
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    public Guid? ParentId { get; init; }
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    public Guid? PreferredChildId { get; init; }
    public string Description { get; init; } = "";
    public string BranchName { get; init; } = "";
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingDefault)]
    public bool IsPinned { get; init; }
    [JsonIgnore] public GraphSnapshot? UncompressedState { get; init; }
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    public Guid? ArchiveId { get; init; }
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingDefault)]
    public int ArchiveIndex { get; init; }
    /// <summary>The file had this entry's graph as text, the form before #417. It is not read, only noticed, so that the editor can say so.</summary>
    [JsonInclude, JsonPropertyName("State"), JsonConverter(typeof(PresenceConverter)), JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingDefault)]
    internal bool HadStateAsText { get; init; }
    [JsonIgnore] internal UndoHistoryArchive? Archive { get; private set; }
    [JsonIgnore] public GraphSnapshot State
    {
        get => UncompressedState ?? Archive?.Read(ArchiveIndex) ?? throw new InvalidDataException("The history entry has no state.");
        init { UncompressedState = value; ArchiveId = null; Archive = null; ArchiveIndex = 0; }
    }

    [JsonConstructor]
    public UndoRedoHistoryEntry() { }

    public UndoRedoHistoryEntry(Guid id, Guid? parentId, Guid? preferredChildId, string description,
        string branchName, bool isPinned, GraphSnapshot? uncompressedState, UndoHistoryArchive? archive = null, int archiveIndex = 0)
    {
        Id = id; ParentId = parentId; PreferredChildId = preferredChildId; Description = description;
        BranchName = branchName; IsPinned = isPinned; UncompressedState = uncompressedState;
        ArchiveId = archive?.Id; ArchiveIndex = archiveIndex; Archive = archive;
    }
    /// <summary>The same entry with its state in a block, or as an open graph.</summary>
    internal UndoRedoHistoryEntry In(UndoHistoryArchive? archive, int index, GraphSnapshot? state = null) =>
        this with { UncompressedState = state, ArchiveId = archive?.Id, Archive = archive, ArchiveIndex = index };
}

/// <summary>True for any value that stands in the file; the value itself is skipped.</summary>
internal sealed class PresenceConverter : JsonConverter<bool>
{
    public override bool Read(ref Utf8JsonReader reader, Type type, JsonSerializerOptions options) => reader.TrySkip();
    public override void Write(Utf8JsonWriter writer, bool value, JsonSerializerOptions options) => writer.WriteBooleanValue(value);
}

/// <summary>A history whose parts are not what they should be is an empty one, which counts as damaged: the graph still opens.</summary>
internal sealed class TolerantHistoryConverter : JsonConverter<UndoRedoHistorySnapshot>
{
    public override UndoRedoHistorySnapshot? Read(ref Utf8JsonReader reader, Type type, JsonSerializerOptions options)
    {
        var history = reader;
        reader.TrySkip();
        try { return JsonSerializer.Deserialize<UndoRedoHistorySnapshot>(ref history, options); }
        catch (JsonException) { return new(Guid.Empty, Guid.Empty, Guid.Empty, 0, []); }
    }
    public override void Write(Utf8JsonWriter writer, UndoRedoHistorySnapshot value, JsonSerializerOptions options) =>
        JsonSerializer.Serialize(writer, value, options);
}

public sealed record UndoRedoHistorySnapshot
{
    public Guid RootId { get; init; }
    public Guid CurrentNodeId { get; init; }
    public Guid TimelineRevisionId { get; init; }
    public int NextBranchNumber { get; init; }
    public IReadOnlyList<UndoRedoHistoryEntry> Entries { get; init; }
    public IReadOnlyList<UndoHistoryArchive> Archives { get; init; }

    [JsonConstructor]
    public UndoRedoHistorySnapshot(Guid rootId, Guid currentNodeId, Guid timelineRevisionId,
        int nextBranchNumber, IReadOnlyList<UndoRedoHistoryEntry> entries, IReadOnlyList<UndoHistoryArchive>? archives = null)
    {
        RootId = rootId; CurrentNodeId = currentNodeId; TimelineRevisionId = timelineRevisionId;
        NextBranchNumber = nextBranchNumber; Entries = entries?.Where(entry => entry is not null).ToArray() ?? [];
        Archives = archives?.Where(block => block is not null).ToArray() ?? [];
    }

    /// <summary>The history with every state, the compressed ones too, passed through <paramref name="rewrite"/>
    /// (#353: a saved project's Effect node paths follow its folder in the history as in the graph).</summary>
    public UndoRedoHistorySnapshot Rewrite(Func<GraphSnapshot, GraphSnapshot> rewrite, string mark)
    {
        var blocks = Archives.ToDictionary(block => block.Id, block => block.Rewrite(rewrite, mark));
        return this with
        {
            Entries = Entries.Select(entry => entry.ArchiveId is { } id ? entry.In(blocks[id], entry.ArchiveIndex)
                : entry.UncompressedState is { } state ? entry.In(null, 0, rewrite(state)) : entry).ToArray(),
            Archives = Archives.Select(block => blocks[block.Id]).ToArray()
        };
    }

    /// <summary>#417: as it is written: every open state is in a compressed block, except the current one, which is the project's graph.</summary>
    public UndoRedoHistorySnapshot Pack()
    {
        var blocks = Archives.ToList();
        var places = new Dictionary<Guid, (UndoHistoryArchive Block, int Index)>();
        var open = Entries.Where(entry => entry.UncompressedState is not null && entry.Id != CurrentNodeId).ToArray();
        for (var first = 0; first < open.Length;)
        {
            var part = open.Skip(first).Take(UndoHistoryArchive.MaximumStates).ToArray();
            var block = UndoHistoryArchive.CompressFirst(part.Select(entry => entry.State).ToArray(), recent: true);
            for (var index = 0; index < block.Count; index++) places[part[index].Id] = (block, index);
            blocks.Add(block);
            first += block.Count;
        }
        return this with
        {
            Entries = Entries.Select(entry => places.TryGetValue(entry.Id, out var place) ? entry.In(place.Block, place.Index) : entry).ToArray(),
            Archives = blocks
        };
    }

    /// <summary>#417: the history of a file that was read, with a state for every entry: the current one has the project's
    /// <paramref name="graph"/>, and the entries of blocks that were only made for saving are open again. An entry that is damaged is left
    /// out, and <paramref name="lost"/> counts these: undo then goes to the last good state before it. Whether a state is a valid graph
    /// is seen when undo reaches it (<see cref="UndoRedoManager"/>); asking all of them here would take seconds.</summary>
    public UndoRedoHistorySnapshot Open(GraphSnapshot graph, out int lost)
    {
        if (Entries.All(entry => entry.Id != CurrentNodeId))
            throw new InvalidDataException("The project history has no current entry.");
        var blocks = new Dictionary<Guid, (UndoHistoryArchive Block, IReadOnlyList<GraphSnapshot?> States)>();
        foreach (var block in Archives)
            if (block.IsUsable)
                blocks.TryAdd(block.Id, (block.Old is not null && block.Recent ? block with { Recent = false } : block, block.States));
        var entries = new List<UndoRedoHistoryEntry>(Entries.Count);
        foreach (var entry in Entries)
        {
            if (entry.ArchiveId is { } oldId && blocks.TryGetValue(oldId, out var past) && past.Block.Old is { } old) // #564: not read here
            {
                if (entry.Id == CurrentNodeId) entries.Add(entry.In(null, 0, graph));
                else if (entry.ArchiveIndex < past.Block.Count && old.Has(entry.ArchiveIndex)) entries.Add(entry.In(past.Block, entry.ArchiveIndex));
                continue;
            }
            var found = entry.ArchiveId is { } id && blocks.TryGetValue(id, out var block) &&
                entry.ArchiveIndex >= 0 && entry.ArchiveIndex < block.States.Count ? block : default;
            var state = found.States?[entry.ArchiveIndex];
            if (entry.Id == CurrentNodeId && (state is null || found.Block.Recent || !GraphSnapshot.ContentEquals(state, graph)))
                entries.Add(entry.In(null, 0, graph));
            else if (state is not null && !found.Block.Recent) entries.Add(entry.In(found.Block, entry.ArchiveIndex));
            else if (state is not null) entries.Add(entry.In(null, 0, state));
        }
        lost = Entries.Count - entries.Count;
        var used = entries.Select(entry => entry.ArchiveId).OfType<Guid>().ToHashSet();
        var opened = this with { Entries = entries, Archives = blocks.Values.Select(item => item.Block).Where(block => used.Contains(block.Id)).ToArray() };
        return lost == 0 ? opened : opened.Keep(entries.Select(entry => entry.Id).ToHashSet(), Entries);
    }

    /// <summary>The history with only these entries. Every entry has a state of its own, so one whose parent goes follows the
    /// nearest one that stays.</summary>
    /// <param name="all">The entries with their parents from before, when some have left already.</param>
    internal UndoRedoHistorySnapshot Keep(IReadOnlySet<Guid> keep, IEnumerable<UndoRedoHistoryEntry>? all = null)
    {
        var source = new Dictionary<Guid, UndoRedoHistoryEntry>();
        foreach (var entry in all ?? Entries) source.TryAdd(entry.Id, entry);
        Guid? Parent(Guid id)
        {
            var parent = source[id].ParentId;
            for (var steps = 0; parent is { } next && !keep.Contains(next) && steps <= source.Count; steps++)
                parent = source.GetValueOrDefault(next)?.ParentId;
            return parent is { } found && keep.Contains(found) ? found : null;
        }
        var kept = Entries.Where(entry => keep.Contains(entry.Id)).ToArray();
        // The first one is the oldest of the entries that lost everything before them.
        var root = keep.Contains(RootId) ? RootId : kept.First(entry => Parent(entry.Id) is null).Id;
        var parents = kept.ToDictionary(entry => entry.Id, entry => entry.Id == root ? (Guid?)null : Parent(entry.Id) ?? root);
        var children = kept.Where(entry => parents[entry.Id] is not null).ToLookup(entry => parents[entry.Id]!.Value, entry => entry.Id);
        var archives = kept.Select(entry => entry.ArchiveId).OfType<Guid>().ToHashSet();
        return this with
        {
            RootId = root,
            Entries = kept.Select(entry => entry with
            {
                ParentId = parents[entry.Id],
                PreferredChildId = !children.Contains(entry.Id) ? null
                    : entry.PreferredChildId is { } preferred && children[entry.Id].Contains(preferred) ? preferred : children[entry.Id].Last()
            }).ToArray(),
            Archives = Archives.Where(block => archives.Contains(block.Id)).ToArray()
        };
    }
}

public readonly record struct UndoHistoryStats(
    int TotalEntries,
    int UncompressedEntries,
    int CompressedEntries,
    int ArchiveCount,
    int PinnedEntries,
    long EstimatedMemoryBytes);

public static class UndoHistoryPreferences
{
    public const int DefaultMemoryBudgetMegabytes = 256;

    /// <summary>A number of saved entries that says "do not save the history".</summary>
    public const int SaveNone = -1;
    public const int MostSavedEntries = 1000000;

    // What this person chose: 0 saves everything, a number the last entries, SaveNone nothing. Applied only when saving.
    public static int MaximumSavedEntries { get; set; }

    // #417: the same choice in the project's settings file; it goes first. Null leaves it to each person.
    public static int? ProjectMaximumSavedEntries { get; set; }

    public static int EffectiveMaximumSavedEntries => ProjectMaximumSavedEntries ?? MaximumSavedEntries;

    // Zero is intentionally unlimited. When positive, in-memory history trims unpinned entries above this budget.
    public static long MemoryBudgetBytes { get; set; } = DefaultMemoryBudgetMegabytes * 1024L * 1024L;

    public static event EventHandler? BudgetChanged;

    public static void NotifyBudgetChanged() => BudgetChanged?.Invoke(null, EventArgs.Empty);
}
