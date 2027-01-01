using System.Text.Json;
using Avalonia.Threading;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Models.Resources;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Settings;

namespace LiberaFx.ViewModels.Graph;

public sealed partial class GraphWorkspaceViewModel
{
    private readonly GraphWorkspaceViewModel _document;
    // One editing state per absolute graph path. Controls never own a competing child snapshot/history.
    private readonly Dictionary<string, WeakReference<GraphWorkspaceViewModel>> _inlineWorkspaces = [];
    private bool _inlinePathExists = true;
    private int _inlineRootDepth;
    private GraphWorkspaceViewModel? _activeEditingWorkspace;
    public bool IsInlineWorkspace => !ReferenceEquals(_document, this);
    public bool ShowInlineNavigationBar => IsInlineWorkspace && _graphPath.Count > _inlineRootDepth;
    public bool ShowTopNavigationBar => !IsInlineWorkspace || ShowInlineNavigationBar;
    public GraphWorkspaceViewModel Document => _document;
    public GraphWorkspaceViewModel ActiveEditingWorkspace => _document._activeEditingWorkspace ?? _document;
    public IReadOnlyList<Guid> GraphPath => _graphPath.ToArray();
    public event EventHandler<GraphWorkspaceViewModel>? EditingWorkspaceActivated;

    public bool IsInlineHostedFor(GraphNodeViewModel node) =>
        IsInlineWorkspace &&
        _graphPath.Count >= _inlineRootDepth &&
        _graphPath.Take(_inlineRootDepth).SequenceEqual(node.Workspace.GraphPath.Append(node.Id));

    public bool EnterInlineStage(GraphNodeViewModel node) => EnterGraphCore(node, inspectLocked: false);

    public void ActivateEditingWorkspace()
    {
        Dispatcher.UIThread.VerifyAccess();
        _document._activeEditingWorkspace = this;
        _document.EditingWorkspaceActivated?.Invoke(_document, this);
    }

