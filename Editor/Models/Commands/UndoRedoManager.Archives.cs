using System.Text.Json;
using LiberaFx.Models.Graph;

namespace LiberaFx.Models.Commands;

public sealed partial class UndoRedoManager
{
    public const int CompressionBlockSize = 200;
    private Action<Action> _publishCompression = action => action();
    private bool _compressionPending;
    private CancellationTokenSource? _compressionCts;
    private Task _compressionTask = Task.CompletedTask;
    private readonly HashSet<Guid> _expandedArchives = [];

    internal Func<IReadOnlyList<GraphSnapshot>, CancellationToken, UndoHistoryArchive>? CompressionOverride { get; set; }
    internal Task PendingCompressionTask => _compressionTask;
    public string? LastCompressionError { get; private set; }
    public int CompressionFailureCount { get; private set; }

    private void CancelCompression()
    {
        var cts = _compressionCts;
        _compressionCts = null;
        _compressionPending = false;
        if (cts is null) return;
        try { cts.Cancel(); }
        catch (ObjectDisposedException) { }
        finally { cts.Dispose(); }
    }

    /// <summary>Passes every state of the history, the compressed ones too, through <paramref name="rewrite"/>. It is no
    /// edit: entries, branches and the current position stay (#353: the project moved to another folder).</summary>
    public void RewriteStates(Func<GraphSnapshot, GraphSnapshot> rewrite, string mark)
    {
        ArgumentNullException.ThrowIfNull(rewrite);
        if (_disposed) return;
        CancelCompression(); // a block being compressed now holds the states from before
        var blocks = _nodesById.Values.Select(node => node.Archive).OfType<UndoHistoryArchive>()
            .DistinctBy(block => block.Id).ToDictionary(block => block.Id, block => block.Rewrite(rewrite, mark));
        foreach (var node in _nodesById.Values)
        {
            if (node.Archive is { } archive) node.Archive = blocks[archive.Id];
            else if (node.UncompressedState is { } state) node.UncompressedState = rewrite(state);
        }
        foreach (var id in _expandedArchives.Where(blocks.ContainsKey)) blocks[id].SetExpanded(true);
        OnStateChanged();
        QueueColdCompression();
    }

    /// <summary>#564: converts the blocks of an earlier version that hold <paramref name="mark"/>, beside the work of the author, who can go on: a
    /// block does not change, and the new one takes its place when it is ready.</summary>
    public async Task ConvertOldBlocksAsync(string mark, IProgress<(int Done, int All)> progress)
    {
        var blocks = _nodesById.Values.Select(node => node.Archive).OfType<UndoHistoryArchive>().DistinctBy(block => block.Id)
            .Where(block => block.Old?.Mentions(mark) == true).ToArray();
        var (done, all) = (0, blocks.Sum(block => block.Count));
        foreach (var block in blocks)
        {
            var renewed = await Task.Run(() => block.Renew(_ => { if (++done % 10 == 0) progress.Report((done, all)); }));
            foreach (var node in _nodesById.Values.Where(node => node.Archive?.Id == block.Id)) node.Archive = renewed;
        }
    }

    private void QueueColdCompression()
    {
        if (_disposed || _compressionPending || _nodesById.Count < CompressionBlockSize * 2) return;
        var recent = _nodesById.Values.TakeLast(CompressionBlockSize).Select(node => node.Id).ToHashSet();
        bool Cold(HistoryNode node) => node.Archive is null && node.UncompressedState is not null &&
            !node.CompressionSkipped &&
            node != _current && !node.IsPinned && !recent.Contains(node.Id) && node.Children.Count <= 1;
        HistoryNode[]? candidates = null;
        foreach (var first in _nodesById.Values)
        {
            if (!Cold(first)) continue;
            var chain = new List<HistoryNode>(CompressionBlockSize);
            for (var node = first; Cold(node) && chain.Count < CompressionBlockSize;)
            {
                chain.Add(node);
                if (node.Children.Count != 1) break;
                node = node.Children[0];
            }
            if (chain.Count == CompressionBlockSize) { candidates = chain.ToArray(); break; }
        }
        if (candidates is null) return;
        var states = candidates.Select(node => node.State).ToArray();
        var cts = new CancellationTokenSource();
        _compressionCts = cts;
        _compressionPending = true;
        _compressionTask = CompressAsync(candidates, states, cts, cts.Token);
    }

