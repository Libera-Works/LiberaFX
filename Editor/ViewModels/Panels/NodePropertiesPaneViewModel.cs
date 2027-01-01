using System.Collections.ObjectModel;
using System.Collections.Specialized;
using System.ComponentModel;
using System.Globalization;
using System.Windows.Input;
using CommunityToolkit.Mvvm.ComponentModel;
using CommunityToolkit.Mvvm.Input;
using Dock.Model.Mvvm.Controls;
using LiberaFx.Models.Appearance;
using LiberaFx.Models.Graph;
using LiberaFx.Converter.Cpu;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Extensions;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.Preview;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;

namespace LiberaFx.ViewModels.Panels;

public sealed partial class NodePropertiesPaneViewModel : Tool, IDisposable
{
    private readonly ActiveGraphProvider _activeGraph;
    private readonly EditorPlayback? _playback;
    private readonly AssetBrowserCoordinator? _assetBrowser;
    private readonly ExecutionDebugPaneViewModel? _debugger;
    private GraphWorkspaceViewModel _graph;
    private GraphNodeViewModel? _node;
    private GraphNodeViewModel? _pinnedNode;
    private long _selectionGeneration;
    private readonly List<string> _unavailableExposedItems = [];

    public GraphWorkspaceViewModel Graph => _graph;
    public object? ActiveGpuInspector => _activeGraph.ActiveGpuInspector;
    // #247 the heading of the supplied Inspector when its screen names one (else "GPU properties").
    public string? ActiveInspectorTitle => _activeGraph.ActiveInspectorTitle;
    // A Procedural Model, Texture or Material has its own name in the heading already.
    public bool HasGpuInspectorDefaultTitle => HasGpuInspector && ActiveInspectorTitle is null &&
        !(_node is { } node && ProceduralResourceSchema.IsMetadata(node.BaseDefinition.Kind));
    public bool HasGpuInspectorOwnTitle => HasGpuInspector && ActiveInspectorTitle is not null;
    // The open GPU workspace owns the Inspector only while no other graph node is selected.
    public bool HasGpuInspector => _activeGraph.ActiveGpuInspector is not null &&
        (_node is null || _node.Id == _activeGraph.ActiveGpuContainerId);
    public GraphNodeViewModel? InspectorNode => _node;
    public bool ShowInspectorNodeParameters => _node is { IsCode: false } && !_graph.IsTopologyCardSelected;
    public bool HasInspectorTarget => _node is not null;
    public bool HasUnsupportedParticleTopology => !ParticleAuthoringCapabilities.TrailChainAvailable && _node is not null &&
        ParticleTopology.IsContainer(_node.Definition.Kind) &&
        ParticleTopology.Read(_node.Parameters) is { Kind: ParticleTopologySettingsKind.Draft };
    public bool CanRemoveUnsupportedParticleTopology => HasUnsupportedParticleTopology &&
        _node is not null && _graph.Nodes.Contains(_node) && !_graph.IsReadOnly &&
        !_node.IsLocked && !_node.IsParameterLocked(ParticleTopology.ParameterId);
    public string RemoveUnsupportedParticleTopologyHint => LocalizationService.Shared.Get(
        CanRemoveUnsupportedParticleTopology ? "Particle.TopologyRemoveHelp" : "Particle.TopologyRemoveUnavailable");
    public IRelayCommand RemoveUnsupportedParticleTopologyCommand { get; }
    public bool ShowRootEffectSettings => _graph.IsRootGraph && !HasInspectorTarget;
    // Root overview, empty space clicked: the effect's tags (how it meets World Fields).
    public bool ShowEffectTags => _graph.Document.IsRootOverview && !HasInspectorTarget;
    public bool CanEditEffectTags => ShowEffectTags && !_graph.IsReadOnly;
    public IReadOnlyList<string> EffectTags => _graph.Document.EffectTags;
    public bool HasNoEffectTags => EffectTags.Count == 0;
    public bool ShowEmptyHint => !HasInspectorTarget && !ShowEffectTags;
    public bool CanEditRootWarmup => ShowRootEffectSettings && !_graph.IsReadOnly;
    public string RootWarmupTime
    {
        get => NumberText.Show(_graph.WarmupTime, 3, CultureInfo.InvariantCulture);
        set
        {
            if (!CanEditRootWarmup) return;
            if (!NumberText.Read(value, _graph.WarmupTime, 3, CultureInfo.InvariantCulture, out var parsed))
            {
                _graph.ReportStatus(LocalizationService.Shared.Get("Warmup.TimeInvalid"));
                OnPropertyChanged(nameof(RootWarmupTime));
                return;
            }
            try { _graph.SetRootWarmup(parsed, _graph.WarmupFps); }
            catch (InvalidDataException ex) { _graph.ReportStatus(ex.Message); }
            OnPropertyChanged(nameof(RootWarmupTime));
            OnPropertyChanged(nameof(RootWarmupSummary));
        }
    }
    public string RootWarmupFps
    {
        get => _graph.WarmupFps.ToString(CultureInfo.InvariantCulture);
        set
        {
            if (!CanEditRootWarmup) return;
            if (!int.TryParse(value, NumberStyles.Integer, CultureInfo.InvariantCulture, out var parsed))
            {
                _graph.ReportStatus(LocalizationService.Shared.Get("Warmup.FpsInvalid"));
                OnPropertyChanged(nameof(RootWarmupFps));
                return;
            }
            try { _graph.SetRootWarmup(_graph.WarmupTime, parsed); }
            catch (InvalidDataException ex) { _graph.ReportStatus(ex.Message); }
            OnPropertyChanged(nameof(RootWarmupFps));
            OnPropertyChanged(nameof(RootWarmupSummary));
        }
    }
    public string RootWarmupSummary => WarmupSettings.FormatSummary(_graph.WarmupTime, _graph.WarmupFps, _graph.FixedStepRate);

