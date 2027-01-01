using System.Collections.ObjectModel;
using System.Collections.Specialized;
using System.Text.Json;
using Avalonia;
using CommunityToolkit.Mvvm.ComponentModel;
using CommunityToolkit.Mvvm.Input;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Appearance;
using LiberaFx.Models.Graph;
using LiberaFx.Models.Resources;
using LiberaFx.Services.Assets;
using LiberaFx.Converter.Cpu;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.Preview;
using LiberaFx.Services.Project;
using LiberaFx.Services.Settings;

namespace LiberaFx.ViewModels.Graph;

public sealed partial class GraphWorkspaceViewModel : ObservableObject, IDisposable
{
    public event EventHandler<Guid>? GpuEditorRequested;
    public event EventHandler<Guid>? TopologyEditorRequested;
    public event EventHandler<Guid>? GpuProgramChanged;

    // Transient preview intent only: never a graph edit or an undoable command.
    public event EventHandler<Guid>? PreviewSignalRequested;
    public event EventHandler? PreviewRefreshRequested;
    internal event Action<LiveParameter?>? PreviewLiveParameter;

    private PreviewVisibilityState? _previewVisibility;
    public PreviewVisibilityState? PreviewVisibility
    {
        get => _previewVisibility ?? (_document != this ? _document.PreviewVisibility : null);
        set => _previewVisibility = value;
    }

    public void RequestPreviewRefresh() => _document.PreviewRefreshRequested?.Invoke(this, EventArgs.Empty);

    /// <summary>A value that is dragged and not set yet, for a connected preview; null when the drag is over.</summary>
    internal void ShowLiveParameter(GraphNodeViewModel node, NodeParameterSnapshot? value) =>
        _document.PreviewLiveParameter?.Invoke(value is null ? null : new LiveParameter(_graphPath.ToArray(), node.Id, value));

    public bool CanSendPreviewSignal(GraphNodeViewModel node) =>
        Nodes.Contains(node) && SignalTimeline.Supports(node.BaseDefinition.Kind) &&
        node.BaseDefinition.Kind.Value != "SpawnInputSignal" && !InsideSpawnable();

    internal void RequestPreviewSignal(GraphNodeViewModel node)
    {
        if (!CanSendPreviewSignal(node))
        {
            SetConnectionStatus("Editor.SignalSend.InstanceTargetRequired");
            return;
        }
        if (_document.PreviewSignalRequested is not { } requested)
        {
            SetConnectionStatus("Editor.SignalSend.CompiledClientRequired");
            return;
        }
        requested.Invoke(this, node.Id);
    }

    private Dictionary<Guid, string> _publishedGpuStates = [];
    public void OpenGpuEditor(GraphNodeViewModel node)
    {
        if (!Nodes.Contains(node) || !node.IsGpuParticle)
        {
            return;
        }

        if (_document.GpuEditorRequested is { } requested)
        {
            requested.Invoke(this, node.Id);
        }
        else
        {
            SetConnectionStatus("Inline.ExternalEditorUnavailable");
        }
    }

    public void OpenTopologyEditor(GraphNodeViewModel node)
    {
        if (!Nodes.Contains(node) || !ParticleTopology.IsContainer(node.Definition.Kind))
        {
            return;
        }

        if (_document.TopologyEditorRequested is { } requested)
        {
            requested.Invoke(this, node.Id);
        }
        else
        {
            SetConnectionStatus("Inline.ExternalEditorUnavailable");
        }
    }
    internal void NotifyGpuProgramChanged(Guid nodeId) => _document.GpuProgramChanged?.Invoke(this, nodeId);
    private const int MaxGraphDepth = 12;
    private readonly UndoRedoManager _history;
    public GroupAssetCatalog? GroupAssets { get; }
    public NodeDefinitionCatalog? NodeDefinitions { get; }
    public IReadOnlyList<GraphNodeDefinition> AvailableNodeDefinitions =>
        NodeDefinitions?.AvailableDefinitions ?? GraphNodeDefinition.AuthoringCore;
    private int _nextNodeIndex;
    private bool _restoringGraph;
    private GraphNodeViewModel? _selectedNode;
    private readonly List<GraphNodeViewModel> _selectedNodes = [];
    private GraphNodeViewModel? _pendingOutputNode;
    private string? _pendingOutputPortId;
    // A wire dragged from an input (the reverse of _pendingOutputNode): it ends at an output.
    private GraphNodeViewModel? _pendingInputNode;
    private string? _pendingInputPortId;
    private Point? _connectionPreviewPoint;
    private string _connectionStatus = string.Empty;
    private string? _connectionStatusKey;
    private object?[] _connectionStatusArgs = [];
    public sealed record GraphCameraState(double Zoom, double RelativeOffsetX, double RelativeOffsetY);
    private sealed record CachedHierarchyState(GraphNodeViewModel[] Nodes, GraphConnectionViewModel[] Connections,
        ObservableCollection<GraphNodeViewModel> Comments, ObservableCollection<GraphNodeViewModel> Others)
    {
        /// <summary>What its nodes have to do when the level opens again.</summary>
        public HashSet<Action<GraphNodeViewModel>> Missed { get; } = [];
    }
    private readonly Dictionary<string, CachedHierarchyState> _hierarchyCache = new(StringComparer.Ordinal);
    private GraphSnapshot _rootSnapshot = new([], []);
    private readonly List<Guid> _graphPath = [];
    private string? _documentName;
    public string DocumentName => _documentName ?? LocalizationService.Shared.Get("Messages.Untitled");
    internal void SetDocumentName(string name)
    {
        if (_documentName == name) return; // each save says it again
        _documentName = name;
        RefreshBreadcrumbs();
    }
    internal Dictionary<string, GraphCameraState> CameraStates { get; } = new(StringComparer.Ordinal);
    public string CurrentHierarchyKey => string.Join("/", _graphPath);
    public event EventHandler<string>? HierarchyChanging;
    public event EventHandler<string>? HierarchyChanged;
    public event EventHandler? FrameSelectionRequested;
    private GraphNodeViewModel? _containingSpawnable;

