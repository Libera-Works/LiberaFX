using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Settings;

namespace LiberaFx.ViewModels.Graph;

/// <summary>#180/#184: Effect nodes, another effect (.lfxproj) played inside this one. The node references the file;
/// its content is expanded from the file and never saved in this project (docs/design/effect-node.md).</summary>
public sealed partial class GraphWorkspaceViewModel
{
    /// <summary>Asks the window to open an effect file in its own tab (double-click on an Effect node).</summary>
    public event Action<string>? OpenEffectRequested;

    /// <summary>This project's file, or null while it has never been saved.</summary>
    public string? ProjectFilePath =>
        ProjectFileKey is { } key && Uri.TryCreate(key, UriKind.Absolute, out var uri) && uri.IsFile ? uri.LocalPath : null;

    /// <summary>Places an Effect node that plays <paramref name="path"/> (an .lfxproj) in the current graph.</summary>
    public GraphNodeViewModel AddEffectNode(string path, double x, double y)
    {
        if (!double.IsFinite(x) || !double.IsFinite(y)) throw new ArgumentException("A finite position is required.");
        if (!Path.GetExtension(path).Equals(".lfxproj", StringComparison.OrdinalIgnoreCase))
            throw new ArgumentException(LocalizationService.Shared.Get("Effect.NotAProject"));
        EnsurePathEditable();
        var effect = EffectNodeAssets.Load(Path.GetFullPath(path));
        var snapshot = EffectNodeAssets.CreateNode(effect, ProjectFilePath, AssetId, x, y);
        ValidateSnapshot(snapshot.ChildGraph!, new HashSet<Guid>(), _graphPath.Count + 1, GraphNodeKind.SpawnableGroup);
        var definition = GraphNodeDefinition.Find(GraphNodeKind.SpawnableGroup)!;
        var node = new GraphNodeViewModel(this, definition, snapshot.Name, x, y, snapshot.Id,
            childGraph: snapshot.ChildGraph, parameters: snapshot.Parameters);
        ExecuteEdit(new AddGraphNodeCommand(this, node, Nodes.Count));
        SelectNode(node);
        SetConnectionStatus("Effect.Added", snapshot.Name);
        return node;
    }

    /// <summary>The effect files in this project's folder and its subfolders (at most 200), for Add Node ▸ Effects.
    /// Empty while the project has never been saved.</summary>
    public IReadOnlyList<string> EffectCatalogFiles() => EffectFilesBeside(ProjectFilePath);

    /// <summary>What <see cref="LookForEffectFilesAsync"/> found the last time.</summary>
    internal IReadOnlyList<string> FoundEffectFiles { get; private set; } = [];

    /// <summary>Looks for the files beside the window, as a folder can hold much, and tells the node list.</summary>
    internal async Task LookForEffectFilesAsync()
    {
        var own = ProjectFilePath;
        FoundEffectFiles = await Task.Run(() => EffectFilesBeside(own));
        OnPropertyChanged(nameof(FoundEffectFiles));
    }

    private static IReadOnlyList<string> EffectFilesBeside(string? project)
    {
        if (project is not { } own || Path.GetDirectoryName(own) is not { } directory) return [];
        try
        {
            return Directory.EnumerateFiles(directory, "*.lfxproj", new EnumerationOptions
                {
                    RecurseSubdirectories = true, MaxRecursionDepth = 2, IgnoreInaccessible = true,
                    AttributesToSkip = FileAttributes.ReparsePoint | FileAttributes.Hidden
                })
                .Where(path => !string.Equals(Path.GetFullPath(path), Path.GetFullPath(own), StringComparison.OrdinalIgnoreCase))
                .Order(StringComparer.OrdinalIgnoreCase).Take(200).ToArray();
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException) { return []; }
    }

    /// <summary>Each Effect node in the project and how its content compares with its file.</summary>
    public IReadOnlyList<EffectNodeAssets.EffectStatus> EffectStatuses() =>
        EffectNodeAssets.Statuses(CreateSnapshot(), ProjectFilePath);

    // #184: the files the Effect nodes were last expanded from; undo and redo expand from these (no file reads).
    private EffectNodeAssets.EffectFiles _effectFiles = new();