    private async Task CompressAsync(
        HistoryNode[] nodes,
        GraphSnapshot[] states,
        CancellationTokenSource cts,
        CancellationToken token)
    {
        UndoHistoryArchive? archive = null;
        Exception? failure = null;
        try
        {
            archive = await Task.Run(() =>
            {
                token.ThrowIfCancellationRequested();
                if (CompressionOverride is not { } overrideCompress) return UndoHistoryArchive.CompressFirst(states, token);
                return overrideCompress(states, token);
            }, token).ConfigureAwait(false);
            nodes = nodes.Take(archive.Count).ToArray();
        }
        catch (OperationCanceledException)
        {
            return;
        }
        catch (Exception error) when (error is IOException or InvalidDataException or JsonException or NotSupportedException)
        {
            // Compression only saves memory: the states stay uncompressed.
            failure = error;
        }

        if (_disposed || token.IsCancellationRequested) return;

        _publishCompression(() =>
        {
            if (_disposed || token.IsCancellationRequested || !ReferenceEquals(_compressionCts, cts))
            {
                return;
            }
            _compressionPending = false;
            if (failure is not null)
            {
                LastCompressionError = failure.Message;
                CompressionFailureCount++;
                foreach (var node in nodes)
                {
                    if (_nodesById.TryGetValue(node.Id, out var live) && ReferenceEquals(live, node))
                    {
                        node.CompressionSkipped = true;
                    }
                }
                return;
            }
            // Undo, a new branch, pinning, pruning, and document replacement may have happened
            // while Brotli ran. The representation change is atomic on the owner thread.
            if (archive is null || nodes.Any(node => node == _current || node.IsPinned || node.Children.Count > 1 ||
                !_nodesById.TryGetValue(node.Id, out var live) || !ReferenceEquals(live, node))) return;
            for (var index = 0; index < nodes.Length; index++)
            {
                nodes[index].Archive = archive;
                nodes[index].ArchiveIndex = index;
                nodes[index].UncompressedState = null;
                nodes[index].EstimatedUncompressedBytes = 0;
            }
            foreach (var next in nodes[^1].Children) Estimate(next); // it holds alone now what it shared with the block
            OnStateChanged();
            QueueColdCompression();
        });
    }

    public UndoHistoryStats GetStats()
    {
        if (_disposed || _root is null)
        {
            return new UndoHistoryStats(0, 0, 0, 0, 0, 0);
        }
        var uncompressed = 0;
        var compressed = 0;
        var pinned = 0;
        long memoryBytes = 0;
        HashSet<UndoHistoryArchive>? archives = null;
        foreach (var node in _nodesById.Values)
        {
            if (node.IsPinned) pinned++;
            if (node.UncompressedState is not null)
            {
                uncompressed++;
                memoryBytes += node.EstimatedUncompressedBytes;
            }
            else if (node.Archive is { } archive)
            {
                compressed++;
                archives ??= new HashSet<UndoHistoryArchive>(ReferenceEqualityComparer.Instance);
                if (archives.Add(archive))
                {
                    memoryBytes += archive.MemoryBytes;
                }
            }
        }
        return new UndoHistoryStats(_nodesById.Count, uncompressed, compressed, archives?.Count ?? 0, pinned, memoryBytes);
    }

    public int EnforceMemoryBudget(long? budgetBytesOverride = null)
    {
        if (_disposed) return 0;
        return EnforceMemoryBudgetCore(budgetBytesOverride ?? UndoHistoryPreferences.MemoryBudgetBytes, notify: true);
    }