    public GraphItemCollection<GraphNodeViewModel> Nodes { get; } = [];
    /// <summary>The nodes of the level that is open, for the cards. Each level has collections of its own, so that a view can
    /// keep the cards of a level while another one is open (#364).</summary>
    public ObservableCollection<GraphNodeViewModel> CommentNodes { get; private set; } = [];
    public ObservableCollection<GraphNodeViewModel> ForegroundNodes { get; private set; } = [];
    public ObservableCollection<GraphBreadcrumb> Breadcrumbs { get; } = [new(LocalizationService.Shared.Get("Messages.Untitled"), 0, EditorIcon.Document)];

    public GraphItemCollection<GraphConnectionViewModel> Connections { get; } = [];

    public ObservableCollection<GraphConnectionViewModel> SelectedConnections { get; } = [];
    public ObservableCollection<GraphConnectionViewModel> IncidentConnections { get; } = [];
    public bool HasAnySelection => _selectedNodes.Count > 0 || SelectedConnections.Count > 0;
    public ObservableCollection<GraphProblemViewModel> TypeProblems { get; } = [];
    public bool HasTypeProblems => TypeProblems.Count > 0;
    public bool IsGraphEmpty => ForegroundNodes.Count == 0 && CommentNodes.Count == 0;

    public IReadOnlyList<GraphNodeViewModel> SelectedNodes => _selectedNodes;

    public int SelectionCount => _selectedNodes.Count;

    public UndoRedoManager History => _history;

    public GraphNodeViewModel? SelectedNode
    {
        get => _selectedNode;
        private set
        {
            if (value is not null) _selectedTopologyOwner = null;
            if (!SetProperty(ref _selectedNode, value))
            {
                return;
            }

            OnPropertyChanged(nameof(HasSelection));
            OnPropertyChanged(nameof(HasNoSelection));
            OnPropertyChanged(nameof(SelectedNodeName));
            OnPropertyChanged(nameof(SelectedNodeType));
            OnPropertyChanged(nameof(InspectorNode));
            RefreshSelectedConnections();
            DeleteSelectedNodeCommand.NotifyCanExecuteChanged();
        }
    }

    public bool HasSelection => SelectedNode is not null;

    public bool HasNoSelection => SelectedNode is null;

    private GraphNodeViewModel? _selectedTopologyOwner;
    private GraphNodeViewModel? _selectedContainerOwner;
    public GraphNodeViewModel? ContainingSpawnable => _containingSpawnable;
    public bool IsTopologyCardSelected => SelectedNode is null && _selectedTopologyOwner is not null;
    public GraphNodeViewModel? InspectorNode => IsCodeGraph ? ContainingSpawnable : SelectedNode ?? _selectedTopologyOwner ?? _selectedContainerOwner ?? ContainingSpawnable;

    public void SelectTopology(GraphNodeViewModel? owner)
    {
        SelectedNode = null;
        _selectedContainerOwner = null;
        if (ReferenceEquals(_selectedTopologyOwner, owner))
        {
            OnPropertyChanged(nameof(IsTopologyCardSelected));
            OnPropertyChanged(nameof(InspectorNode));
            return;
        }
        _selectedTopologyOwner = owner;
        OnPropertyChanged(nameof(IsTopologyCardSelected));
        OnPropertyChanged(nameof(InspectorNode));
    }

    public void SelectContainer(GraphNodeViewModel? owner)
    {
        SelectedNode = null;
        _selectedTopologyOwner = null;
        if (ReferenceEquals(_selectedContainerOwner, owner))
        {
            OnPropertyChanged(nameof(IsTopologyCardSelected));
            OnPropertyChanged(nameof(InspectorNode));
            return;
        }
        _selectedContainerOwner = owner;
        OnPropertyChanged(nameof(IsTopologyCardSelected));
        OnPropertyChanged(nameof(InspectorNode));
    }

    internal bool IsCurrentInspectorTarget(GraphNodeViewModel node) =>
        ReferenceEquals(InspectorNode, node) &&
        (Nodes.Contains(node) || ReferenceEquals(ContainingSpawnable, node));

    public bool IsRootGraph => _graphPath.Count == 0;
    public bool IsDirectSpawnableGraph => _graphPath.Count == 1 &&
        _rootSnapshot.Nodes.Any(node => node.Id == _graphPath[0] && node.Kind == GraphNodeKind.SpawnableGroup);
    public bool IsSpawnableOnlyGraph
    {
        get
        {
            if (_graphPath.Count == 0) return false;
            var graph = _rootSnapshot;
            foreach (var id in _graphPath)
            {
                var node = graph.Nodes.FirstOrDefault(item => item.Id == id);
                if (node?.Kind != GraphNodeKind.SpawnableGroup || node.ChildGraph is not { } child)
                    return false;
                graph = child;
            }
            return true;
        }
    }
    public bool IsRibbonAuthoringScope => IsRootGraph || IsSpawnableOnlyGraph;
    public IReadOnlyList<Guid> CurrentGraphPath => _graphPath.ToArray();

    /// <summary>#369: neither the switch nor a Life Time at the root ends the effect.</summary>
    public bool StaysUntilStopped => !AutoDestroyWhenIdle && _rootSnapshot.Nodes.All(node => node.Kind.Value != "LifeTime");

    public bool AutoDestroyWhenIdle
    {
        get => _rootSnapshot.AutoDestroyWhenIdle;
        set
        {
            var before = CreateSnapshot();
            if (before.AutoDestroyWhenIdle == value)
            {
                return;
            }

            ExecuteEdit(new ReplaceGraphSnapshotCommand(this, before,
                before with { AutoDestroyWhenIdle = value },
                LocalizationService.Shared.Get("Messages.History.AutoDestroyWhenIdle")) { Canvas = [] });
        }
    }

