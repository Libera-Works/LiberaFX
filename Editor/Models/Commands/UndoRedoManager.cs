using LiberaFx.Models.Graph;
using LiberaFx.Services.Settings;

namespace LiberaFx.Models.Commands;

public sealed record UndoRedoHistoryItem(
    Guid Id,
    string Description,
    string BranchName,
    int Depth,
    bool IsCurrent,
    bool IsPinned,
    Guid? ParentId = null,
    bool IsArchive = false,
    int ArchiveCount = 0);

public sealed partial class UndoRedoManager : IDisposable
{
    private readonly Dictionary<Guid, HistoryNode> _nodesById = [];
    private Func<GraphSnapshot>? _captureState;
    private Action<GraphSnapshot>? _restoreState;
    private HistoryNode? _root;
    private HistoryNode? _current;
    private int _nextBranchNumber = 1;
    private long _nextSequence;
    private Guid _timelineRevisionId;
    private List<IUndoableCommand>? _compoundCommands;
    private bool _disposed;
    private bool _subscribedToBudgetChanges;

    public bool CanUndo => _current?.Parent is not null;

    public bool CanRedo => _current?.Children.Count > 0;

    public string CurrentBranch => _current?.BranchName ?? FirstBranch;

    public string CurrentDescription => _current?.Description ?? FirstDescription;

    public Guid CurrentNodeId => RequireCurrent().Id;

    public Guid TimelineRevisionId => _timelineRevisionId;

    public bool IsCurrentPinned => RequireCurrent().IsPinned;

    public event EventHandler? StateChanged;
    public event Action<string>? ActionPerformed;

    public bool IsDisposed => _disposed;

    /// <param name="restoreState">Throws InvalidDataException, before it changes anything, for a state that is no valid graph.</param>
    public void Configure(
        Func<GraphSnapshot> captureState,
        Action<GraphSnapshot> restoreState,
        Action<Action>? scheduleCompressionResult = null)
    {
        if (_disposed) return;
        ArgumentNullException.ThrowIfNull(captureState);
        ArgumentNullException.ThrowIfNull(restoreState);
        if (_captureState is not null)
        {
            throw new InvalidOperationException("The undo manager is already configured.");
        }

        _captureState = captureState;
        _restoreState = restoreState;
        _publishCompression = scheduleCompressionResult ?? (action => action());
        if (!_subscribedToBudgetChanges)
        {
            UndoHistoryPreferences.BudgetChanged += OnPreferencesBudgetChanged;
            _subscribedToBudgetChanges = true;
        }
        ResetToCurrentState();
    }

    /// <param name="into">The step that this edit belongs to, when it is still the last one: typing one text is one undo (#621).</param>
    public void Execute(IUndoableCommand command, Guid? into = null)
    {
        if (_disposed) return;
        ArgumentNullException.ThrowIfNull(command);
        if (_compoundCommands is not null)
        {
            command.Execute();
            _compoundCommands.Add(command);
            return;
        }
        var current = RequireCurrent();
        command.Execute();
        if (into == current.Id && current is { Parent: { } before, Children.Count: 0, IsPinned: false, UncompressedState: not null })
        {
            current.UncompressedState = GraphSharing.Share(before.State, CaptureState());
            current.EstimatedUncompressedBytes = EstimateBytes(current.UncompressedState, before.UncompressedState);
            current.CompressionSkipped = false;
            _timelineRevisionId = Guid.NewGuid();
            EnforceMemoryBudgetCore(UndoHistoryPreferences.MemoryBudgetBytes, notify: false);
            OnStateChanged();
            return;
        }

        var branchName = current.Children.Count == 0
            ? current.BranchName
            : CreateBranchName();
        var node = CreateNode(
            current,
            command.Description,
            branchName,
            false,
            GraphSharing.Share(current.State, CaptureState()));
        current.Children.Add(node);
        current.PreferredChildId = node.Id;
        _nodesById.Add(node.Id, node);
        _current = node;
        _timelineRevisionId = Guid.NewGuid();
        EnforceMemoryBudgetCore(UndoHistoryPreferences.MemoryBudgetBytes, notify: false);
        OnStateChanged();
        ActionPerformed?.Invoke(command.Description);
        QueueColdCompression();
    }