    // #97 target engines (docs/design/engine-resources.md): every resource slot holds one asset per target engine.
    // One check box per known engine (Editor/Assets/Engines plus the data root's Engines folder).
    public IReadOnlyList<TargetEngineOption> TargetEngineOptions => _targetEngineOptions ??=
        EngineTargets.Definitions.Select(engine => new TargetEngineOption(this, engine)).ToArray();
    private IReadOnlyList<TargetEngineOption>? _targetEngineOptions;
    internal bool IsTargetEngine(string engine) => _graph.TargetEngines.Contains(engine);
    internal void SetTargetEngine(string engine, bool value)
    {
        if (CanEditRootWarmup && !_graph.SetTargetEngine(engine, value) && !value && IsTargetEngine(engine))
            _graph.ReportStatus(LocalizationService.Shared.Get("Resources.TargetEngineRequired"));
        foreach (var option in TargetEngineOptions) option.Refresh();
    }
    public IRelayCommand<string> SetRootWarmupFpsCommand { get; }

    public bool ShowSpawnableWarmupSettings => _node is not null && _node.Definition.Kind == GraphNodeKind.SpawnableGroup;
    public bool CanEditSpawnableWarmup => ShowSpawnableWarmupSettings && !_graph.IsReadOnly && !_node!.IsLocked;
    // #419: a group has no warm-up of its own; one that a file still has is shown until it is 0.
    public bool HasSpawnableWarmup => ShowSpawnableWarmupSettings && !_node!.IsEffectNode && _node.ChildGraph?.WarmupTime > 0;
    public string SpawnableWarmupTime
    {
        get => NumberText.Show(_node?.ChildGraph?.WarmupTime ?? 0, 3, CultureInfo.InvariantCulture);
        set
        {
            if (!CanEditSpawnableWarmup || _node is not { } node) return;
            if (!NumberText.Read(value, node.ChildGraph?.WarmupTime ?? 0, 3, CultureInfo.InvariantCulture, out var parsed))
            {
                _graph.ReportStatus(LocalizationService.Shared.Get("Warmup.TimeInvalid"));
                OnPropertyChanged(nameof(SpawnableWarmupTime));
                return;
            }
            try { _graph.SetSpawnableWarmup(node, parsed, node.ChildGraph?.WarmupFps ?? WarmupSettings.DefaultFps); }
            catch (InvalidDataException ex) { _graph.ReportStatus(ex.Message); }
            OnPropertyChanged(nameof(SpawnableWarmupTime));
            OnPropertyChanged(nameof(HasSpawnableWarmup));
        }
    }
    public bool IsPinned => _pinnedNode is not null;
    public bool CanTogglePin => IsPinned || (_node is not null && _graph.Nodes.Contains(_node));
    public EditorIcon InspectorPinIcon => IsPinned ? EditorIcon.Lock : EditorIcon.Unlock;
    public string InspectorPinHint => LocalizationService.Shared.Get(IsPinned ? "Panels.InspectorUnlock" : "Panels.InspectorLock");
    public bool IsNodeLocked => _node?.IsLocked == true;
    public bool CanToggleNodeLock => _node is not null && _graph.Nodes.Contains(_node) &&
        !_graph.IsReadOnly && !IsInspectingContainingSpawnable;
    public EditorIcon NodeLockIcon => IsNodeLocked ? EditorIcon.Lock : EditorIcon.Unlock;
    public string NodeLockHint => LocalizationService.Shared.Get(
        IsNodeLocked ? "Panels.UnlockNodeParameters" : "Panels.LockNodeParameters");
    public IRelayCommand ToggleNodeLockCommand { get; }
    /// <summary>#612: the text of the card is open, and the Inspector has the same as when the card is selected.</summary>
    public bool IsInspectingOpenCode => _node is { IsCode: true } && ReferenceEquals(_node, _graph.ContainingSpawnable);
    public bool IsInspectingContainingSpawnable =>
        _node is { IsCode: false } && ReferenceEquals(_node, _graph.ContainingSpawnable) && _graph.SelectedNode is null;
    public bool ShowSelectedConnections => !IsPinned && !IsInspectingContainingSpawnable && !IsInspectingOpenCode && _graph.IncidentConnections.Count > 0;
    public string InspectorTitle => LocalizationService.Shared.Get(
        IsInspectingContainingSpawnable ? "Panels.ContainingSpawnable" : "Editor.SelectedNode");
    public string InspectorNodeName
    {
        get => _node?.Name ?? string.Empty;
        set
        {
            if (_node is null || IsInspectingContainingSpawnable) return;
            if (IsInspectingOpenCode) _graph.RunAuthoringAction(() => _graph.RenameCodeCard(_graph.CodePath(_node)!, value));
            else _node.Name = value;
        }
    }
    public string InspectorNodeType => _node is { IsCode: true } ? LocalizationService.Shared.Get("Code.Name") : _node is { } node
        ? LocalizationService.Shared.GetNodeLabel(node.Definition.DisplayNameKey, node.Definition.Name) : string.Empty;
    public bool CanManageGroup => IsGroup && _node?.IsEffectNode != true && !IsInspectingContainingSpawnable && !IsInspectingOpenCode && !IsPinned;
    public bool IsStandardGroup => CurrentAsset?.Origin == GroupAssetOrigin.Standard;
    public bool IsProjectLinkedGroup => IsLinkedGroup && !IsStandardGroup;
    public bool CanCloneGroup => CanManageGroup && IsStandardGroup && _graph.GroupAssets?.HasLibraryDirectory == true;
    public bool CanConfigureGroupItems => HasExposedItems && !IsInspectingContainingSpawnable && !IsPinned;
    public ObservableCollection<NodeParameterEditorViewModel> Parameters { get; } = [];
    /// <summary>The same list while the same parameters are shown: another one makes the Inspector build its editors again, and they lose the keyboard and what is selected in them.</summary>
    public IReadOnlyList<NodeParameterEditorViewModel> VisibleParameters
    {
        get
        {
            NodeParameterEditorViewModel[] now = [.. Parameters.Where(parameter => parameter.IsInUse && (!parameter.IsAdvanced || _node?.IsAdvancedExpanded == true || parameter.HasConnection))];
            return _visibleParameters.SequenceEqual(now) ? _visibleParameters : _visibleParameters = now;
        }
    }
    private NodeParameterEditorViewModel[] _visibleParameters = [];
    public string GroupExposedDiagnostics => string.Join(Environment.NewLine,
        _unavailableExposedItems.Select(name => LocalizationService.Shared.Get("Panels.GroupExposedUnavailable", name)));
    public IRelayCommand SaveGroupCommand { get; }
    public IRelayCommand ToggleGroupLockCommand { get; }
    public IRelayCommand CloneGroupCommand { get; }
    public IRelayCommand UnlinkGroupCommand { get; }
    public IRelayCommand PublishCurvesCommand { get; }
    public bool CanPublishCurves => !IsPinned && _graph.CanPublishGroupCurves();
    // #110 Bake (Simulation Field).
    public IAsyncRelayCommand BakeFieldCommand { get; }
    public IRelayCommand ClearFieldBakeCommand { get; }
    public bool CanBakeField => _graph.CanBakeField(_node);
    public IAsyncRelayCommand BakeFlowMapCommand { get; }
    public bool CanBakeFlowMap => _graph.CanBakeFlowMap(_node);
    public string FieldBakeStatus => _node is { } node ? _graph.FieldBakeStatus(node) : string.Empty;
    public bool HasFieldBake => FieldBakeStatus.Length != 0;
    public bool CanEditGroupCurves => HasExposedCurves && !IsPinned;
    public bool CanEditColorCurves => CanEditGroupCurves &&
        _node?.ChildGraph?.ExposedItems?.Any(item => item.Editor == "colorCurve") == true;
    public bool CanEditVectorCurves => CanEditGroupCurves && !CanEditColorCurves;
    public bool HasExposedCurves => _node?.ChildGraph?.ExposedItems?.Any(item =>
        GroupExposedItems.CurveChannels(item.Editor).Length != 0) == true;
    public bool HasExposedItems => _node?.ChildGraph?.ExposedItems is { Count: > 0 };
    public bool IsGroup => _node?.IsGraphGroup == true;
    public bool IsLinkedGroup => _node?.GroupAsset is not null;
    private GroupAsset? CurrentAsset => _node?.GroupAsset is { } reference
        ? _graph.GroupAssets?.Assets.FirstOrDefault(asset => asset.Id == reference.Id) : null;
    public bool IsGroupLocked => CurrentAsset?.Locked == true;
    public EditorIcon GroupLockIcon => IsGroupLocked ? EditorIcon.Lock : EditorIcon.Unlock;
    public string GroupLockHint => LocalizationService.Shared.Get(IsGroupLocked ? "Editor.UnlockGroup" : "Editor.LockGroup");
    public string GroupRevision => _node?.GroupAsset is { } reference
        ? LocalizationService.Shared.Get("Editor.GroupRevision", reference.Revision) : string.Empty;
    public string GroupStatus => LocalizationService.Shared.Get(
        IsStandardGroup ? "Modules.StandardReadOnly" :
        _graph.GroupAssets?.HasLibraryDirectory != true ? "Editor.GroupNoLibrary" :
        !IsLinkedGroup ? "Editor.GroupUnlinked" :
        CurrentAsset is null ? "Editor.GroupMissing" :
        IsGroupLocked ? "Editor.GroupLocked" : "Editor.GroupUnlocked");
    public string StandardGroupDetails
    {
        get
        {
            if (_node?.GroupAsset is not { } reference ||
                _graph.GroupAssets?.Metadata(reference.Id) is not { } metadata) return string.Empty;
            var localization = LocalizationService.Shared;
            return localization.Get("Modules.Details",
                localization.GetOrDefault(metadata.DescriptionKey, string.Empty),
                localization.GetOrDefault(metadata.PhaseKey, metadata.PhaseKey),
                localization.GetOrDefault(metadata.InputsKey, metadata.InputsKey),
                localization.GetOrDefault(metadata.OutputsKey, metadata.OutputsKey),
                localization.GetOrDefault(metadata.UnitsKey, metadata.UnitsKey),
                localization.GetOrDefault(metadata.StateKey, metadata.StateKey),
                localization.GetOrDefault(metadata.BackendKey, metadata.BackendKey));
        }
    }
    public string PluginStatus
    {
        get
        {
            var status = InspectorPluginService.Shared.Status;
            if (Environment.GetEnvironmentVariable("LIBERAFX_INSPECTOR_PLUGINS") != "1") return status;
            var legacy = InspectorEditors.Warnings;
            return legacy.Count == 0 ? status : string.Join(Environment.NewLine, new[] { status }.Concat(legacy));
        }
    }