    public double WarmupTime
    {
        get => _rootSnapshot.WarmupTime;
        set => SetRootWarmup(value, WarmupFps);
    }

    public int WarmupFps
    {
        get => _rootSnapshot.WarmupFps;
        set => SetRootWarmup(WarmupTime, value);
    }

    public void SetRootWarmup(double warmupTime, int warmupFps)
    {
        WarmupSettings.RequireSteps(warmupTime, warmupFps, FixedStepRate);
        var before = CreateSnapshot();
        if (before.WarmupTime.Equals(warmupTime) && before.WarmupFps == warmupFps) return;
        ExecuteEdit(new ReplaceGraphSnapshotCommand(this, before,
            before with { WarmupTime = warmupTime, WarmupFps = warmupFps },
            HostTexts.Get("History.EffectWarmup", "Update Effect Warmup")) { Canvas = [] });
        OnPropertyChanged(nameof(WarmupTime));
        OnPropertyChanged(nameof(WarmupFps));
    }

    /// <summary>#147: fixed-step simulation of the effect (0 = off, else 30/60/120 Hz).</summary>
    public int FixedStepRate
    {
        get => _rootSnapshot.FixedStepRate;
        set => SetRootFixedStep(value, FixedStepMaxSteps);
    }

    public int FixedStepMaxSteps
    {
        get => _rootSnapshot.FixedStepMaxSteps;
        set => SetRootFixedStep(FixedStepRate, value);
    }

    public void SetRootFixedStep(int rate, int maxSteps)
    {
        FixedStepSettings.Validate(rate, maxSteps);
        var before = CreateSnapshot();
        if (before.FixedStepRate == rate && before.FixedStepMaxSteps == maxSteps) return;
        ExecuteEdit(new ReplaceGraphSnapshotCommand(this, before,
            before with { FixedStepRate = rate, FixedStepMaxSteps = maxSteps },
            LocalizationService.Shared.Get("Messages.History.FixedStep")) { Canvas = [] });
        OnPropertyChanged(nameof(FixedStepRate));
        OnPropertyChanged(nameof(FixedStepMaxSteps));
    }

    /// <summary>#416: the effect's Use Seed (root only).</summary>
    public SeedSetting Seed => _rootSnapshot.Seed ?? SeedSetting.Default;

    public void SetRootSeed(SeedSetting seed)
    {
        var before = CreateSnapshot();
        var saved = SeedSetting.Saved(seed);
        if (before.Seed == saved) return;
        ExecuteEdit(new ReplaceGraphSnapshotCommand(this, before, before with { Seed = saved },
            LocalizationService.Shared.Get("Messages.History.Seed")) { Canvas = [] });
        OnPropertyChanged(nameof(Seed));
    }

    /// <summary>#289: the effect's game tags (root only; free text, the team's rules, never the effect tags).</summary>
    public IReadOnlyList<string>? GameTags => _rootSnapshot.GameTags;

    /// <summary>#289: sets the effect's game tags (normalized; one undo step). Throws when they cannot be compiled.</summary>
    public void SetRootGameTags(IEnumerable<string>? tags)
    {
        var normalized = Models.Graph.GameTags.Normalize(tags);
        if (Models.Graph.GameTags.Error(normalized) is { } error) throw new ArgumentException(error, nameof(tags));
        var before = CreateSnapshot();
        if ((before.GameTags ?? []).SequenceEqual(normalized ?? [], StringComparer.Ordinal)) return;
        ExecuteEdit(new ReplaceGraphSnapshotCommand(this, before, before with { GameTags = normalized },
            LocalizationService.Shared.Get("Messages.History.GameTags")) { Canvas = [] });
        OnPropertyChanged(nameof(GameTags));
    }

    /// <summary>#270: the effect's F-Curve table defaults (root only, Advanced).</summary>
    public CurveLutSettings CurveLut
    {
        get => _rootSnapshot.CurveLut ?? CurveLutSettings.Default;
        set => SetRootCurveLut(value);
    }

    public void SetRootCurveLut(CurveLutSettings settings)
    {
        settings.Validate();
        var before = CreateSnapshot();
        if ((before.CurveLut ?? CurveLutSettings.Default) == settings) return;
        ExecuteEdit(new ReplaceGraphSnapshotCommand(this, before,
            before with { CurveLut = settings == CurveLutSettings.Default ? null : settings },
            LocalizationService.Shared.Get("Messages.History.CurveLut")) { Canvas = [] });
        OnPropertyChanged(nameof(CurveLut));
    }

    /// <summary>#178: the preview time range the user set (seconds); null = Auto, play until the effect ends.</summary>
    public PreviewTimeRange? PreviewRange
    {
        get => _rootSnapshot.PreviewRange;
        set => SetRootPreviewRange(value);
    }

    public void SetRootPreviewRange(PreviewTimeRange? range)
    {
        PreviewTimeRange.Validate(range);
        var before = CreateSnapshot();
        if (before.PreviewRange == range) return;
        ExecuteEdit(new ReplaceGraphSnapshotCommand(this, before, before with { PreviewRange = range },
            LocalizationService.Shared.Get("Messages.History.PreviewRange")) { Canvas = [] });
        OnPropertyChanged(nameof(PreviewRange));
    }

    /// <summary>#179: how the preview moves the effect's owner; null = Stationary.</summary>
    public PreviewMotion? PreviewMotion => _rootSnapshot.PreviewMotion;

    public void SetRootPreviewMotion(PreviewMotion? motion)
    {
        motion = PreviewMotion.Normalize(motion);
        PreviewMotion.Validate(motion);
        var before = CreateSnapshot();
        if (before.PreviewMotion == motion) return;
        ExecuteEdit(new ReplaceGraphSnapshotCommand(this, before, before with { PreviewMotion = motion },
            LocalizationService.Shared.Get("Messages.History.PreviewMotion")) { Canvas = [] });
        OnPropertyChanged(nameof(PreviewMotion));
    }