    public void RunCompound(string description, Action action)
    {
        if (_disposed) return;
        ArgumentException.ThrowIfNullOrWhiteSpace(description);
        ArgumentNullException.ThrowIfNull(action);
        if (_compoundCommands is not null)
        {
            action();
            return;
        }
        var before = CaptureState();
        var commands = new List<IUndoableCommand>();
        _compoundCommands = commands;
        try
        {
            action();
        }
        catch (Exception error)
        {
            _compoundCommands = null;
            if (commands.Count > 0) TakeBack(before, error); // the edit that failed took itself back
            throw;
        }
        _compoundCommands = null;
        if (commands.Count == 0) return;
        if (commands.Count == 1) description = commands[0].Description;
        var current = RequireCurrent();
        var branchName = current.Children.Count == 0 ? current.BranchName : CreateBranchName();
        var node = CreateNode(current, description, branchName, false, GraphSharing.Share(current.State, CaptureState()));
        current.Children.Add(node);
        current.PreferredChildId = node.Id;
        _nodesById.Add(node.Id, node);
        _current = node;
        _timelineRevisionId = Guid.NewGuid();
        EnforceMemoryBudgetCore(UndoHistoryPreferences.MemoryBudgetBytes, notify: false);
        OnStateChanged();
        ActionPerformed?.Invoke(description);
        QueueColdCompression();
    }

    /// <summary>The document goes back because an edit failed, and not because somebody asked the history.</summary>
    public bool IsTakingBack { get; private set; }

    // The history has whole documents, so an edit of a graph has no way back of its own (InlineGraphEditCommand).
    private void TakeBack(GraphSnapshot before, Exception error)
    {
        IsTakingBack = true;
        try
        {
            RestoreState(before);
            OnStateChanged();
        }
        catch (Exception recovery) { error.Data[CompositeUndoableCommand.RecoveryErrorsKey] = recovery; } // the first error is the one to read
        finally { IsTakingBack = false; }
    }

    public bool Undo()
    {
        if (_disposed) return false;
        var current = RequireCurrent();
        if (current.Parent is not { } parent)
        {
            return false;
        }

        if (!TryRestore(parent)) return Undo();
        if (SetPreferredChild(parent, current.Id))
        {
            _timelineRevisionId = Guid.NewGuid();
        }

        _current = parent;
        OnStateChanged();
        ActionPerformed?.Invoke(HostTexts.Get("History.Undo", "Undo: {0}", ShownDescription(current)));
        return true;
    }

    public bool Redo()
    {
        if (_disposed) return false;
        var current = RequireCurrent();
        var child = current.Children.FirstOrDefault(
            item => item.Id == current.PreferredChildId) ?? current.Children.LastOrDefault();
        if (child is null)
        {
            return false;
        }

        if (!TryRestore(child)) return Redo();
        if (SetPreferredChild(current, child.Id))
        {
            _timelineRevisionId = Guid.NewGuid();
        }

        _current = child;
        OnStateChanged();
        ActionPerformed?.Invoke(HostTexts.Get("History.Redo", "Redo: {0}", ShownDescription(child)));
        return true;
    }

    public bool NavigateTo(Guid nodeId)
    {
        if (_disposed) return false;
        if (!_nodesById.TryGetValue(nodeId, out var target))
        {
            return false;
        }

        if (target == _current)
        {
            return true;
        }

        if (!TryRestore(target)) return false;
        if (SetPreferredPath(target))
        {
            _timelineRevisionId = Guid.NewGuid();
        }

        _current = target;
        OnStateChanged();
        ActionPerformed?.Invoke(HostTexts.Get("History.Navigate", "History: {0}", ShownDescription(target)));
        return true;
    }

    public void SetPinned(Guid nodeId, bool isPinned)
    {
        if (_disposed) return;
        if (!_nodesById.TryGetValue(nodeId, out var node))
        {
            throw new KeyNotFoundException($"History entry '{nodeId}' was not found.");
        }

        if (node.IsPinned == isPinned)
        {
            return;
        }

        node.IsPinned = isPinned;
        _timelineRevisionId = Guid.NewGuid();
        OnStateChanged();
        ActionPerformed?.Invoke(isPinned ? HostTexts.Get("History.Pin", "Pin: {0}", ShownDescription(node)) : HostTexts.Get("History.Unpin", "Unpin: {0}", ShownDescription(node)));
    }