    public NodePropertiesPaneViewModel(ActiveGraphProvider activeGraph, EditorPlayback? playback = null,
        AssetBrowserCoordinator? assetBrowser = null, ExecutionDebugPaneViewModel? debugger = null)
    {
        _activeGraph = activeGraph;
        _playback = playback;
        _assetBrowser = assetBrowser;
        _debugger = debugger;
        _graph = activeGraph.Graph;
        Parameters.CollectionChanged += (_, _) => OnPropertyChanged(nameof(VisibleParameters));
        MessageLocalization.Observe(this, static pane =>
        {
            pane.RefreshRootTexts();
            pane.OnPropertyChanged(nameof(RootWarmupSummary));
        });
        SaveGroupCommand = new RelayCommand(() => RunGroupAction(_graph.SaveSelectedGroupAsset),
            () => CanManageGroup && _graph.GroupAssets?.HasLibraryDirectory == true &&
                  (!IsLinkedGroup || CurrentAsset is { Locked: false, Origin: GroupAssetOrigin.Project }));
        ToggleGroupLockCommand = new RelayCommand(() => RunGroupAction(_graph.ToggleSelectedGroupAssetLock),
            () => CanManageGroup && IsLinkedGroup &&
                  CurrentAsset is { Origin: GroupAssetOrigin.Project });
        CloneGroupCommand = new RelayCommand(() => RunGroupAction(() => _graph.CloneSelectedStandardGroupToProject()),
            () => CanCloneGroup);
        UnlinkGroupCommand = new RelayCommand(() => RunGroupAction(_graph.UnlinkSelectedGroupAsset),
            () => CanManageGroup && IsLinkedGroup);
        BakeFieldCommand = new AsyncRelayCommand(async () =>
        {
            try { if (_node is { } node) await _graph.BakeFieldAsync(node); }
            catch (Exception ex) when (ex is IOException or InvalidDataException or InvalidOperationException or
                                       DllNotFoundException or EntryPointNotFoundException)
            {
                _graph.ReportStatus(ex.Message);
            }
            RefreshGroupState();
        }, () => CanBakeField);
        BakeFlowMapCommand = new AsyncRelayCommand(async () =>
        {
            try
            {
                if (_node is { } node)
                    _graph.ReportStatus(LocalizationService.Shared.Get("Editor.Bake.FlowMapWritten", await _graph.BakeFlowMapAsync(node)));
            }
            catch (Exception ex) when (ex is IOException or InvalidDataException or InvalidOperationException or
                                       UnauthorizedAccessException or DllNotFoundException or EntryPointNotFoundException)
            {
                _graph.ReportStatus(ex.Message);
            }
            RefreshGroupState();
        }, () => CanBakeFlowMap);
        ClearFieldBakeCommand = new RelayCommand(() => RunGroupAction(() => { if (_node is { } node) _graph.ClearFieldBake(node); }),
            () => CanBakeField && HasFieldBake);
        PublishCurvesCommand = new RelayCommand(() => RunGroupAction(() => _graph.PublishGroupCurves()),
            () => CanPublishCurves);
        RemoveUnsupportedParticleTopologyCommand = new RelayCommand(() =>
        {
            if (CanRemoveUnsupportedParticleTopology && _node is { } node)
                _graph.SetParticleTopology(node, ParticleTopology.Encode(null));
        }, () => CanRemoveUnsupportedParticleTopology);
        ToggleNodeLockCommand = new RelayCommand(() =>
        {
            if (_node is not null && CanToggleNodeLock)
                _graph.SetNodeLocked(_node, !IsNodeLocked);
        }, () => CanToggleNodeLock);
        SetRootWarmupFpsCommand = new RelayCommand<string>(fps =>
        {
            if (fps is not null) RootWarmupFps = fps;
        });
        _activeGraph.PropertyChanged += OnActiveGraphChanged;
        InspectorPluginService.Shared.DefaultsChanged += OnInspectorDefaultsChanged;
        InspectorPluginService.Shared.PropertyChanged += OnInspectorPluginServiceChanged;
        _graph.PropertyChanged += OnGraphChanged;
        _graph.PointFileReadingChanged += RaisePointFileChanged;
        _graph.Nodes.CollectionChanged += OnNodesChanged;
        _graph.GraphRestored += OnGraphRestored;
        _graph.Connections.CollectionChanged += OnConnectionsChanged;
        if (_graph.GroupAssets is { } catalog) catalog.Changed += OnGroupAssetsChanged;
        if (_debugger is not null) _debugger.PropertyChanged += OnDebuggerChanged;
        RefreshNode();
    }