    /// <summary>#127: the Render View the effect root draws into (null or "Game" = Game).</summary>
    public string RenderView => RenderViews.Effective(_rootSnapshot.RenderView);

    public void SetRootRenderView(string? name)
    {
        var normalized = RenderViews.Normalize(name);
        var before = CreateSnapshot();
        if (before.RenderView == normalized) return;
        ExecuteEdit(new ReplaceGraphSnapshotCommand(this, before, before with { RenderView = normalized }, HostTexts.Get("History.RenderView", "Update Render View")) { Canvas = [] });
        OnPropertyChanged(nameof(RenderView));
    }

    /// <summary>#127: the Render View a Spawnable Group's scope draws into.</summary>
    public void SetSpawnableRenderView(GraphNodeViewModel spawnableNode, string? name)
    {
        RenderViews.Normalize(name);
        if (IsReadOnly || spawnableNode.IsLocked || spawnableNode.Definition.Kind != GraphNodeKind.SpawnableGroup)
            return;
        SetScopeRenderView(spawnableNode.Id, name);
    }

    /// <summary>#127: sets the Render View of the effect root (scopeId null) or of a Spawnable Group at any depth.</summary>
    public void SetScopeRenderView(Guid? scopeId, string? name)
    {
        var normalized = RenderViews.Normalize(name);
        if (IsReadOnly) throw new InvalidOperationException("The document is read-only.");
        if (scopeId is null) { SetRootRenderView(name); return; }
        var before = CreateSnapshot();
        if (FindScope(before, scopeId.Value) is null)
            throw new ArgumentException("scopeId is not a Spawnable Group of this effect.");
        var updatedScope = ReplaceNodeChild(before, scopeId.Value,
            child => child.RenderView == normalized ? null : child with { RenderView = normalized });
        if (updatedScope is null) return;
        ExecuteEdit(new ReplaceGraphSnapshotCommand(this, before, updatedScope, HostTexts.Get("History.SpawnableRenderView", "Update Spawnable Render View")) { Canvas = [] });
    }

    /// <summary>#127: every package scope (effect root first, then Spawnable Groups depth-first) and its Render View.</summary>
    public IReadOnlyList<(Guid? ScopeId, string Name, string RenderView)> RenderViewScopes()
    {
        var root = CreateSnapshot();
        var scopes = new List<(Guid?, string, string)> { (null, "Effect", RenderViews.Effective(root.RenderView)) };
        void Visit(GraphSnapshot graph)
        {
            foreach (var node in graph.Nodes)
            {
                if (node.ChildGraph is not { } child) continue;
                if (node.Kind == GraphNodeKind.SpawnableGroup) scopes.Add((node.Id, node.Name, RenderViews.Effective(child.RenderView)));
                Visit(child);
            }
        }
        Visit(root);
        return scopes;
    }

    private static GraphNodeSnapshot? FindScope(GraphSnapshot graph, Guid id)
    {
        foreach (var node in graph.Nodes)
        {
            if (node.ChildGraph is not { } child) continue;
            if (node.Id == id && node.Kind == GraphNodeKind.SpawnableGroup) return node;
            if (FindScope(child, id) is { } found) return found;
        }
        return null;
    }

    private static GraphSnapshot? ReplaceNodeChild(GraphSnapshot graph, Guid targetId, Func<GraphSnapshot, GraphSnapshot?> update)
    {
        var changed = false;
        var nodes = graph.Nodes.Select(node =>
        {
            if (node.Id == targetId && node.ChildGraph is { } child)
            {
                if (update(child) is not { } updated) return node;
                changed = true;
                return node with { ChildGraph = updated };
            }
            if (node.ChildGraph is { } nested && ReplaceNodeChild(nested, targetId, update) is { } updatedNested)
            {
                changed = true;
                return node with { ChildGraph = updatedNested };
            }
            return node;
        }).ToArray();
        return changed ? graph with { Nodes = nodes } : null;
    }

    public void SetSpawnableWarmup(GraphNodeViewModel spawnableNode, double warmupTime, int warmupFps)
    {
        WarmupSettings.Validate(warmupTime, warmupFps);
        if (IsReadOnly || spawnableNode.IsLocked || spawnableNode.Definition.Kind != GraphNodeKind.SpawnableGroup)
            return;
        var before = CreateSnapshot();
        var updatedScope = ReplaceNodeChildWarmup(before, spawnableNode.Id, warmupTime, warmupFps);
        if (updatedScope is null) return;
        ExecuteEdit(new ReplaceGraphSnapshotCommand(this, before, updatedScope, HostTexts.Get("History.SpawnableWarmup", "Update Spawnable Warmup")) { Canvas = [] });
    }

    private static GraphSnapshot? ReplaceNodeChildWarmup(GraphSnapshot graph, Guid targetId, double warmupTime, int warmupFps)
    {
        var changed = false;
        var nodes = graph.Nodes.Select(node =>
        {
            if (node.Id == targetId && node.ChildGraph is { } child)
            {
                if (child.WarmupTime.Equals(warmupTime) && child.WarmupFps == warmupFps) return node;
                changed = true;
                return node with { ChildGraph = child with { WarmupTime = warmupTime, WarmupFps = warmupFps } };
            }
            if (node.ChildGraph is { } nested && ReplaceNodeChildWarmup(nested, targetId, warmupTime, warmupFps) is { } updatedNested)
            {
                changed = true;
                return node with { ChildGraph = updatedNested };
            }
            return node;
        }).ToArray();
        return changed ? graph with { Nodes = nodes } : null;
    }

