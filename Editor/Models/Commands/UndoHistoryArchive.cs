using System.IO.Compression;
using System.Text.Json;
using System.Text.Json.Serialization;
using LiberaFx.Models.Graph;

namespace LiberaFx.Models.Commands;

public sealed record UndoHistoryArchive(Guid Id, int Count, int UncompressedBytes, byte[] Data)
{
    private const int MaximumBytes = 64 * 1024 * 1024;
    private static readonly JsonSerializerOptions Json = new() { Converters = { new JsonStringEnumConverter() } };
    private WeakReference<GraphSnapshot[]>? _cache;
    private GraphSnapshot[]? _expanded;
    private readonly object _sync = new();
    private UndoHistoryArchive(UndoHistoryArchive original)
    {
        _sync = new();
        Id = original.Id; Count = original.Count; UncompressedBytes = original.UncompressedBytes; Data = original.Data;
        // A record 'with' may replace compressed bytes or metadata; never copy decoded caches.
    }

    public static UndoHistoryArchive Compress(IReadOnlyList<GraphSnapshot> states, CancellationToken cancellationToken = default)
    {
        cancellationToken.ThrowIfCancellationRequested();
        if (states.Count is < 1 or > 200) throw new InvalidDataException("Invalid history archive size.");
        using var memory = new MemoryStream();
        int bytes;
        using (var compressor = new BrotliStream(memory, CompressionLevel.Fastest, leaveOpen: true))
        using (var counted = new BudgetWriteStream(compressor, cancellationToken))
        {
            JsonSerializer.Serialize(counted, states, Json);
            bytes = counted.Bytes;
        }
        cancellationToken.ThrowIfCancellationRequested();
        return new(Guid.NewGuid(), states.Count, bytes, memory.ToArray());
    }
    /// <summary>This block with every state passed through <paramref name="rewrite"/>, under the same identity; the block
    /// itself when no state changes (the function then returns its argument).</summary>
    internal UndoHistoryArchive Rewrite(Func<GraphSnapshot, GraphSnapshot> rewrite)
    {
        var before = ReadAll();
        var after = before.Select(rewrite).ToArray();
        if (before.Zip(after).All(pair => ReferenceEquals(pair.First, pair.Second))) return this;
        var block = Compress(after);
        return this with { UncompressedBytes = block.UncompressedBytes, Data = block.Data };
    }
    internal long MemoryBytes
    {
        get
        {
            lock (_sync)
            {
                return (Data?.Length ?? 0) + (_expanded is not null ? UncompressedBytes : 0) + 128L;
            }
        }
    }
    public GraphSnapshot Read(int index)
    {
        if (index < 0 || index >= Count) throw new InvalidDataException("Invalid archived history index.");
        return ReadAll()[index];
    }
    internal void SetExpanded(bool expanded)
    {
        lock (_sync) _expanded = expanded ? ReadAll() : null;
    }
    private GraphSnapshot[] ReadAll()
    {
        lock (_sync)
        {
            if (Id == Guid.Empty || Count is < 1 or > 200 || UncompressedBytes is < 1 or > MaximumBytes ||
                Data is null || Data.Length is < 1 or > MaximumBytes)
                throw new InvalidDataException("Invalid compressed history block.");
            if (_expanded is not null) return _expanded;
            if (_cache?.TryGetTarget(out var cached) == true) return cached;
            using var input = new MemoryStream(Data, writable: false);
            using var decompressor = new BrotliStream(input, CompressionMode.Decompress);
            using var output = new MemoryStream(UncompressedBytes);
            var buffer = new byte[16 * 1024];
            int read;
            while ((read = decompressor.Read(buffer, 0, buffer.Length)) != 0)
            {
                if (output.Length + read > UncompressedBytes) throw new InvalidDataException("History archive exceeds its declared size.");
                output.Write(buffer, 0, read);
            }
            if (output.Length != UncompressedBytes) throw new InvalidDataException("Truncated history archive.");
            var states = JsonSerializer.Deserialize<GraphSnapshot[]>(output.GetBuffer().AsSpan(0, UncompressedBytes), Json);
            if (states is null || states.Length != Count || states.Any(state => state is null))
                throw new InvalidDataException("Invalid archived history states.");
            _cache = new(states);
            return states;
        }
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

public sealed record UndoRedoHistoryEntry
{
    public Guid Id { get; init; }
    public Guid? ParentId { get; init; }
    public Guid? PreferredChildId { get; init; }
    public string Description { get; init; }
    public string BranchName { get; init; }
    public bool IsPinned { get; init; }
    [JsonPropertyName("State"), JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    public GraphSnapshot? UncompressedState { get; init; }
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    public Guid? ArchiveId { get; init; }
    public int ArchiveIndex { get; init; }
    [JsonIgnore] internal UndoHistoryArchive? Archive { get; private set; }
    [JsonIgnore] public GraphSnapshot State
    {
        get => UncompressedState ?? Archive?.Read(ArchiveIndex) ?? throw new InvalidDataException("The history entry has no state.");
        init { UncompressedState = value; ArchiveId = null; Archive = null; ArchiveIndex = 0; }
    }

    [JsonConstructor]
    public UndoRedoHistoryEntry(Guid id, Guid? parentId, Guid? preferredChildId, string description,
        string branchName, bool isPinned, GraphSnapshot? uncompressedState, Guid? archiveId = null, int archiveIndex = 0)
    {
        Id = id; ParentId = parentId; PreferredChildId = preferredChildId; Description = description;
        BranchName = branchName; IsPinned = isPinned; UncompressedState = uncompressedState;
        ArchiveId = archiveId; ArchiveIndex = archiveIndex;
    }
    internal void AttachArchive(UndoHistoryArchive archive)
    {
        if (ArchiveId != archive.Id || UncompressedState is not null || ArchiveIndex < 0 || ArchiveIndex >= archive.Count)
            throw new InvalidDataException("Invalid history archive reference.");
        Archive = archive;
    }
}

public sealed record UndoRedoHistorySnapshot
{
    /// <summary>The history with every state, the compressed ones too, passed through <paramref name="rewrite"/>
    /// (#353: a saved project's Effect node paths follow its folder in the history as in the graph).</summary>
    public UndoRedoHistorySnapshot Rewrite(Func<GraphSnapshot, GraphSnapshot> rewrite)
    {
        var blocks = Archives.ToDictionary(block => block.Id, block => block.Rewrite(rewrite));
        return new(RootId, CurrentNodeId, TimelineRevisionId, NextBranchNumber, Entries.Select(entry =>
        {
            var copy = new UndoRedoHistoryEntry(entry.Id, entry.ParentId, entry.PreferredChildId, entry.Description,
                entry.BranchName, entry.IsPinned, entry.UncompressedState is { } state ? rewrite(state) : null,
                entry.ArchiveId, entry.ArchiveIndex);
            if (entry.ArchiveId is { } id) copy.AttachArchive(blocks[id]);
            return copy;
        }).ToArray(), Archives.Select(block => blocks[block.Id]).ToArray());
    }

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
        NextBranchNumber = nextBranchNumber; Entries = entries ?? throw new InvalidDataException("Missing history entries."); Archives = archives ?? [];
        var blocks = new Dictionary<Guid, UndoHistoryArchive>();
        foreach (var block in Archives)
            if (block is null || block.Id == Guid.Empty || !blocks.TryAdd(block.Id, block) ||
                Entries.Any(entry => entry?.Id == block.Id))
                throw new InvalidDataException("Invalid or duplicate history archive identity.");
        foreach (var entry in Entries)
            if (entry?.ArchiveId is { } id)
            {
                if (!blocks.TryGetValue(id, out var archive)) throw new InvalidDataException("Missing history archive.");
                entry.AttachArchive(archive);
            }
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

    // Zero is intentionally unlimited. A finite cap is applied only when saving.
    public static int MaximumSavedEntries { get; set; }

    // Zero is intentionally unlimited. When positive, in-memory history trims unpinned entries above this budget.
    public static long MemoryBudgetBytes { get; set; } = DefaultMemoryBudgetMegabytes * 1024L * 1024L;

    public static event EventHandler? BudgetChanged;

    public static void NotifyBudgetChanged() => BudgetChanged?.Invoke(null, EventArgs.Empty);
}