    public bool HasLiveDebugValues =>
        _debugger is { IsDebuggingPaused: true, CurrentFrame: { } frame } &&
        InspectorNode is { } node && frame.Node == node.Id;
    public string LiveDebugNodeHeader => _debugger?.CurrentNode ?? string.Empty;
    public string LiveDebugSignalSource => _debugger?.CurrentSignalSource ?? string.Empty;
    public IReadOnlyList<string> LiveDebugInputs => HasLiveDebugValues ? _debugger!.Inputs : [];
    public IReadOnlyList<string> LiveDebugAuthoredParameters => HasLiveDebugValues ? _debugger!.AuthoredParameters : [];
    public IRelayCommand? DebugPauseCommand => _debugger?.PauseCommand;
    public IRelayCommand? DebugStepCommand => _debugger?.StepCommand;
    public IRelayCommand? DebugResumeCommand => _debugger?.ResumeCommand;

    private void OnDebuggerChanged(object? sender, PropertyChangedEventArgs e)
    {
        if (e.PropertyName is nameof(ExecutionDebugPaneViewModel.Status) or
            nameof(ExecutionDebugPaneViewModel.CurrentNode) or
            nameof(ExecutionDebugPaneViewModel.Inputs) or
            nameof(ExecutionDebugPaneViewModel.AuthoredParameters))
        {
            OnPropertyChanged(nameof(HasLiveDebugValues));
            OnPropertyChanged(nameof(LiveDebugNodeHeader));
            OnPropertyChanged(nameof(LiveDebugSignalSource));
            OnPropertyChanged(nameof(LiveDebugInputs));
            OnPropertyChanged(nameof(LiveDebugAuthoredParameters));
        }
    }

    private void OnActiveGraphChanged(object? sender, PropertyChangedEventArgs e)
    {
        if (e.PropertyName is nameof(ActiveGraphProvider.ActiveGpuInspector) or nameof(ActiveGraphProvider.ActiveGpuContainerId)
            or nameof(ActiveGraphProvider.ActiveInspectorTitle))
        {
            OnPropertyChanged(nameof(ActiveGpuInspector));
            OnPropertyChanged(nameof(HasGpuInspector));
            OnPropertyChanged(nameof(ActiveInspectorTitle));
            OnPropertyChanged(nameof(HasGpuInspectorDefaultTitle));
            OnPropertyChanged(nameof(HasGpuInspectorOwnTitle));
            return;
        }
        if (e.PropertyName != nameof(ActiveGraphProvider.Graph)) return;
        _graph.PropertyChanged -= OnGraphChanged;
        _graph.PointFileReadingChanged -= RaisePointFileChanged;
        _graph.Nodes.CollectionChanged -= OnNodesChanged;
        _graph.GraphRestored -= OnGraphRestored;
        _graph.Connections.CollectionChanged -= OnConnectionsChanged;
        if (_graph.GroupAssets is { } previous) previous.Changed -= OnGroupAssetsChanged;
        _graph = _activeGraph.Graph;
        _pinnedNode = null;
        _graph.PropertyChanged += OnGraphChanged;
        _graph.PointFileReadingChanged += RaisePointFileChanged;
        _graph.Nodes.CollectionChanged += OnNodesChanged;
        _graph.GraphRestored += OnGraphRestored;
        _graph.Connections.CollectionChanged += OnConnectionsChanged;
        if (_graph.GroupAssets is { } current) current.Changed += OnGroupAssetsChanged;
        OnPropertyChanged(nameof(Graph));
        OnPropertyChanged(nameof(TargetRenderersSummary));
        RefreshNode();
    }

    private void OnInspectorDefaultsChanged(object? sender, EventArgs e) => RefreshNode();

    private void OnInspectorPluginServiceChanged(object? sender, PropertyChangedEventArgs e)
    {
        if (e.PropertyName == nameof(InspectorPluginService.Status)) OnPropertyChanged(nameof(PluginStatus));
    }