    public string SelectedNodeName
    {
        get => SelectedNode?.Name ?? string.Empty;
        set
        {
            if (SelectedNode is not null)
            {
                SelectedNode.Name = value;
            }
        }
    }

    public string SelectedNodeType => SelectedNode is { } node
        ? LocalizationService.Shared.GetNodeLabel(node.Definition.DisplayNameKey, node.Definition.Name) : string.Empty;

    public string ConnectionStatus
    {
        get => _connectionStatus;
        private set
        {
            _connectionStatusKey = null;
            _connectionStatusArgs = [];
            SetProperty(ref _connectionStatus, value);
        }
    }

    internal bool IsRefreshingLocalizedText { get; private set; }

    internal void SetConnectionStatus(string key, params object?[] args)
    {
        ConnectionStatus = LocalizationService.Shared.Get(key, args);
        _connectionStatusKey = key;
        _connectionStatusArgs = args;
    }

    private void RefreshLocalizedText()
    {
        RefreshBreadcrumbs();
        OnPropertyChanged(nameof(SelectedNodeType));
        if (TypeProblems.Count > 0) RefreshTypeDiagnostics();
        RefreshOnEveryLevel(static node => node.RefreshLocalizedText());

        foreach (var connection in Connections.Union(_hierarchyCache.Values.SelectMany(level => level.Connections)))
        {
            connection.RefreshLocalizedText();
        }

        if (_connectionStatusKey is not { } key)
        {
            return;
        }

        IsRefreshingLocalizedText = true;
        try
        {
            SetProperty(ref _connectionStatus, LocalizationService.Shared.Get(key, _connectionStatusArgs), nameof(ConnectionStatus));
        }
        finally
        {
            IsRefreshingLocalizedText = false;
        }
    }

    public GraphNodeViewModel? PendingOutputNode => _pendingOutputNode;
    public string? PendingOutputPortId => _pendingOutputPortId;
    public GraphNodeViewModel? PendingInputNode => _pendingInputNode;
    public string? PendingInputPortId => _pendingInputPortId;

    public Point? ConnectionPreviewPoint
    {
        get => _connectionPreviewPoint;
        private set => SetProperty(ref _connectionPreviewPoint, value);
    }

    public IRelayCommand DeleteSelectedNodeCommand { get; }

    public GraphWorkspaceViewModel(UndoRedoManager history, GroupAssetCatalog? groupAssets = null,
        NodeDefinitionCatalog? nodeDefinitions = null)
        : this(history, groupAssets, nodeDefinitions, null, [])
    {
    }

    private GraphWorkspaceViewModel(UndoRedoManager history, GroupAssetCatalog? groupAssets,
        NodeDefinitionCatalog? nodeDefinitions, GraphWorkspaceViewModel? document, IReadOnlyList<Guid> path)
    {
        _history = history;
        _document = document ?? this;
        _graphPath.AddRange(path);
        TypeProblems.CollectionChanged += (_, _) => OnPropertyChanged(nameof(HasTypeProblems));
        if (document is not null)
        {
            _rootSnapshot = document._rootSnapshot;
        }

        ObserveFormulas();
        if (document is null)
        {
            _history.StateChanged += (_, _) =>
        {
            PublishGpuChanges();
            OnPropertyChanged(nameof(CanNavigateBack));
            OnPropertyChanged(nameof(CanNavigateForward));
            RefreshContainingSpawnable();
            RefreshInlineReadOnlyState();
            FollowCardDisplay();
            QueuePictureProblems();
            if (_drawnBoxes.Count > 0 || TextCapacityNeedsRefresh()) RefreshTypeDiagnostics(); // the box or Text may be edited in another graph
        };
        }

        GroupAssets = groupAssets;
        if (document is null && groupAssets is not null)
        {
            var weakDocument = new WeakReference<GraphWorkspaceViewModel>(this);
            EventHandler? changed = null;
            changed = (_, _) =>
            {
                if (weakDocument.TryGetTarget(out var graph))
                {
                    if (Avalonia.Threading.Dispatcher.UIThread.CheckAccess())
                    {
                        graph.RefreshInlineReadOnlyState();
                    }
                    else
                    {
                        Avalonia.Threading.Dispatcher.UIThread.Post(graph.RefreshInlineReadOnlyState);
                    }
                }
                else
                {
                    groupAssets.Changed -= changed;
                }
            };
            groupAssets.Changed += changed;
        }
        NodeDefinitions = nodeDefinitions;
        if (nodeDefinitions is not null)
        {
            var weakGraph = new WeakReference<GraphWorkspaceViewModel>(this);
            EventHandler? changed = null;
            changed = (_, _) =>
            {
                if (weakGraph.TryGetTarget(out var graph))
                {
                    graph.RefreshTypeDiagnostics();
                }
                else
                {
                    nodeDefinitions.Changed -= changed;
                }
            };
            nodeDefinitions.Changed += changed;
        }
        Nodes.CollectionChanged += OnNodesChanged;
        DeleteSelectedNodeCommand = new RelayCommand(DeleteSelectedNode, () => HasAnySelection);
        Connections.CollectionChanged += (_, e) =>
        {
            if (_restoringGraph) return;
            if (e.Action == NotifyCollectionChangedAction.Reset)
                RefreshAdvancedConnections();
            else
            {
                var changed = (e.OldItems?.Cast<GraphConnectionViewModel>() ?? [])
                    .Concat(e.NewItems?.Cast<GraphConnectionViewModel>() ?? []).ToArray();
                foreach (var node in changed.SelectMany(connection => new[] { connection.Source, connection.Target })
                             .Distinct().Where(node => Nodes.Contains(node) && (node.HasAdvanced || node.HasGrowingInputs)))
                    node.RefreshAdvancedPresentation();
            }
            RefreshSelectedConnections();
            RefreshTypeDiagnostics();
            RefreshSignalOrder();
            RefreshExpressionInputWires();
        };
        if (document is null)
        {
            // #184: the history keeps Effect nodes as their interface only (their content is the file's).
            _history.Configure(() => Services.Assets.EffectNodeAssets.StripCopies(CreateSnapshot()), snapshot => RestoreState(snapshot, fromHistory: true),
                action => Avalonia.Threading.Dispatcher.UIThread.Post(action));
        }

        MessageLocalization.Observe(this, static graph => graph.RefreshLocalizedText());
    }