    public bool DeleteNode(Guid nodeId)
    {
        if (_disposed) return false;
        if (!_nodesById.TryGetValue(nodeId, out var node) || node.Parent is null)
        {
            return false;
        }
        bool HasPinned(HistoryNode candidate) =>
            candidate.IsPinned || candidate.Children.Any(HasPinned);
        if (HasPinned(node))
        {
            return false;
        }
        bool Contains(HistoryNode root, HistoryNode? target) =>
            target is not null && (ReferenceEquals(root, target) || root.Children.Any(child => Contains(child, target)));
        if (Contains(node, _current) && !NavigateTo(node.Parent.Id))
        {
            return false;
        }
        node.Parent.Children.Remove(node);
        void RemoveSubtree(HistoryNode current)
        {
            foreach (var child in current.Children) RemoveSubtree(child);
            _nodesById.Remove(current.Id);
        }
        RemoveSubtree(node);
        _timelineRevisionId = Guid.NewGuid();
        OnStateChanged();
        ActionPerformed?.Invoke(HostTexts.Get("History.Delete", "Delete history: {0}", ShownDescription(node)));
        return true;
    }

    public IReadOnlyList<UndoRedoHistoryItem> GetItems()
    {
        var items = new List<UndoRedoHistoryItem>(_nodesById.Count);
        if (_root is not null)
        {
            AppendItems(_root, 0, items);
        }

        return items;
    }

    public UndoRedoHistorySnapshot CreateSnapshot(bool forSaving = false)
    {
        var root = _root ?? throw new InvalidOperationException("The undo manager is not configured.");
        var current = RequireCurrent();
        var entries = new List<UndoRedoHistoryEntry>(_nodesById.Count);
        AppendEntries(root, entries);
        var snapshot = new UndoRedoHistorySnapshot(
            root.Id,
            current.Id,
            _timelineRevisionId,
            _nextBranchNumber,
            entries, _nodesById.Values.Select(node => node.Archive).OfType<UndoHistoryArchive>().DistinctBy(block => block.Id).ToArray());
        return forSaving ? LimitSavedHistory(snapshot, UndoHistoryPreferences.EffectiveMaximumSavedEntries) : snapshot;
    }

    public void LoadSnapshot(UndoRedoHistorySnapshot snapshot)
    {
        if (_disposed) return;
        ArgumentNullException.ThrowIfNull(snapshot);
        if (_captureState is null)
        {
            throw new InvalidOperationException("The undo manager is not configured.");
        }

        if (snapshot.Entries is null ||
            snapshot.Entries.Count == 0 ||
            snapshot.NextBranchNumber < 1)
        {
            throw new InvalidDataException("The project contains an invalid history timeline.");
        }

        var entriesById = new Dictionary<Guid, UndoRedoHistoryEntry>();
        foreach (var entry in snapshot.Entries)
        {
            if (entry is null ||
                entry.Id == Guid.Empty ||
                string.IsNullOrWhiteSpace(entry.Description) ||
                string.IsNullOrWhiteSpace(entry.BranchName) ||
                entry.UncompressedState is null && entry.Archive is null ||
                !entriesById.TryAdd(entry.Id, entry))
            {
                throw new InvalidDataException("The project contains an invalid or duplicate history entry.");
            }
        }

        var roots = snapshot.Entries.Where(entry => entry.ParentId is null).ToArray();
        if (roots.Length != 1 || roots[0].Id != snapshot.RootId)
        {
            throw new InvalidDataException("The project history must contain exactly one root entry.");
        }

        foreach (var entry in snapshot.Entries)
        {
            if (entry.ParentId is { } parentId && !entriesById.ContainsKey(parentId))
            {
                throw new InvalidDataException("The project history references a missing parent entry.");
            }
        }

        var nodes = snapshot.Entries.ToDictionary(
            entry => entry.Id,
            entry => CreateNode(
                null,
                entry.Description,
                entry.BranchName,
                entry.IsPinned,
                entry.UncompressedState,
                entry.Id,
                entry.Archive,
                entry.ArchiveIndex));
        foreach (var entry in snapshot.Entries)
        {
            var node = nodes[entry.Id];
            node.PreferredChildId = entry.PreferredChildId;
            if (entry.ParentId is { } parentId)
            {
                var parent = nodes[parentId];
                node.Parent = parent;
                parent.Children.Add(node);
            }
        }

        foreach (var node in nodes.Values)
        {
            if (node.PreferredChildId is { } preferredId &&
                !node.Children.Any(child => child.Id == preferredId))
            {
                throw new InvalidDataException("The project history has an invalid redo branch.");
            }
        }

        var root = nodes[snapshot.RootId];
        var visited = new HashSet<Guid>();
        Visit(root, visited);
        if (visited.Count != nodes.Count || !nodes.TryGetValue(snapshot.CurrentNodeId, out var current))
        {
            throw new InvalidDataException("The project history is disconnected or has no current entry.");
        }

        CancelCompression();
        _expandedArchives.Clear();
        ExpandForNode(current);
        RestoreState(current.State);
        _nodesById.Clear();
        foreach (var node in nodes.Values)
        {
            _nodesById.Add(node.Id, node);
            Estimate(node);
        }

        _root = root;
        _current = current;
        _timelineRevisionId = snapshot.TimelineRevisionId == Guid.Empty
            ? Guid.NewGuid()
            : snapshot.TimelineRevisionId;
        _nextBranchNumber = snapshot.NextBranchNumber;
        EnforceMemoryBudgetCore(UndoHistoryPreferences.MemoryBudgetBytes, notify: false);
        OnStateChanged();

        void Visit(HistoryNode node, HashSet<Guid> seen)
        {
            var pending = new Stack<HistoryNode>(); pending.Push(node);
            while (pending.TryPop(out var next))
            {
                if (!seen.Add(next.Id)) throw new InvalidDataException("The project history contains a cycle.");
                foreach (var child in next.Children) pending.Push(child);
            }
        }
    }