    private int EnforceMemoryBudgetCore(long budget, bool notify)
    {
        if (_root is null || _current is null || budget <= 0) return 0;
        if (GetStats().EstimatedMemoryBytes <= budget) return 0;

        var collapsedAny = false;
        if (_expandedArchives.Count > 0)
        {
            var currentArchiveId = _current.Archive?.Id;
            foreach (var archiveId in _expandedArchives.ToArray())
            {
                if (archiveId == currentArchiveId) continue;
                var archive = _nodesById.Values.Select(node => node.Archive).FirstOrDefault(block => block?.Id == archiveId);
                _expandedArchives.Remove(archiveId);
                archive?.SetExpanded(false);
                collapsedAny = true;
            }
            if (GetStats().EstimatedMemoryBytes <= budget)
            {
                if (notify && collapsedAny) OnStateChanged();
                return 0;
            }
        }

        var removed = 0;
        var preferredRedoChain = CollectPreferredRedoChain();
        while (GetStats().EstimatedMemoryBytes > budget)
        {
            var candidate = FindPrunableLeaf(preferredRedoChain, allowPreferredChain: false)
                ?? FindPrunableLeaf(preferredRedoChain, allowPreferredChain: true);
            if (candidate is null) break;
            RemoveSingleNode(candidate);
            removed++;
        }

        while (GetStats().EstimatedMemoryBytes > budget)
        {
            var candidate = FindOldestSpliceableNode();
            if (candidate is null) break;
            RemoveSingleNode(candidate);
            removed++;
        }

        if (removed > 0)
        {
            _timelineRevisionId = Guid.NewGuid();
        }
        if (notify && (removed > 0 || collapsedAny))
        {
            OnStateChanged();
        }
        return removed;
    }

    private HashSet<Guid> CollectPreferredRedoChain()
    {
        var chain = new HashSet<Guid>();
        var cursor = _current;
        while (cursor is not null)
        {
            var next = cursor.Children.FirstOrDefault(item => item.Id == cursor.PreferredChildId)
                ?? cursor.Children.LastOrDefault();
            if (next is null || !chain.Add(next.Id)) break;
            cursor = next;
        }
        return chain;
    }

    private HistoryNode? FindPrunableLeaf(HashSet<Guid> preferredRedoChain, bool allowPreferredChain)
    {
        HistoryNode? oldest = null;
        foreach (var node in _nodesById.Values)
        {
            if (node == _current || node == _root || node.IsPinned || node.Children.Count != 0) continue;
            if (!allowPreferredChain && preferredRedoChain.Contains(node.Id)) continue;
            if (oldest is null || node.Sequence < oldest.Sequence)
            {
                oldest = node;
            }
        }
        return oldest;
    }

    private HistoryNode? FindOldestSpliceableNode()
    {
        HistoryNode? oldest = null;
        foreach (var node in _nodesById.Values)
        {
            if (node == _current || node.IsPinned) continue;
            if (node == _root && node.Children.Count != 1) continue;
            if (oldest is null || node.Sequence < oldest.Sequence)
            {
                oldest = node;
            }
        }
        return oldest;
    }