    private void RefreshAdvancedConnections()
    {
        foreach (var node in Nodes.Where(node => node.HasAdvanced || node.HasGrowingInputs))
            node.RefreshAdvancedPresentation();
    }

    private void RefreshSignalOrder()
    {
        foreach (var group in Connections.GroupBy(connection => (connection.Source.Id, connection.SourcePortId)))
        {
            var connections = group.ToArray();
            var fanout = connections.Length > 1 &&
                connections[0].Source.Definition.GetOutputPortCategory(connections[0].SourcePortId) == GraphPortCategory.Signal &&
                !(connections[0].Source.Definition.Kind == GraphNodeKind.SpawnableGroup &&
                    connections[0].SourcePortId == "destroy");
            for (var index = 0; index < connections.Length; index++)
            {
                connections[index].SetSignalOrder(fanout ? index + 1 : 0, fanout ? connections.Length : 0);
            }
        }
    }

    internal void RefreshTypeDiagnostics()
    {
        if (_holdsTypeDiagnostics)
        {
            _typeDiagnosticsDue = true;
            return;
        }
        var snapshot = CreateCurrentSnapshot();
        var effective = GraphPolymorphism.Resolve(snapshot);
        foreach (var node in Nodes)
        {
            node.ApplyResolvedDefinition(effective[node.Id]);
            node.RefreshVariableSummary();
        }

        var byId = Nodes.ToDictionary(node => node.Id);
        var problems = new List<GraphProblemViewModel>();
        foreach (var diagnostic in GraphTypeDiagnostics.Analyze(snapshot, AvailableNodeDefinitions,
                     includeChildren: false, resolvedDefinitions: effective, place: CurrentPlace))
        {
            if (!byId.TryGetValue(diagnostic.NodeId, out var target) ||
                !byId.TryGetValue(diagnostic.SourceNodeId, out var source))
            {
                continue;
            }

            var text = LocalizationService.Shared.Get("Messages.GraphTypeMismatch",
                target.Name, target.Id, diagnostic.InputPortId ?? "input",
                source.Name, source.Id, GraphNodeDefinition.DisplayPortType(diagnostic.SourceType),
                GraphNodeDefinition.DisplayPortType(diagnostic.ExpectedType)) +
                " " + GraphConversionPresentation.Describe(diagnostic.Conversion);
            problems.Add(new GraphProblemViewModel(target, text));
        }
        // #121: nodes that are not usable here (pasted or loaded), and owners whose graphs hold such nodes.
        FindNotOnGpu(); // before the places: what this says is not said twice
        foreach (var (nodeId, message) in AvailabilityProblems(snapshot))
        {
            if (byId.TryGetValue(nodeId, out var target)) problems.Add(new GraphProblemViewModel(target, message));
        }
        // #562: what does not run in a Particle card on the GPU. What the effect plays without is a warning: the node is grey, without a red frame.
        var warnings = new HashSet<GraphProblemViewModel>();
        foreach (var node in Nodes)
            if (NotOnGpuAt(node.Id) is { } state)
                foreach (var item in state.Own.Concat(state.Inside))
                {
                    var problem = new GraphProblemViewModel(node, item.Message, () => NavigateToNode(item.Path.Take(item.Path.Count - 1).ToArray(), item.Path[^1]));
                    problems.Add(problem);
                    if (!item.Fails) warnings.Add(problem);
                }
        // #285: CPU renderers that read the camera but cannot be evaluated per camera on the GPU (a compile error too).
        foreach (var (nodeId, message) in CameraProblems(snapshot))
        {
            if (byId.TryGetValue(nodeId, out var target)) problems.Add(new GraphProblemViewModel(target, message));
        }
        // #302: a project's own renderer that cannot be converted: its name, its outputs or its ports are not right.
        foreach (var (nodeId, message) in ProjectRendererProblems(snapshot))
        {
            if (byId.TryGetValue(nodeId, out var target)) problems.Add(new GraphProblemViewModel(target, message));
        }
        // #369: "End automatically when idle" can end the effect before the game's Signal comes, or never.
        if (_graphPath.Count == 0)
            foreach (var (nodeId, key) in IdleEndHints.Of(snapshot with { AutoDestroyWhenIdle = AutoDestroyWhenIdle }))
                if (byId.TryGetValue(nodeId, out var target)) problems.Add(new GraphProblemViewModel(target, LocalizationService.Shared.Get(key, target.Name)));
        // #419: what the warm-up of the effect, or one typed on a group, does not do.
        foreach (var (nodeId, key) in WarmupHints.Of(snapshot, WarmupTime))
            if (byId.TryGetValue(nodeId, out var target)) problems.Add(new GraphProblemViewModel(target, LocalizationService.Shared.Get(key, target.Name)));
        // #514: Effect Age in the effect of an Effect node goes on counting from the start of this effect.
        foreach (var nodeId in EffectAgeHints.Of(snapshot, _graphPath.Count == 0))
            if (byId.TryGetValue(nodeId, out var target)) problems.Add(new GraphProblemViewModel(target, LocalizationService.Shared.Get(EffectAgeHints.TextKey, target.Name)));
        // #396: a connected Emitter Matrix that no stage reads leaves the particles at the effect's origin.
        foreach (var (nodeId, system) in EmitterMatrixHints.Of(snapshot, _document.CreateSnapshot))
            if (byId.TryGetValue(nodeId, out var target)) problems.Add(new GraphProblemViewModel(target, LocalizationService.Shared.Get(EmitterMatrixHints.TextKey, system.Name)));
        problems.AddRange(CurveUniformProblems(snapshot, byId));
        problems.AddRange(TextCapacityProblems(snapshot, byId));
        // #455: a fluid that names a Field it cannot see in Pushed by (a compile error too).
        foreach (var (nodeId, fluid, field) in UnknownFluidPushes(snapshot))
            if (byId.TryGetValue(nodeId, out var target)) problems.Add(new GraphProblemViewModel(target, LocalizationService.Shared.Get("Fluid.PushedBy.Unknown", fluid, field)));
        // A Primitive Field with Linger that is too large to leave wind behind.
        foreach (var (nodeId, field, size) in FieldLingerHints.Of(snapshot))
            if (byId.TryGetValue(nodeId, out var target))
                problems.Add(new GraphProblemViewModel(target, LocalizationService.Shared.Get(FieldLingerHints.TextKey, field.Name, size[0], size[1], size[2])));
        // #490: a Normal slot that changes nothing.
        if (NormalSlot.Unread(snapshot) is { } unread && byId.TryGetValue(unread, out var slot))
            problems.Add(new GraphProblemViewModel(slot, LocalizationService.Shared.Get(NormalSlot.UnreadKey)));
        foreach (var (nodeId, material) in NormalSlot.WithoutUv(snapshot))
            if (byId.TryGetValue(nodeId, out var target)) problems.Add(new GraphProblemViewModel(target, LocalizationService.Shared.Get(NormalSlot.NoUvKey, target.Name, material)));
        // #184: Effect nodes whose file could not be found (only their pins are known; the effect cannot be built).
        foreach (var node in snapshot.Nodes)
        {
            if (EffectNodeSchema.Read(node) is { IsExpanded: false } link && byId.TryGetValue(node.Id, out var effect))
                problems.Add(new GraphProblemViewModel(effect, LocalizationService.Shared.Get("Effect.MissingProblem", node.Name, link.Path)));
        }
        // #117: nodes that use a missing asset, and owners whose graphs hold such nodes.
        foreach (var (nodeId, message) in MissingAssetProblems(snapshot))
        {
            if (byId.TryGetValue(nodeId, out var target)) problems.Add(new GraphProblemViewModel(target, message));
        }
        foreach (var (nodeId, message) in UnwiredTextureProblems())
            problems.Add(new GraphProblemViewModel(byId[nodeId], message));
        // #203: project dependency checks on the reading nodes (or their owners on this level).
        foreach (var (nodeId, message) in DependencyProblems(byId.Keys.ToHashSet()).Distinct())
            problems.Add(new GraphProblemViewModel(byId[nodeId], message));
        // #357: pictures that are too large for a material. They are checked in the background, which calls this again.
        problems.AddRange(PictureProblems(byId));
        // #413: GPU renderers that the preview saw drawing outside their Bounds.
        problems.AddRange(DrawnBoxProblems(snapshot, byId));
        QueuePictureProblems();

        var byTarget = problems.ToLookup(problem => problem.Node);
        foreach (var node in Nodes.Where(n => GpuParticleEditorService.IsGpu(n.Definition.Kind)))
        {
            foreach (var diagnostic in GpuParticleEditorService.Diagnostics(GpuParticleEditorService.ReadState(node), node.ChildGraph))
            {
                problems.Add(new GraphProblemViewModel(node,
                    $"GPU {node.Id} / {diagnostic.KernelId} / {diagnostic.NodeId} / {diagnostic.PinId}: " +
                    $"{diagnostic.Code}: {MissingOperatorTexts.Message(diagnostic)}" + LimitRegistry.CiteDiagnostic(diagnostic.Code) +
                    (diagnostic.Span is { } span ? $" [text {span.Start}:{span.Length}]" : "")));
            }
        }

        byTarget = problems.ToLookup(problem => problem.Node);
        var gameCode = GameCodeNotes(snapshot, CurrentPlace).ToArray();
        var runsGameCode = gameCode.Where(item => item.Itself).Select(item => item.NodeId).ToHashSet();
        var notes = CardNotes(snapshot).Concat(InterpolateNotes(snapshot)).Concat(gameCode.Select(item => (item.NodeId, item.Note))).GroupBy(item => item.NodeId, item => item.Note)
            .ToDictionary(item => item.Key, item => string.Join(Environment.NewLine, item));
        foreach (var node in Nodes)
        {
            node.CardNote = notes.GetValueOrDefault(node.Id, string.Empty);
            node.RunsGameCode = runsGameCode.Contains(node.Id);
            node.SetDiagnostics(string.Join(Environment.NewLine,
                byTarget[node].Where(problem => !warnings.Contains(problem)).Select(problem => problem.Message)));
        }

        TypeProblems.Clear();
        foreach (var problem in problems)
        {
            TypeProblems.Add(problem);
        }
        RefreshNotDrawn(snapshot);
        ScheduleQualityFade();
    }