    public void Clear()
    {
        if (_disposed) return;
        CancelCompression();
        ResetToCurrentState();
        OnStateChanged();
    }

    public void Dispose()
    {
        if (_disposed) return;
        _disposed = true;
        if (_subscribedToBudgetChanges)
        {
            UndoHistoryPreferences.BudgetChanged -= OnPreferencesBudgetChanged;
            _subscribedToBudgetChanges = false;
        }
        CancelCompression();
        foreach (var node in _nodesById.Values)
        {
            node.Archive?.SetExpanded(false);
        }
        _nodesById.Clear();
        _expandedArchives.Clear();
        _root = null;
        _current = null;
        _captureState = null;
        _restoreState = null;
        StateChanged = null;
        ActionPerformed = null;
    }

    private void OnPreferencesBudgetChanged(object? sender, EventArgs e)
    {
        if (_disposed || _root is null) return;
        EnforceMemoryBudget();
    }

    private void ResetToCurrentState()
    {
        var state = CaptureState();
        var root = CreateNode(null, FirstDescription, FirstBranch, false, state);
        _nodesById.Clear();
        _nodesById.Add(root.Id, root);
        _root = root;
        _current = root;
        _timelineRevisionId = Guid.NewGuid();
        _nextBranchNumber = 1;
        _expandedArchives.Clear();
    }

    private bool SetPreferredPath(HistoryNode node)
    {
        var path = new Stack<HistoryNode>();
        for (var current = node; current.Parent is not null; current = current.Parent)
        {
            path.Push(current);
        }

        var changed = false;
        while (path.TryPop(out var child))
        {
            changed |= SetPreferredChild(child.Parent!, child.Id);
        }

        return changed;
    }

    private static bool SetPreferredChild(HistoryNode node, Guid childId)
    {
        if (node.PreferredChildId == childId)
        {
            return false;
        }

        node.PreferredChildId = childId;
        return true;
    }

    private const string FirstDescription = "Start";
    private const string FirstBranch = "Main";
    private const string BranchPrefix = "Branch ";

    // The first state and the branches have names that nobody typed. They are stored in English, so that a file does not change with the language of the
    // editor, and are shown in its language.
    private static string ShownDescription(HistoryNode node) => ShownDescription(node.Description, node.Parent is null);
    internal static string ShownDescription(string description, bool isFirst) => isFirst && description == FirstDescription ? HostTexts.Get("History.Start", FirstDescription) : description;
    internal static string ShownBranch(string name) => name == FirstBranch ? HostTexts.Get("History.MainBranch", FirstBranch)
        : name.StartsWith(BranchPrefix, StringComparison.Ordinal) && int.TryParse(name.AsSpan(BranchPrefix.Length), out var number) ? HostTexts.Get("History.Branch", "Branch {0}", number) : name;