    private void RaiseEffectTagsChanged()
    {
        OnPropertyChanged(nameof(ShowEffectTags));
        OnPropertyChanged(nameof(CanEditEffectTags));
        OnPropertyChanged(nameof(EffectTags));
        OnPropertyChanged(nameof(HasNoEffectTags));
        OnPropertyChanged(nameof(ShowEmptyHint));
    }

    private void OnGraphChanged(object? sender, PropertyChangedEventArgs e)
    {
        if (e.PropertyName == nameof(GraphWorkspaceViewModel.InspectorNode) && !IsPinned) RefreshNode();
        if (e.PropertyName == nameof(GraphWorkspaceViewModel.TargetEngines))
        {
            foreach (var option in TargetEngineOptions) option.Refresh();
            OnPropertyChanged(nameof(TargetRenderersSummary));
        }
        if (e.PropertyName == nameof(GraphWorkspaceViewModel.RenderView)) RaiseRenderViewChanged();
        if (e.PropertyName is nameof(GraphWorkspaceViewModel.FixedStepRate) or nameof(GraphWorkspaceViewModel.FixedStepMaxSteps))
            RaiseFixedStepChanged();
        if (e.PropertyName == nameof(GraphWorkspaceViewModel.Seed)) RaiseSeedChanged();
        if (e.PropertyName == nameof(GraphWorkspaceViewModel.GameTags)) RaiseGameTagsChanged();
        if (e.PropertyName == nameof(GraphWorkspaceViewModel.CurveLut)) RaiseCurveLutChanged();
        if (e.PropertyName == nameof(GraphWorkspaceViewModel.AutoDestroyWhenIdle)) RaiseRootLifecycleChanged();
        if (e.PropertyName is nameof(GraphWorkspaceViewModel.WarmupTime) or nameof(GraphWorkspaceViewModel.WarmupFps))
        {
            OnPropertyChanged(nameof(RootWarmupTime));
            OnPropertyChanged(nameof(RootWarmupFps));
            OnPropertyChanged(nameof(RootWarmupSummary));
        }
        if (e.PropertyName is nameof(GraphWorkspaceViewModel.IsRootOverview) or nameof(GraphWorkspaceViewModel.EffectTags) or
            nameof(GraphWorkspaceViewModel.IsReadOnly))
            RaiseEffectTagsChanged();
        if (e.PropertyName == nameof(GraphWorkspaceViewModel.IsRootGraph))
        {
            OnPropertyChanged(nameof(ShowRootEffectSettings));
            OnPropertyChanged(nameof(CanEditRootWarmup));
            RefreshNodeLockState();
        }
        if (e.PropertyName is nameof(GraphWorkspaceViewModel.IsRibbonAuthoringScope) or nameof(GraphWorkspaceViewModel.IsSpawnableOnlyGraph) or
            nameof(GraphWorkspaceViewModel.ContainingSpawnable))
            RefreshNodeLockState();
        if (e.PropertyName == nameof(GraphWorkspaceViewModel.IsReadOnly)) RefreshNodeLockState();
        if (e.PropertyName == nameof(GraphWorkspaceViewModel.SelectionCount))
        {
            OnPropertyChanged(nameof(CanPublishCurves));
            PublishCurvesCommand.NotifyCanExecuteChanged();
        }
    }

    // A pinned node keeps its fields.
    private void OnGraphRestored(object? sender, EventArgs e)
    {
        foreach (var parameter in Parameters) parameter.RefreshNameChoices();
    }

    private void OnNodesChanged(object? sender, NotifyCollectionChangedEventArgs e)
    {
        if (_pinnedNode is { } pinned && !_graph.Nodes.Contains(pinned))
        {
            _pinnedNode = null;
            RefreshNode();
        }
        else if (_node is { } node && (e.Action == NotifyCollectionChangedAction.Reset ||
                 e.OldItems?.Contains(node) == true || e.NewItems?.Contains(node) == true))
            RefreshNodeLockState();
    }

    public void TogglePin()
    {
        if (!CanTogglePin) return;
        _pinnedNode = IsPinned ? null : _node;
        RefreshNode();
    }

    private void OnNodeChanged(object? sender, PropertyChangedEventArgs e)
    {
        if (e.PropertyName is nameof(GraphNodeViewModel.IsAdvancedExpanded) or nameof(GraphNodeViewModel.VisibleInlineParameters))
            OnPropertyChanged(nameof(VisibleParameters));
        if (e.PropertyName == nameof(GraphNodeViewModel.Definition))
        {
            RefreshNode();
            return;
        }
        if (e.PropertyName is nameof(GraphNodeViewModel.Parameters) or nameof(GraphNodeViewModel.GroupOverrides))
        {
            OnPropertyChanged(nameof(HasUnsupportedParticleTopology));
            RefreshNodeLockState();
            RaiseRendererPlacementChanged();
            foreach (var parameter in Parameters) parameter.Refresh();
            RaisePointFileChanged();
            RaiseVertexAnimationChanged();
            RaiseSystemSeedChanged();
        }
        if (e.PropertyName == nameof(GraphNodeViewModel.IsLocked)) RefreshNodeLockState();
        if (e.PropertyName is nameof(GraphNodeViewModel.ChildGraph) or nameof(GraphNodeViewModel.Parameters) or
            nameof(GraphNodeViewModel.IsLocked)) RaiseRenderGraphOrientationChanged();
        if (e.PropertyName == nameof(GraphNodeViewModel.GroupAsset)) RefreshGroupState();
        // #180: the Effect link lives in a parameter; refresh only the Effect card (rebuilding the group state
        // would recreate the inspector's editors while one is being typed into).
        if (e.PropertyName == nameof(GraphNodeViewModel.Parameters) && IsGroup) RefreshEffectState();
        if (e.PropertyName == nameof(GraphNodeViewModel.Name)) OnPropertyChanged(nameof(InspectorNodeName));
    }

    private void OnConnectionsChanged(object? sender, NotifyCollectionChangedEventArgs e)
    {
        OnPropertyChanged(nameof(ShowSelectedConnections));
        foreach (var parameter in Parameters) parameter.Refresh();
        OnPropertyChanged(nameof(VisibleParameters));
    }