    /// <summary>Whether a level with these nodes can be opened again as it is, so that its cards are worth keeping.</summary>
    internal bool KeepsCards(ObservableCollection<GraphNodeViewModel> nodes) =>
        _hierarchyCache.Values.Any(level => ReferenceEquals(level.Comments, nodes) || ReferenceEquals(level.Others, nodes));

    /// <summary>For what changes for the whole project, and not by an edit of the effect: a level that opens again is not made anew.
    /// The nodes of a level that is away have no connections, so their turn is when it opens. Give a static function: it runs once.</summary>
    private void RefreshOnEveryLevel(Action<GraphNodeViewModel> refresh)
    {
        foreach (var node in Nodes) refresh(node);
        foreach (var level in _hierarchyCache.Values) level.Missed.Add(refresh);
    }

    private HashSet<GraphNodeViewModel>? _openNodes;
    /// <summary>Whether the node is in the level that is open; the others are kept for when their level opens again.</summary>
    internal bool IsOpen(GraphNodeViewModel node) => (_openNodes ??= [.. Nodes]).Contains(node);

    private readonly HashSet<GraphNodeViewModel> _observedWorkspaceNodes = [];

    private void OnNodesChanged(object? sender, NotifyCollectionChangedEventArgs e)
    {
        _openNodes = null;
        if (e.Action is NotifyCollectionChangedAction.Reset or NotifyCollectionChangedAction.Move)
        {
            foreach (var existing in _observedWorkspaceNodes)
                existing.PropertyChanged -= OnWorkspaceNodePropertyChanged;
            _observedWorkspaceNodes.Clear();
            foreach (var node in Nodes)
            {
                if (_observedWorkspaceNodes.Add(node))
                    node.PropertyChanged += OnWorkspaceNodePropertyChanged;
            }
            var comments = Nodes.Where(node => node.IsComment).ToArray();
            var others = Nodes.Where(node => !node.IsComment && !node.IsExpressionNode).ToArray();
            if (_hierarchyCache.TryGetValue(CurrentHierarchyKey, out var kept) && kept.Comments.SequenceEqual(comments) && kept.Others.SequenceEqual(others))
                (CommentNodes, ForegroundNodes) = (kept.Comments, kept.Others);
            else
            {
                _hierarchyCache.Remove(CurrentHierarchyKey);
                (CommentNodes, ForegroundNodes) = ([.. comments], [.. others]);
            }
            OnPropertyChanged(nameof(CommentNodes));
            OnPropertyChanged(nameof(ForegroundNodes));
            OnPropertyChanged(nameof(IsGraphEmpty));
            if (!_restoringGraph) RefreshExpressionInputWires();
            return;
        }
        if (e.OldItems is not null)
        {
            foreach (GraphNodeViewModel node in e.OldItems)
            {
                if (_observedWorkspaceNodes.Remove(node))
                    node.PropertyChanged -= OnWorkspaceNodePropertyChanged;
                if (node.IsComment) CommentNodes.Remove(node);
                else if (!node.IsExpressionNode) ForegroundNodes.Remove(node);
            }
        }

        if (e.NewItems is not null)
        {
            foreach (GraphNodeViewModel node in e.NewItems)
            {
                if (_observedWorkspaceNodes.Add(node))
                    node.PropertyChanged += OnWorkspaceNodePropertyChanged;
                if (!node.IsComment && node.IsExpressionNode) continue;
                var target = node.IsComment ? CommentNodes : ForegroundNodes;
                var index = Nodes.TakeWhile(item => item != node).Count(item =>
                    node.IsComment ? item.IsComment : !item.IsComment && !item.IsExpressionNode);
                target.Insert(index, node);
            }
        }
        OnPropertyChanged(nameof(IsGraphEmpty));
        if (!_restoringGraph) RefreshExpressionInputWires();
    }