    /// <summary>#184: expands every Effect node from its file (re-reading the files). Runs when the document is opened,
    /// when you come back to it, and when another document is saved, so edits to an effect reach the effects that play
    /// it. Not an edit of this project: only when a file lost a pin (its wires are removed) or moved (the path is
    /// updated) does it become one undoable step. Returns how many nodes changed.</summary>
    public int RefreshEffectNodes(Guid? only = null)
    {
        Avalonia.Threading.Dispatcher.UIThread.VerifyAccess();
        if (!HasEffectNodes(_document._rootSnapshot)) return 0;
        var before = CreateSnapshot();
        _effectFiles = new EffectNodeAssets.EffectFiles();
        var after = EffectNodeAssets.Expand(before, ProjectFilePath, AssetId, _effectFiles, out var notes, force: only is not null);
        foreach (var note in notes) SetConnectionStatus("Effect.Note", note);
        if (ReferenceEquals(before, after)) return 0;
        var count = CountChanged(before, after);
        if (GraphSnapshot.ContentEquals(EffectNodeAssets.StripCopies(before), EffectNodeAssets.StripCopies(after)))
            RestoreSnapshotForCommand(after);
        else
            ExecuteEdit(new ReplaceGraphSnapshotCommand(this, before, after, HostTexts.Get("History.EffectNodes", "Update Effect nodes"),
                EffectHiddenIds(before)));
        if (count > 0) SetConnectionStatus("Effect.Updated", count);
        return count;
    }

    /// <summary>#184: after this project was saved to another folder (<paramref name="previousProjectPath"/> was its
    /// file before), its Effect node paths are rewritten to stay relative to the new folder, as the file was saved; the
    /// undo history's too (#353), which may hold Effect nodes the graph has no longer.</summary>
    public void RebaseEffectLinks(string? previousProjectPath)
    {
        if (ProjectFilePath is not { } current || string.Equals(Folder(previousProjectPath), Folder(current),
                StringComparison.OrdinalIgnoreCase)) return;
        if (HasEffectNodes(_document._rootSnapshot))
        {
            var before = CreateSnapshot();
            var after = EffectNodeAssets.RebaseLinks(before, previousProjectPath, current);
            if (!ReferenceEquals(before, after)) RestoreSnapshotForCommand(after);
        }
        _history.RewriteStates(state => EffectNodeAssets.RebaseLinks(state, previousProjectPath, current), EffectNodeSchema.ParameterId);

        static string? Folder(string? project) => project is null ? null : Path.GetDirectoryName(Path.GetFullPath(project));
    }

    /// <summary>#184: the selection for the clipboard, with Effect node paths made absolute (the paste may land in a
    /// project in another folder).</summary>
    public GraphSnapshot CreateClipboardSnapshot() =>
        EffectNodeAssets.RebaseLinks(CreateSelectionSnapshot(), ProjectFilePath, null);

    // #184: pasted Effect nodes: paths relative to this project again, and their files read now, which refuses an effect
    // that plays this one (a cycle) before it is placed.
    private GraphSnapshot PrepareEffectPaste(GraphSnapshot snapshot)
    {
        if (!HasEffectNodes(snapshot)) return snapshot;
        snapshot = EffectNodeAssets.RebaseLinks(snapshot, null, ProjectFilePath);
        var expanded = EffectNodeAssets.Expand(snapshot, ProjectFilePath, AssetId, _effectFiles, out var notes, force: true);
        foreach (var note in notes) SetConnectionStatus("Effect.Note", note);
        return expanded;
    }

    // Undo and redo restore the saved form (interfaces only); this puts the effects' content back from the files read
    // last time. A failure leaves the interface (the node shows as missing) instead of breaking the undo.
    private GraphSnapshot ExpandForHistory(GraphSnapshot snapshot)
    {
        snapshot = GlobalGameIoLowering.Refresh(snapshot, out _); // #290: an older state may hold a name the list has changed since
        if (!HasEffectNodes(snapshot)) return snapshot;
        try { return EffectNodeAssets.Expand(snapshot, ProjectFilePath, AssetId, _effectFiles, out _); }
        catch (InvalidDataException) { return snapshot; }
    }

    private static bool HasEffectNodes(GraphSnapshot graph) => graph.Nodes.Any(node =>
        EffectNodeSchema.IsEffect(node) || node.ChildGraph is { } child && HasEffectNodes(child));