    private string CreateBranchName()
    {
        string branchName;
        do
        {
            branchName = $"{BranchPrefix}{_nextBranchNumber++}";
        }
        while (_nodesById.Values.Any(node => node.BranchName == branchName));

        return branchName;
    }

    private void AppendItems(HistoryNode node, int depth, ICollection<UndoRedoHistoryItem> items)
    {
        var pending = new Stack<(HistoryNode Node, int Depth)>(); pending.Push((node, depth));
        while (pending.TryPop(out var item))
        {
            var current = item.Node;
            items.Add(new(current.Id, current.Description, current.BranchName, item.Depth,
                current == _current, current.IsPinned, current.Parent?.Id));
            for (var index = current.Children.Count - 1; index >= 0; --index) pending.Push((current.Children[index], item.Depth + 1));
        }
    }

    private static void AppendEntries(HistoryNode node, ICollection<UndoRedoHistoryEntry> entries)
    {
        var pending = new Stack<HistoryNode>(); pending.Push(node);
        while (pending.TryPop(out var current))
        {
            var entry = new UndoRedoHistoryEntry(current.Id, current.Parent?.Id, current.PreferredChildId,
                current.Description, current.BranchName, current.IsPinned, current.UncompressedState,
                current.Archive, current.ArchiveIndex);
            entries.Add(entry);
            for (var index = current.Children.Count - 1; index >= 0; --index) pending.Push(current.Children[index]);
        }
    }

    private GraphSnapshot CaptureState() =>
        (_captureState ?? throw new InvalidOperationException("The undo manager is not configured."))();

    private void RestoreState(GraphSnapshot state) =>
        (_restoreState ?? throw new InvalidOperationException("The undo manager is not configured."))(state);

    // #417: a state from a file that this version refuses is no reason to end undo: it leaves the history, and that is said.
    private bool TryRestore(HistoryNode node)
    {
        try
        {
            ExpandForNode(node);
            RestoreState(node.State);
            return true;
        }
        catch (InvalidDataException error)
        {
            RemoveSingleNode(node);
            _timelineRevisionId = Guid.NewGuid();
            OnStateChanged();
            ActionPerformed?.Invoke(HostTexts.Get("History.LeftOut", "History entry left out: {0} ({1})", ShownDescription(node), error.Message));
            return false;
        }
    }

    private HistoryNode RequireCurrent() =>
        _current ?? throw new InvalidOperationException("The undo manager is not configured.");

    private void OnStateChanged()
    {
        StateChanged?.Invoke(this, EventArgs.Empty);
    }

    private HistoryNode CreateNode(
        HistoryNode? parent,
        string description,
        string branchName,
        bool isPinned,
        GraphSnapshot? state,
        Guid? id = null,
        UndoHistoryArchive? archive = null,
        int archiveIndex = 0) =>
        new(
            id ?? Guid.NewGuid(),
            parent,
            description,
            branchName,
            isPinned,
            state,
            ++_nextSequence,
            state is null ? 0 : EstimateBytes(state, parent?.UncompressedState))
        {
            Archive = archive,
            ArchiveIndex = archiveIndex
        };

    private sealed class HistoryNode(
        Guid id,
        HistoryNode? parent,
        string description,
        string branchName,
        bool isPinned,
        GraphSnapshot? state,
        long sequence,
        long estimatedUncompressedBytes)
    {
        public Guid Id { get; } = id;

        public HistoryNode? Parent { get; set; } = parent;

        public string Description { get; } = description;

        public string BranchName { get; } = branchName;

        public bool IsPinned { get; set; } = isPinned;

        public long Sequence { get; } = sequence;

        public long EstimatedUncompressedBytes { get; set; } = estimatedUncompressedBytes;

        public bool CompressionSkipped { get; set; }

        public GraphSnapshot? UncompressedState { get; set; } = state;
        public UndoHistoryArchive? Archive { get; set; }
        public int ArchiveIndex { get; set; }
        public GraphSnapshot State => UncompressedState ?? Archive?.Read(ArchiveIndex)
            ?? throw new InvalidDataException("History state is unavailable.");

        public List<HistoryNode> Children { get; } = [];

        public Guid? PreferredChildId { get; set; }
    }
}