    private void OnWorkspaceNodePropertyChanged(object? sender, System.ComponentModel.PropertyChangedEventArgs e)
    {
        if (sender is not GraphNodeViewModel node) return;
        if (e.PropertyName == nameof(GraphNodeViewModel.IsExpressionNode))
        {
            if (!node.IsComment && Nodes.Contains(node))
            {
                if (node.IsExpressionNode)
                {
                    ForegroundNodes.Remove(node);
                    if (_selectedNodes.Contains(node))
                        SetSelection(_selectedNodes.Where(selected => selected != node).ToArray(), SelectedConnections.ToArray());
                }
                else if (!ForegroundNodes.Contains(node))
                {
                    var index = Nodes.TakeWhile(item => item != node).Count(item => !item.IsComment && !item.IsExpressionNode);
                    ForegroundNodes.Insert(index, node);
                }
                OnPropertyChanged(nameof(IsGraphEmpty));
            }
            if (!_restoringGraph) RefreshExpressionInputWires();
        }
        else if (e.PropertyName == nameof(GraphNodeViewModel.ExpressionOwner) && !_restoringGraph)
        {
            RefreshExpressionInputWires();
        }
    }

    internal void AddNode(GraphNodeViewModel node, int index)
    {
        Nodes.Insert(Math.Clamp(index, 0, Nodes.Count), node);
        if (!node.IsExpressionNode) SelectNode(node); // the card with the formula stays selected, and its row stays where it is
        RefreshTypeDiagnostics();
    }

    internal int RemoveNode(GraphNodeViewModel node)
    {
        var index = Nodes.IndexOf(node);
        if (index >= 0)
        {
            Nodes.RemoveAt(index);
        }

        if (_selectedNodes.Contains(node))
        {
            SetSelection(_selectedNodes.Where(selected => selected != node).ToArray());
        }

        if (_pendingOutputNode == node || _pendingInputNode == node)
        {
            CancelConnection();
            SetConnectionStatus("Messages.PendingConnectionDeleted");
        }

        RefreshTypeDiagnostics();
        return index;
    }

    internal int AddConnection(GraphConnectionViewModel connection, int index)
    {
        var insertIndex = Math.Clamp(index, 0, Connections.Count);
        Connections.Insert(insertIndex, connection);
        return insertIndex;
    }

    internal int RemoveConnection(GraphConnectionViewModel connection)
    {
        var index = Connections.IndexOf(connection);
        if (index >= 0)
        {
            Connections.RemoveAt(index);
        }

        return index;
    }

    public void Dispose()
    {
        if (ReferenceEquals(_document, this))
        {
            _history.Dispose();
        }
    }
}

public sealed record GraphBreadcrumb(string Name, int Depth, EditorIcon Icon = EditorIcon.Group,
    bool IsSpecialized = false, bool IsKernel = false, bool IsOverview = false, bool IsLayer = false, Guid? GpuNode = null,
    bool IsLocalField = false, bool IsDrawOrder = false)
{
    public bool HasSeparator => !IsOverview;
}