    /// <summary>Make Unique: copies the effect's content into this project as an ordinary, editable Spawnable Group; it
    /// no longer references the file. Shapes that it emits from become shapes of this document (#192).</summary>
    public void MakeEffectUnique(Guid nodeId) =>
        RewriteNode(nodeId, (document, node) => EffectNodeSchema.Read(node) is not { } link
            ? throw new InvalidOperationException(LocalizationService.Shared.Get("Effect.NotEffect"))
            : !link.IsExpanded
                ? throw new InvalidOperationException(LocalizationService.Shared.Get("Effect.MakeUniqueMissing", node.Name))
                : WithShapesOf(document, node.ChildGraph!, out var content) is not { } whole
                    ? throw new InvalidOperationException(LocalizationService.Shared.Get("Effect.MakeUniqueGraphs", node.Name)) // #377: a group has none of its own
                    : (EffectNodeSchema.WithLink(node, null) with { ChildGraph = content }, whole), HostTexts.Get("History.EffectUnique", "Make Effect node unique"),
            node => node.ChildGraph is { } child && GraphLayers.Find(child, GraphLayer.Attribute) is { } layer ? new HashSet<Guid> { layer.Id } : null);

    /// <summary>Opens the Effect node's file in its own tab.</summary>
    public bool OpenEffectFile(GraphNodeViewModel node)
    {
        if (node.EffectLink is not { } link) return false;
        var directory = ProjectFilePath is { } own ? Path.GetDirectoryName(own) : null;
        var path = EffectNodeAssets.ResolvePath(link.Path, directory);
        if (!File.Exists(path))
        {
            SetConnectionStatus("Effect.Missing", node.Name, path);
            return true;
        }
        OpenEffectRequested?.Invoke(path);
        return true;
    }

    private void RewriteNode(Guid nodeId, Func<GraphSnapshot, GraphNodeSnapshot, (GraphNodeSnapshot Node, GraphSnapshot Document)> rewrite,
        string description, Func<GraphNodeSnapshot, IReadOnlySet<Guid>?>? allowRemovingHidden = null)
    {
        Avalonia.Threading.Dispatcher.UIThread.VerifyAccess();
        var before = CreateSnapshot();
        static GraphNodeSnapshot? Find(GraphSnapshot graph, Guid id) => graph.Nodes.FirstOrDefault(node => node.Id == id) ??
            graph.Nodes.Where(node => node.ChildGraph is not null && !EffectNodeSchema.IsEffect(node)).Select(node => Find(node.ChildGraph!, id)).FirstOrDefault(node => node is not null);
        var original = Find(before, nodeId) ?? throw new InvalidOperationException(LocalizationService.Shared.Get("Effect.NotEffect"));
        var allowed = allowRemovingHidden?.Invoke(original);
        var (written, document) = rewrite(before, original);
        var after = MapNode(document, nodeId, _ => written);
        ExecuteEdit(new ReplaceGraphSnapshotCommand(this, before, after, description, allowed));
    }

    private static HashSet<Guid>? EffectHiddenIds(GraphSnapshot snapshot)
    {
        HashSet<Guid>? ids = null;
        void Visit(GraphSnapshot graph, bool inEffect)
        {
            foreach (var node in graph.Nodes)
            {
                var inside = inEffect || EffectNodeSchema.IsEffect(node);
                if (inEffect && GraphLayers.IsHidden(node.Kind)) (ids ??= []).Add(node.Id);
                if (node.ChildGraph is { } child) Visit(child, inside);
            }
        }
        Visit(snapshot, false);
        return ids;
    }

    private static int CountChanged(GraphSnapshot before, GraphSnapshot after)
    {
        var count = 0;
        var old = new Dictionary<Guid, GraphNodeSnapshot>();
        void Collect(GraphSnapshot graph) { foreach (var node in graph.Nodes) { old[node.Id] = node; if (node.ChildGraph is { } c && !EffectNodeSchema.IsEffect(node)) Collect(c); } }
        void Compare(GraphSnapshot graph)
        {
            foreach (var node in graph.Nodes)
            {
                if (EffectNodeSchema.TryRead(node) is { } link)
                {
                    if (!old.TryGetValue(node.Id, out var previous) || EffectNodeSchema.TryRead(previous)?.Revision != link.Revision) count++;
                }
                else if (node.ChildGraph is { } child) Compare(child);
            }
        }
        Collect(before);
        Compare(after);
        return count;
    }
}