    private void OnGroupAssetsChanged(object? sender, EventArgs e) => RefreshGroupState();

    public void RefreshLocalizedText()
    {
        OnPropertyChanged(nameof(PluginStatus));
        OnPropertyChanged(nameof(GroupExposedDiagnostics));
        OnPropertyChanged(nameof(InspectorTitle));
        OnPropertyChanged(nameof(InspectorNodeType));
        OnPropertyChanged(nameof(InspectorPinHint));
        RefreshNodeLockState();
        RefreshGroupState();
        OnPropertyChanged(nameof(RendererBoxPlace));
        RaiseRendererPlacementChanged();
    }

    public sealed record RendererPlacementOption(string Value, string Label)
    {
        public override string ToString() => Label;
    }

    private IReadOnlyList<RendererPlacementOption> _rendererTargetChoices = [];
    private IReadOnlyList<RendererPlacementOption> _rendererSortGroupChoices = [];
    private bool _updatingRendererPlacement;

    public bool ShowRendererPlacement => _node is not null && !_node.IsGpuParticle && DrawOrder.IsRenderer(_node.Definition.Kind);
    public bool CanEditRendererPlacement => ShowRendererPlacement && _graph is { IsReadOnly: false } && _node is { IsLocked: false };
    public bool IsRendererTargetFramebuffer => string.IsNullOrEmpty(RenderTargets.Slot(_node?.Parameters));

    private int? _cachedRendererGroupIndex;
    private decimal _cachedRendererSortOrder;
    private string? _cachedRendererSlot;

    public IReadOnlyList<RendererPlacementOption> RendererTargetChoices => _rendererTargetChoices;

    private IReadOnlyList<RendererPlacementOption> BuildRendererTargetChoices(RendererCard? card)
    {
        if (!ShowRendererPlacement || _node is null) return [];
        var list = new List<RendererPlacementOption>();
        if (card is null || card.Accepts(RenderTargets.Framebuffer))
            list.Add(new("", LocalizationService.Shared.Get("DrawOrder.Framebuffer")));
        foreach (var slot in RenderTargets.FreeSlots([]))
            if (card is null || card.Accepts(RenderTargets.RenderTexture))
                list.Add(new(slot.Name, slot.Name));
        var current = RenderTargets.Slot(_node.Parameters);
        if (!string.IsNullOrEmpty(current) && list.All(item => item.Value != current))
            list.Add(new(current, current));
        return list;
    }

    public RendererPlacementOption? SelectedRendererTarget
    {
        get
        {
            if (!ShowRendererPlacement || _node is null) return null;
            var current = RenderTargets.Slot(_node.Parameters) ?? "";
            return _rendererTargetChoices.FirstOrDefault(item => item.Value == current);
        }
        set
        {
            if (_updatingRendererPlacement || !CanEditRendererPlacement || _node is null || _graph is null || value is null) return;
            var current = RenderTargets.Slot(_node.Parameters) ?? "";
            if (value.Value == current) return;
            var targetSlot = string.IsNullOrEmpty(value.Value) ? null : value.Value;
            _graph.MoveDrawOrderEntry(_node.Id, targetSlot, null, int.MaxValue);
            RaiseRendererPlacementChanged();
        }
    }

    public IReadOnlyList<RendererPlacementOption> RendererSortGroupChoices => _rendererSortGroupChoices;

    private IReadOnlyList<RendererPlacementOption> BuildRendererSortGroupChoices(DrawOrderScope? scope)
    {
        if (!ShowRendererPlacement || scope is null) return [];
        return scope.Groups.Select((g, i) => new RendererPlacementOption(i.ToString(), g.Name)).ToArray();
    }

    public RendererPlacementOption? SelectedRendererSortGroup
    {
        get => !ShowRendererPlacement || _cachedRendererSlot is not null || _cachedRendererGroupIndex is not { } idx
            ? null
            : _rendererSortGroupChoices.FirstOrDefault(item => item.Value == idx.ToString());
        set
        {
            if (_updatingRendererPlacement || !CanEditRendererPlacement || _node is null || _graph is null || value is null ||
                !int.TryParse(value.Value, out var index)) return;
            if (_cachedRendererSlot is not null || _cachedRendererGroupIndex == index) return;
            _graph.MoveDrawOrderEntry(_node.Id, index, int.MaxValue);
            RaiseRendererPlacementChanged();
        }
    }

    public decimal RendererSortOrder
    {
        get => ShowRendererPlacement ? _cachedRendererSortOrder : 0;
        set
        {
            if (_updatingRendererPlacement || !CanEditRendererPlacement || _node is null || _graph is null) return;
            var next = (int)value;
            if (next == _cachedRendererSortOrder) return;
            _graph.MoveDrawOrderEntry(_node.Id, _cachedRendererSlot, _cachedRendererGroupIndex, next);
            RaiseRendererPlacementChanged();
        }
    }

    private void RaiseRendererPlacementChanged()
    {
        if (_updatingRendererPlacement) return;
        _updatingRendererPlacement = true;
        try
        {
            OnPropertyChanged(nameof(ShowRendererPlacement));
            OnPropertyChanged(nameof(CanEditRendererPlacement));
            OnPropertyChanged(nameof(IsRendererTargetFramebuffer));
            var show = ShowRendererPlacement;
            var found = show && _node is not null && _graph is not null
                ? DrawOrder.Find(_graph.DrawOrderScopes(), _node.Id)
                : null;
            var card = found is var (_, foundEntry)
                ? _node!.Definition.Card(foundEntry.Context)
                : _node?.Definition.RendererCards.Values.FirstOrDefault();
            _cachedRendererSlot = found?.Entry.Slot;
            _cachedRendererGroupIndex = found?.Entry.GroupIndex;
            _cachedRendererSortOrder = found?.Entry.SortOrder ?? 0;

            var nextTargets = show ? BuildRendererTargetChoices(card) : [];
            if (!_rendererTargetChoices.SequenceEqual(nextTargets))
            {
                _rendererTargetChoices = nextTargets;
                OnPropertyChanged(nameof(RendererTargetChoices));
            }
            OnPropertyChanged(nameof(SelectedRendererTarget));
            var nextGroups = show ? BuildRendererSortGroupChoices(found?.Scope) : [];
            if (!_rendererSortGroupChoices.SequenceEqual(nextGroups))
            {
                _rendererSortGroupChoices = nextGroups;
                OnPropertyChanged(nameof(RendererSortGroupChoices));
            }
            OnPropertyChanged(nameof(SelectedRendererSortGroup));
            OnPropertyChanged(nameof(RendererSortOrder));
        }
        finally
        {
            _updatingRendererPlacement = false;
        }
    }