    internal void RunAuthoringAction(Action action)
    {
        try { action(); }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or
            InvalidOperationException or ArgumentException)
        {
            ReportStatus(ex.Message);
        }
    }

    public bool IsReadOnly
    {
        get
        {
            if (!_inlinePathExists)
            {
                return true;
            }

            try { EnsurePathEditable(); return false; }
            catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or
                InvalidOperationException or ArgumentException) { return true; }
        }
    }

    private void EnsurePathEditable(bool containingInstanceValue = false)
    {
        if (!_inlinePathExists)
        {
            throw new InvalidOperationException(LocalizationService.Shared.Get("Inline.MissingGraph"));
        }

        var graph = _document._rootSnapshot;
        for (var index = 0; index < _graphPath.Count; index++)
        {
            var owner = graph.Nodes.FirstOrDefault(node => node.Id == _graphPath[index]);
            if (owner?.ChildGraph is null)
            {
                throw new InvalidOperationException(LocalizationService.Shared.Get("Inline.MissingGraph"));
            }

            if (EffectNodeSchema.IsEffect(owner))
                throw new InvalidOperationException(LocalizationService.Shared.Get("Effect.ReadOnly", owner.Name));
            if (!containingInstanceValue || index != _graphPath.Count - 1)
            {
                EnsureAssetUnlocked(owner.GroupAsset);
            }

            graph = owner.ChildGraph;
        }
    }

    // Every existing editing command goes through this gate, including MCP/non-UI commands.
    // History captures the full document only after the edited level has been merged.
    internal void ExecuteEdit(IUndoableCommand command, bool containingInstanceValue = false,
        ResourceIdentityDocument? updatedResourceIdentities = null)
    {
        Dispatcher.UIThread.VerifyAccess();
        _document.CreateSnapshot();
        EnsurePathEditable(containingInstanceValue);
        if (command is not ReplaceGraphSnapshotCommand) LostOuterWires = [];
        ExecuteStep(new InlineGraphEditCommand(command, () =>
        {
            var before = _document._rootSnapshot;
            try
            {
                ExecuteAtOnce(command);
                var after = _document._rootSnapshot;
                if (command is not ReplaceGraphSnapshotCommand)
                {
                    var current = CreateCurrentSnapshot() with
                    {
                        AutoDestroyWhenIdle = GetCurrentGraph().AutoDestroyWhenIdle
                    };
                    after = DropLostPins(ReplaceGraph(after, _graphPath, 0, current));
                    HiddenGraphCheck.Require(this, before, after, _graphPath);
                    // Root-only document state (a root edit replaces the whole snapshot).
                    after = after with { ResourceIdentities = before.ResourceIdentities, TargetEngines = before.TargetEngines,
                        SortGroups = before.SortGroups, LodLevels = before.LodLevels, FixedStepRate = before.FixedStepRate,
                        FixedStepMaxSteps = before.FixedStepMaxSteps, Seed = before.Seed, GameTags = before.GameTags, CurveLut = before.CurveLut, PreviewRange = before.PreviewRange,
                        PreviewMotion = before.PreviewMotion };
                }
                if (_graphPath.Count > 0 && IsBesideItsText(GraphAt(before, _graphPath), GraphAt(after, _graphPath)))
                    throw new InvalidOperationException(LocalizationService.Shared.Get("Code.OnlyByText"));
                after = Converter.Language.ExpressionNodes.DropInvalidMarks(after);
                if (command is not ReplaceGraphSnapshotCommand &&
                    GraphAt(after, _graphPath) is { } normalizedLevel)
                {
                    SyncExpressionMarks(normalizedLevel);
                }
                updatedResourceIdentities ??= _document.TakePendingResourceIdentities();
                if (updatedResourceIdentities is not null)
                {
                    after = after with { ResourceIdentities = updatedResourceIdentities };
                }
                ValidateSnapshot(after);
                _document.AcceptInlineDocument(after, this);
            }
            catch
            {
                if (command is not ReplaceGraphSnapshotCommand || !ReferenceEquals(_document._rootSnapshot, before))
                {
                    _document.RestoreState(before);
                }
                throw;
            }
        }));
        if (LostOuterWires.Count > 0)
            SetConnectionStatus("Messages.OuterWiresRemoved", string.Join(", ", LostOuterWires.Select(wire => $"{wire.SourceName} → {wire.TargetName} · {wire.TargetPortId}")));
    }

    private bool _holdsTypeDiagnostics;
    private bool _typeDiagnosticsDue;

    // A formula takes away and puts in some ten nodes and wires: the graph is looked through once after the last of them, not after each.
    private void ExecuteAtOnce(IUndoableCommand command)
    {
        if (command is not CompositeUndoableCommand || _holdsTypeDiagnostics)
        {
            command.Execute();
            return;
        }
        (_holdsTypeDiagnostics, _typeDiagnosticsDue) = (true, false);
        try { command.Execute(); }
        finally { _holdsTypeDiagnostics = false; }
        if (_typeDiagnosticsDue) RefreshTypeDiagnostics();
    }

    public GraphWorkspaceViewModel OpenInlineGraph(GraphNodeViewModel node)
    {
        Dispatcher.UIThread.VerifyAccess();
        if (!Nodes.Contains(node) || node.ChildGraph is null || _graphPath.Count >= MaxGraphDepth)
        {
            throw new InvalidOperationException(LocalizationService.Shared.Get("Inline.MissingGraph"));
        }

        var snapshot = _document.CreateSnapshot();
        var path = _graphPath.Append(node.Id).ToArray();
        var key = string.Join("/", path);
        if (_document._inlineWorkspaces.TryGetValue(key, out var weak) && weak.TryGetTarget(out var existing))
        {
            existing.ReceiveInlineDocument(snapshot);
            return existing;
        }
        var workspace = new GraphWorkspaceViewModel(_history, GroupAssets, NodeDefinitions, _document, path)
        {
            _inlineRootDepth = path.Length
        };
        workspace.ReceiveInlineDocument(snapshot);
        _document._inlineWorkspaces[key] = new(workspace);
        return workspace;
    }

    /// <summary>The workspace of the graph at <paramref name="path"/> (owner ids from the document root): the document when it
    /// shows that graph, else an inline workspace of it.</summary>
    public GraphWorkspaceViewModel WorkspaceAtPath(IReadOnlyList<Guid> path)
    {
        Dispatcher.UIThread.VerifyAccess();
        if (_document._graphPath.SequenceEqual(path)) return _document;
        var snapshot = _document.CreateSnapshot();
        var key = string.Join("/", path);
        if (_document._inlineWorkspaces.TryGetValue(key, out var weak) && weak.TryGetTarget(out var existing))
        {
            existing.ReceiveInlineDocument(snapshot);
            return existing;
        }
        var workspace = new GraphWorkspaceViewModel(_history, GroupAssets, NodeDefinitions, _document, path)
        {
            _inlineRootDepth = path.Count
        };
        workspace.ReceiveInlineDocument(snapshot);
        _document._inlineWorkspaces[key] = new(workspace);
        return workspace;
    }

    public bool MaximizeInlineGraph(GraphNodeViewModel node)
    {
        Dispatcher.UIThread.VerifyAccess();
        if (!Nodes.Contains(node))
        {
            return false;
        }
        if (node.IsGpuParticle)
        {
            OpenGpuEditor(node);
            return true;
        }
        if (node.IsProcedural)
        {
            OpenProceduralEditor(node);
            return true;
        }
        return node.ChildGraph is not null && MaximizeChildGraph(node);
    }

    // Opens the node's own graph in the document's graph area.
    private bool MaximizeChildGraph(GraphNodeViewModel node)
    {
        var path = _graphPath.ToArray();
        _document._restoringNavigation = true;
        try
        {
            // From the level both paths share, not from the root: the container of a layer graph is no node of the root's canvas.
            var shared = path.Zip(_document._graphPath).TakeWhile(step => step.First == step.Second).Count();
            _document.NavigateToGraph(shared);
            foreach (var id in path.Skip(shared).Append(node.Id))
            {
                var target = _document.Nodes.FirstOrDefault(candidate => candidate.Id == id);
                if (target is null || !_document.EnterGraphCore(target, inspectLocked: true))
                {
                    return false;
                }
            }
        }
        finally
        {
            _document._restoringNavigation = false;
            _document.RecordGraphNavigation();
        }
        _document.ActivateEditingWorkspace();
        return true;
    }

    private void AcceptInlineDocument(GraphSnapshot snapshot, GraphWorkspaceViewModel source)
    {
        _rootSnapshot = snapshot;
        if (!ReferenceEquals(source, this))
        {
            ReceiveInlineDocument(snapshot);
        }

        SynchronizeInlineWorkspaces(snapshot, source);
    }

    private void SynchronizeInlineWorkspaces(GraphSnapshot snapshot, GraphWorkspaceViewModel? source = null)
    {
        foreach (var (key, weak) in _inlineWorkspaces.ToArray())
        {
            if (!weak.TryGetTarget(out var workspace)) { _inlineWorkspaces.Remove(key); continue; }
            if (ReferenceEquals(workspace, source))
            {
                workspace._rootSnapshot = snapshot;
                workspace.RefreshContainingSpawnable();
            }
            else
            {
                workspace.ReceiveInlineDocument(snapshot);
            }
        }
    }

    private void ReceiveInlineDocument(GraphSnapshot snapshot)
    {
        var previous = _inlinePathExists ? CreateCurrentSnapshot() : new GraphSnapshot([], []);
        _rootSnapshot = snapshot;
        var graph = snapshot;
        _inlinePathExists = true;
        foreach (var id in _graphPath)
        {
            if (graph.Nodes.FirstOrDefault(node => node.Id == id)?.ChildGraph is not { } child)
            {
                _inlinePathExists = false;
                break;
            }
            graph = child;
        }
        OnPropertyChanged(nameof(IsReadOnly));
        if (!_inlinePathExists)
        {
            OnPropertyChanged(nameof(IsCpuParticleOverview));
            OnPropertyChanged(nameof(IsCodeGraph));
            OnPropertyChanged(nameof(IsCanvasShown));
            // Detached controls must never write their old graph back, or remain the inspector/MCP target.
            _containingSpawnable = null;
            OnPropertyChanged(nameof(ContainingSpawnable));
            SelectNode(null);
            OnPropertyChanged(nameof(InspectorNode));
            CancelConnection();
            if (ReferenceEquals(_document.ActiveEditingWorkspace, this))
            {
                _document.ActivateEditingWorkspace();
            }

            return;
        }
        if (!GraphSnapshot.ContentEquals(previous, graph))
        {
            // Descendant edits must not recreate ancestor controls (and destroy pointer capture/viewports).
            var descendantOnly = previous.Nodes.Count == graph.Nodes.Count &&
                previous.Nodes.Zip(graph.Nodes).All(pair => pair.First with { ChildGraph = null } ==
                    pair.Second with { ChildGraph = null }) &&
                graph.Connections.SequenceEqual(previous.Connections.Where(edge => graph.Connections.Contains(edge)));
            if (descendantOnly)
            {
                foreach (var specification in graph.Nodes)
                {
                    GetNode(specification.Id).SetChildGraphValue(specification.ChildGraph);
                }

                var valid = graph.Connections.ToHashSet();
                foreach (var edge in Connections.Where(edge => !valid.Contains(new GraphConnectionSnapshot(
                    edge.Source.Id, edge.Target.Id, edge.TargetPortId, edge.SourcePortId))).ToArray())
                {
                    RemoveConnection(edge);
                }

                RefreshTypeDiagnostics();
            }
            else
            {
                _document._hierarchyCache.Clear();
                RestoreCurrentGraph(graph);
            }
        }
        RefreshBreadcrumbs();
    }

    private void RefreshInlineReadOnlyState()
    {
        OnPropertyChanged(nameof(IsReadOnly));
        foreach (var weak in _inlineWorkspaces.Values.ToArray())
        {
            if (weak.TryGetTarget(out var workspace))
            {
                workspace.OnPropertyChanged(nameof(IsReadOnly));
            }
        }
    }

    public void SetInlinePresentation(GraphNodeViewModel node, bool expanded, double width, double height)
    {
        Dispatcher.UIThread.VerifyAccess();
        if (!Nodes.Contains(node) || !node.HasInlineWorkspace)
        {
            throw new InvalidOperationException(LocalizationService.Shared.Get("Inline.MissingGraph"));
        }

        if (!double.IsFinite(width) || !double.IsFinite(height))
        {
            throw new ArgumentException("Invalid inline size.");
        }

        width = Math.Clamp(width, 420, 2400);
        height = Math.Clamp(height, 260, 1600);
        if (node.IsInlineExpanded == expanded && node.InlineWidth == width && node.InlineHeight == height)
        {
            return;
        }

        var values = node.Parameters?.Where(value => value.Id is not
            (GraphNodeViewModel.InlineExpandedId or GraphNodeViewModel.InlineWidthId or GraphNodeViewModel.InlineHeightId))
            .ToList() ?? [];
        values.Add(new(GraphNodeViewModel.InlineExpandedId, "bool", JsonSerializer.SerializeToElement(expanded)));
        values.Add(new(GraphNodeViewModel.InlineWidthId, "float", JsonSerializer.SerializeToElement(width)));
        values.Add(new(GraphNodeViewModel.InlineHeightId, "float", JsonSerializer.SerializeToElement(height)));
        ExecuteEdit(new SetNodeParametersCommand(node, node.Parameters, values.AsReadOnly(),
            LocalizationService.Shared.Get("Inline.History.Presentation")));
    }
}
