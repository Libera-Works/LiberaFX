using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Settings;

namespace LiberaFx.ViewModels.Graph;

/// <summary>#180: Effect nodes, another effect (.lfxproj) played inside this one (docs/design/effect-node.md).</summary>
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
        ValidateSnapshot(snapshot.ChildGraph!, new HashSet<Guid>(), _graphPath.Count + 1);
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
    public IReadOnlyList<string> EffectCatalogFiles()
    {
        if (ProjectFilePath is not { } own || Path.GetDirectoryName(own) is not { } directory) return [];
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

    /// <summary>Each Effect node in the project and how its copy compares with its file.</summary>
    public IReadOnlyList<EffectNodeAssets.EffectStatus> EffectStatuses() =>
        EffectNodeAssets.Statuses(CreateSnapshot(), ProjectFilePath);

    /// <summary>Rebuilds Effect node copies whose files changed: every unlocked one, or <paramref name="only"/> (also
    /// when locked). One undoable edit; returns how many copies changed.</summary>
    public int RefreshEffectNodes(Guid? only = null)
    {
        var before = CreateSnapshot();
        if (only is null && !EffectNodeAssets.Statuses(before, ProjectFilePath).Any(item => item.UpdateAvailable && !item.Locked))
            return 0;
        var after = EffectNodeAssets.Refresh(before, ProjectFilePath, AssetId, out var notes, only);
        foreach (var note in notes) SetConnectionStatus("Effect.Note", note);
        if (ReferenceEquals(before, after)) return 0;
        var count = CountChanged(before, after);
        ExecuteEdit(new ReplaceGraphSnapshotCommand(this, before, after, "Update Effect nodes"));
        SetConnectionStatus("Effect.Updated", count);
        return count;
    }

    /// <summary>Locks (keeps the saved copy) or unlocks (follows the file) an Effect node.</summary>
    public void SetEffectLocked(Guid nodeId, bool locked) =>
        RewriteNode(nodeId, node => EffectNodeSchema.Read(node) is { } link
            ? EffectNodeSchema.WithLink(node, link with { Locked = locked })
            : throw new InvalidOperationException(LocalizationService.Shared.Get("Effect.NotEffect")),
            locked ? "Lock Effect node" : "Unlock Effect node");

    /// <summary>Make Unique: the node keeps its copy as an ordinary, editable Spawnable Group without a file.</summary>
    public void MakeEffectUnique(Guid nodeId) =>
        RewriteNode(nodeId, node => EffectNodeSchema.IsEffect(node)
            ? EffectNodeSchema.WithLink(node, null)
            : throw new InvalidOperationException(LocalizationService.Shared.Get("Effect.NotEffect")), "Make Effect node unique");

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

    private void RewriteNode(Guid nodeId, Func<GraphNodeSnapshot, GraphNodeSnapshot> rewrite, string description)
    {
        Avalonia.Threading.Dispatcher.UIThread.VerifyAccess();
        var before = CreateSnapshot();
        var found = false;
        GraphSnapshot Visit(GraphSnapshot graph) => graph with
        {
            Nodes = graph.Nodes.Select(node =>
            {
                if (node.Id == nodeId && !found) { found = true; return rewrite(node); }
                return node.ChildGraph is { } child && !EffectNodeSchema.IsEffect(node) ? node with { ChildGraph = Visit(child) } : node;
            }).ToArray()
        };
        var after = Visit(before);
        if (!found) throw new InvalidOperationException(LocalizationService.Shared.Get("Effect.NotEffect"));
        ExecuteEdit(new ReplaceGraphSnapshotCommand(this, before, after, description));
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
                if (EffectNodeSchema.Read(node) is { } link)
                {
                    if (!old.TryGetValue(node.Id, out var previous) || EffectNodeSchema.Read(previous)?.Revision != link.Revision) count++;
                }
                else if (node.ChildGraph is { } child) Compare(child);
            }
        }
        Collect(before);
        Compare(after);
        return count;
    }
}