    private void RefreshNodeLockState()
    {
        OnPropertyChanged(nameof(IsNodeLocked));
        OnPropertyChanged(nameof(CanToggleNodeLock));
        OnPropertyChanged(nameof(NodeLockIcon));
        OnPropertyChanged(nameof(NodeLockHint));
        OnPropertyChanged(nameof(CanRemoveUnsupportedParticleTopology));
        OnPropertyChanged(nameof(RemoveUnsupportedParticleTopologyHint));
        RemoveUnsupportedParticleTopologyCommand.NotifyCanExecuteChanged();
        ToggleNodeLockCommand.NotifyCanExecuteChanged();
    }

    private void RefreshGroupState()
    {
        OnPropertyChanged(nameof(IsGroup));
        OnPropertyChanged(nameof(IsStandardGroup));
        OnPropertyChanged(nameof(IsProjectLinkedGroup));
        OnPropertyChanged(nameof(CanCloneGroup));
        OnPropertyChanged(nameof(CanManageGroup));
        OnPropertyChanged(nameof(CanConfigureGroupItems));
        RaiseGroupPlacesChanged();
        OnPropertyChanged(nameof(HasExposedCurves));
        OnPropertyChanged(nameof(CanEditGroupCurves));
        OnPropertyChanged(nameof(CanEditColorCurves));
        OnPropertyChanged(nameof(CanEditVectorCurves));
        OnPropertyChanged(nameof(HasExposedItems));
        OnPropertyChanged(nameof(CanPublishCurves));
        OnPropertyChanged(nameof(CanBakeField));
        OnPropertyChanged(nameof(CanBakeFlowMap));
        BakeFlowMapCommand.NotifyCanExecuteChanged();
        OnPropertyChanged(nameof(FieldBakeStatus));
        OnPropertyChanged(nameof(HasFieldBake));
        BakeFieldCommand.NotifyCanExecuteChanged();
        ClearFieldBakeCommand.NotifyCanExecuteChanged();
        OnPropertyChanged(nameof(IsLinkedGroup));
        OnPropertyChanged(nameof(IsGroupLocked));
        OnPropertyChanged(nameof(GroupLockIcon));
        OnPropertyChanged(nameof(GroupLockHint));
        OnPropertyChanged(nameof(GroupRevision));
        OnPropertyChanged(nameof(GroupStatus));
        OnPropertyChanged(nameof(StandardGroupDetails));
        SaveGroupCommand.NotifyCanExecuteChanged();
        ToggleGroupLockCommand.NotifyCanExecuteChanged();
        CloneGroupCommand.NotifyCanExecuteChanged();
        UnlinkGroupCommand.NotifyCanExecuteChanged();
        PublishCurvesCommand.NotifyCanExecuteChanged();
        RefreshEffectState();
    }