    private void RemoveSingleNode(HistoryNode node)
    {
        if (node == _root)
        {
            var newRoot = node.Children[0];
            newRoot.Parent = null;
            foreach (var other in node.Children.Skip(1)) // branches from the very start go on from the new one
            {
                other.Parent = newRoot;
                newRoot.Children.Add(other);
            }
            _root = newRoot;
        }
        else if (node.Parent is { } parent)
        {
            var insertIndex = parent.Children.IndexOf(node);
            if (insertIndex < 0) insertIndex = parent.Children.Count;
            else parent.Children.RemoveAt(insertIndex);

            foreach (var child in node.Children)
            {
                child.Parent = parent;
                parent.Children.Insert(insertIndex++, child);
            }

            if (parent.PreferredChildId == node.Id)
            {
                parent.PreferredChildId = node.Children.Count > 0
                    ? (node.PreferredChildId is { } pref && node.Children.Any(c => c.Id == pref) ? pref : node.Children[^1].Id)
                    : parent.Children.LastOrDefault()?.Id;
            }
        }

        _nodesById.Remove(node.Id);
        foreach (var child in node.Children) Estimate(child); // it keeps what it shared with the one that goes
        if (node.Archive is { } archive && !_nodesById.Values.Any(other => ReferenceEquals(other.Archive, archive)))
        {
            _expandedArchives.Remove(archive.Id);
            archive.SetExpanded(false);
        }
    }

    private static void Estimate(HistoryNode node) => node.EstimatedUncompressedBytes =
        node.UncompressedState is { } state ? EstimateBytes(state, node.Parent?.UncompressedState) : 0;

    /// <summary>What <paramref name="snapshot"/> holds in memory beyond the state before it, whose objects it shares (#417).</summary>
    internal static long EstimateBytes(GraphSnapshot snapshot, GraphSnapshot? before = null)
    {
        if (ReferenceEquals(snapshot, before)) return 64;
        long bytes = 256 + snapshot.Nodes.Count * 8L;
        var known = before is null ? null : GraphSharing.ById(before);
        if (snapshot.RenderView is { } renderView) bytes += 32 + renderView.Length * 2L;
        if (snapshot.TargetEngines is { } engines)
        {
            bytes += 32;
            foreach (var engine in engines) bytes += 32 + (engine?.Length ?? 0) * 2L;
        }
        if (snapshot.SortGroups is { } sortGroups) bytes += 32 + sortGroups.Count * 64L;
        if (snapshot.LodLevels is { } lodLevels) bytes += 64 + lodLevels.Tiers.Sum(tier => 48L + tier.Bands.Count * 8L);
        if (snapshot.ExposedItems is { } exposed) bytes += 32 + exposed.Count * 96L;
        if (snapshot.ResourceIdentities is { } resources)
        {
            bytes += 256 + (resources.Resources.Count + resources.ResourceBindings.Count +
                resources.ParameterBindings.Count + resources.Uses.Count + resources.ParameterUses.Count) * 128L;
        }

        foreach (var node in snapshot.Nodes)
        {
            var old = known?.GetValueOrDefault(node.Id);
            if (ReferenceEquals(old, node)) continue;
            bytes += 256 + (node.Name?.Length ?? 0) * 2L + (node.PortType?.Length ?? 0) * 2L;
            if (node.Curve is { } curve) bytes += 64 + curve.Keys.Count * 64L;
            if (node.SignalKeys is { } signalKeys) bytes += 32 + signalKeys.Count * 64L;
            if (node.Parameters is { } parameters && !ReferenceEquals(parameters, old?.Parameters))
            {
                for (var index = 0; index < parameters.Count; index++)
                {
                    var parameter = parameters[index];
                    bytes += 8;
                    if (old?.Parameters is { } others && index < others.Count && ReferenceEquals(others[index], parameter)) continue;
                    bytes += 64 + (parameter.Id?.Length ?? 0) * 2L + (parameter.Type?.Length ?? 0) * 2L;
                    bytes += EstimateJsonElementBytes(parameter.Value);
                }
            }
            if (node.GroupOverrides is { } overrides)
            {
                foreach (var item in overrides)
                {
                    bytes += 64;
                    if (item.Components is { } components)
                    {
                        foreach (var comp in components)
                        {
                            bytes += 32;
                            if (comp.Value is { } val) bytes += EstimateJsonElementBytes(val);
                            if (comp.Curve is { } itemCurve) bytes += 64 + itemCurve.Keys.Count * 64L;
                        }
                    }
                }
            }
            if (node.ChildGraph is { } child)
            {
                bytes += EstimateBytes(child, old?.ChildGraph);
            }
        }

        if (ReferenceEquals(snapshot.Connections, before?.Connections)) return bytes;
        foreach (var connection in snapshot.Connections)
        {
            bytes += 96 + (connection.SourcePortId?.Length ?? 0) * 2L + (connection.TargetPortId?.Length ?? 0) * 2L;
        }
        return bytes;
    }