    private void RunGroupAction(Action action)
    {
        try { action(); }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or InvalidDataException or
                                   InvalidOperationException or ArgumentException)
        {
            _graph.ReportStatus(ex.Message);
        }
        RefreshGroupState();
    }

    private void RefreshNode()
    {
        var selectionGeneration = ++_selectionGeneration;
        if (_node is not null) _node.PropertyChanged -= OnNodeChanged;
        _node = _pinnedNode ?? _graph.InspectorNode;
        foreach (var parameter in Parameters) parameter.Dispose();
        Parameters.Clear();
        _unavailableExposedItems.Clear();
        OnPropertyChanged(nameof(GroupExposedDiagnostics));
        OnPropertyChanged(nameof(InspectorNode));
        OnPropertyChanged(nameof(ShowInspectorNodeParameters));
        OnPropertyChanged(nameof(HasUnsupportedParticleTopology));
        OnPropertyChanged(nameof(HasInspectorTarget));
        OnPropertyChanged(nameof(HasGpuInspector));
        OnPropertyChanged(nameof(HasGpuInspectorDefaultTitle));
        OnPropertyChanged(nameof(HasGpuInspectorOwnTitle));
        OnPropertyChanged(nameof(ShowRootEffectSettings));
        RaiseEffectTagsChanged();
        OnPropertyChanged(nameof(CanEditRootWarmup));
        RaiseFixedStepChanged();
        RaiseSeedChanged();
        RaiseSystemSeedChanged();
        RaiseGameTagsChanged();
        RaiseCurveLutChanged();
        RaiseRootLifecycleChanged();
        RaisePointSetLibraryChanged();
        RaisePointFileChanged();
        RaiseVertexAnimationChanged();
        OnPropertyChanged(nameof(RootWarmupTime));
        OnPropertyChanged(nameof(RootWarmupFps));
        OnPropertyChanged(nameof(RootWarmupSummary));
        OnPropertyChanged(nameof(ShowSpawnableWarmupSettings));
        OnPropertyChanged(nameof(CanEditSpawnableWarmup));
        OnPropertyChanged(nameof(SpawnableWarmupTime));
        OnPropertyChanged(nameof(HasSpawnableWarmup));
        RaiseRenderViewChanged();
        RaiseRenderGraphOrientationChanged();
        OnPropertyChanged(nameof(IsPinned));
        OnPropertyChanged(nameof(CanTogglePin));
        OnPropertyChanged(nameof(InspectorPinIcon));
        OnPropertyChanged(nameof(InspectorPinHint));
        OnPropertyChanged(nameof(IsInspectingContainingSpawnable));
        OnPropertyChanged(nameof(ShowSelectedConnections));
        OnPropertyChanged(nameof(InspectorTitle));
        OnPropertyChanged(nameof(InspectorNodeName));
        OnPropertyChanged(nameof(InspectorNodeType));
        OnPropertyChanged(nameof(HasLiveDebugValues));
        OnPropertyChanged(nameof(LiveDebugNodeHeader));
        OnPropertyChanged(nameof(LiveDebugSignalSource));
        OnPropertyChanged(nameof(LiveDebugInputs));
        OnPropertyChanged(nameof(LiveDebugAuthoredParameters));
        RefreshNodeLockState();
        RefreshGroupState();
        RaiseRendererPlacementChanged();
        if (_node is null) return;
        _node.PropertyChanged += OnNodeChanged;
        var graph = _graph;
        var selectedNode = _node;
        bool IsCurrentTarget() => selectionGeneration == _selectionGeneration &&
            ReferenceEquals(_activeGraph.Graph, graph) && (IsPinned
                ? ReferenceEquals(_pinnedNode, selectedNode) && graph.Nodes.Contains(selectedNode)
                : graph.IsCurrentInspectorTarget(selectedNode));
        foreach (var definition in _node.RowParameters.Where(parameter =>
                     !parameter.Hidden && !SharedPointCard.HasNoField(_node.Definition.Kind, parameter.Id) &&
                     (!_node.IsGpuParticle || parameter.Id is SystemSeedSetting.ParameterId or BirthSpreadSetting.ParameterId or
                         ParticleStaySetting.ParameterId or ParticleStaySetting.StopsAtId) && // its others are on the card
                     (!RenderNodeSchema.IsRenderNode(_node.Definition) ||
                         parameter.Id is not ("materialSchema" or "spriteData" or "compositionData"))))
        {
            Parameters.Add(new NodeParameterEditorViewModel(graph, selectedNode, definition, isCurrentInspectorTarget: IsCurrentTarget,
                assetBrowser: _assetBrowser));
        }
        if (_node.ChildGraph is not { } child) return;
        foreach (var item in (child.ExposedItems ?? []).OrderBy(item => item.Order))
        {
            var itemMetadata = _node.GroupAsset is { } groupReference
                ? _graph.GroupAssets?.Metadata(groupReference.Id)?.Parameters
                    .FirstOrDefault(parameter => parameter.ItemId == item.Id)
                : null;
            var displayName = LocalizationService.Shared.GetOrDefault(itemMetadata?.NameKey, item.Name);
            if (GroupExposedItems.CurveChannels(item.Editor).Length != 0)
            {
                if (item.Targets.Any(target => !child.Nodes.Any(node => node.Id == target.NodeId &&
                        node.Kind == GraphNodeKind.FloatFCurve && node.Curve is not null)))
                    _unavailableExposedItems.Add(displayName);
                continue;
            }
            if (item.Editor != "parameter" || item.Targets.Count != 1)
            {
                _unavailableExposedItems.Add(displayName);
                continue;
            }
            var target = item.Targets[0];
            var internalNode = child.Nodes.FirstOrDefault(candidate => candidate.Id == target.NodeId);
            var baseDefinition = internalNode is null ? null :
                GraphNodeDefinition.All.FirstOrDefault(definition => definition.Kind == internalNode.Kind);
            var definition = baseDefinition is null ? null :
                GameIoSchema.Effective(RenderNodeSchema.Effective(baseDefinition, internalNode!.Parameters),
                    internalNode.Parameters).Parameters.FirstOrDefault(parameter => parameter.Id == target.ParameterId);
            var initial = definition is null ? default :
                internalNode!.Parameters?.FirstOrDefault(parameter =>
                    parameter.Id == definition.Id && parameter.Type == definition.Type)?.Value ?? definition.DefaultValue;
            var stored = _node.GroupOverrides?.FirstOrDefault(value => value.ItemId == item.Id);
            if (definition is null || !GroupExposedItems.SupportsParameter(baseDefinition!, definition) ||
                item.Presentation == "slider" && definition.Type is not ("float" or "int") ||
                !NodeParameter.IsValidValue(definition.Type, initial) ||
                stored is not null && (stored.Components.Count != 1 || stored.Components[0].Value is not { } storedValue ||
                    !NodeParameter.IsValidValue(definition.Type, storedValue)))
            {
                _unavailableExposedItems.Add(displayName);
                continue;
            }
            var editor = item.Presentation switch
            {
                "slider" => new NodeParameterEditorDefinition("slider", item.Minimum, item.Maximum, item.Step),
                "text" => new NodeParameterEditorDefinition("text", null, null, null),
                _ => definition.Editor
            };
            var display = definition with { Name = displayName, DisplayNameKey = null, Hint = null, DefaultValue = initial.Clone(), Editor = editor, Advanced = false };
            Parameters.Add(new NodeParameterEditorViewModel(graph, selectedNode, display, item, IsCurrentTarget,
                itemMetadata?.DescriptionKey, _assetBrowser));
        }
        OnPropertyChanged(nameof(GroupExposedDiagnostics));
    }

    public CurveEditorViewModel CreateGroupCurveEditor() => new(_activeGraph, _playback);

    public void Dispose()
    {
        _activeGraph.PropertyChanged -= OnActiveGraphChanged;
        if (_profiles is not null) _profiles.Changed -= OnProfilesChanged;
        InspectorPluginService.Shared.DefaultsChanged -= OnInspectorDefaultsChanged;
        InspectorPluginService.Shared.PropertyChanged -= OnInspectorPluginServiceChanged;
        _graph.PropertyChanged -= OnGraphChanged;
        _graph.PointFileReadingChanged -= RaisePointFileChanged;
        _graph.Nodes.CollectionChanged -= OnNodesChanged;
        _graph.GraphRestored -= OnGraphRestored;
        _graph.Connections.CollectionChanged -= OnConnectionsChanged;
        if (_graph.GroupAssets is { } catalog) catalog.Changed -= OnGroupAssetsChanged;
        if (_node is { } node) node.PropertyChanged -= OnNodeChanged;
        foreach (var parameter in Parameters) parameter.Dispose();
        Parameters.Clear();
        _selectionGeneration++;
    }
}

public sealed class TargetEngineOption(NodePropertiesPaneViewModel owner, EngineDefinition engine) : ObservableObject
{
    public string Name => engine.DisplayName;
    public bool IsChecked
    {
        get => owner.IsTargetEngine(engine.Id);
        set => owner.SetTargetEngine(engine.Id, value);
    }
    public bool CanEdit => owner.CanEditRootWarmup;
    internal void Refresh()
    {
        OnPropertyChanged(nameof(IsChecked));
        OnPropertyChanged(nameof(CanEdit));
    }
}