    private static long EstimateJsonElementBytes(JsonElement element)
    {
        switch (element.ValueKind)
        {
            case JsonValueKind.String:
                return 32 + (element.GetString()?.Length ?? 0) * 2L;
            case JsonValueKind.Array:
                {
                    long total = 48;
                    foreach (var item in element.EnumerateArray())
                        total += EstimateJsonElementBytes(item);
                    return total;
                }
            case JsonValueKind.Object:
                {
                    long total = 64;
                    foreach (var property in element.EnumerateObject())
                        total += 32 + property.Name.Length * 2L + EstimateJsonElementBytes(property.Value);
                    return total;
                }
            default:
                return 24;
        }
    }

    private void ExpandForNode(HistoryNode node)
    {
        if (node.Archive is not { } archive) return;
        _expandedArchives.Add(archive.Id);
        archive.SetExpanded(true);
    }
    public void ToggleArchive(Guid id)
    {
        var archive = _nodesById.Values.Select(node => node.Archive).FirstOrDefault(block => block?.Id == id);
        if (archive is null) return;
        if (!_expandedArchives.Remove(id)) _expandedArchives.Add(id);
        archive.SetExpanded(_expandedArchives.Contains(id));
        OnStateChanged();
    }

    public IReadOnlyList<UndoRedoHistoryItem> GetDisplayItems()
    {
        var all = GetItems();
        var groups = _nodesById.Values.Where(node => node.Archive is not null)
            .GroupBy(node => node.Archive!.Id).ToArray();
        var mapped = all.ToDictionary(item => item.Id, item => item.Id);
        foreach (var group in groups)
            if (!_expandedArchives.Contains(group.Key)) foreach (var node in group) mapped[node.Id] = group.Key;
        var result = new List<UndoRedoHistoryItem>();
        var firsts = new Dictionary<Guid, Guid>();
        foreach (var group in groups)
        {
            var nodes = group.OrderBy(node => node.ArchiveIndex).ToArray();
            var first = nodes[0];
            firsts[first.Id] = group.Key;
            result.Add(new(group.Key, "Compressed history", first.BranchName, 0, false, false,
                first.Parent is { } parent ? mapped[parent.Id] : null, true, nodes.Length));
        }
        foreach (var item in all)
        {
            if (mapped[item.Id] != item.Id) continue;
            var parent = firsts.TryGetValue(item.Id, out var header) ? header :
                item.ParentId is { } id ? mapped[id] : (Guid?)null;
            result.Add(item with { ParentId = parent });
        }
        return result;
    }

    internal static UndoRedoHistorySnapshot LimitSavedHistory(UndoRedoHistorySnapshot snapshot, int maximum)
    {
        if (maximum <= 0 || snapshot.Entries.Count <= maximum) return snapshot;
        var keep = new HashSet<Guid> { snapshot.CurrentNodeId };
        if (maximum > 1) keep.Add(snapshot.RootId);
        foreach (var entry in snapshot.Entries.Reverse())
            if (keep.Count < maximum) keep.Add(entry.Id);
        // Old intermediate states and branches go. The blocks they shared with others are made anew, but not those of an earlier version (#564).
        var kept = snapshot.Keep(keep);
        return kept with
        {
            Entries = kept.Entries.Select(entry => entry.Archive?.Old is not null ? entry : entry.In(null, 0, entry.State)).ToArray(),
            Archives = kept.Archives.Where(block => block.Old is not null).ToArray()
        };
    }
}
