using System.Collections.ObjectModel;
using System.Collections.Specialized;
using System.ComponentModel;
using System.Globalization;
using System.Windows.Input;
using CommunityToolkit.Mvvm.Input;
using Dock.Model.Mvvm.Controls;
using LiberaFx.Models.Appearance;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Compilation;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Extensions;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.Preview;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;

namespace LiberaFx.ViewModels.Panels;

public sealed class NodePropertiesPaneViewModel : Tool, IDisposable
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
    public bool HasGpuInspector => _activeGraph.ActiveGpuInspector is not null;
    public GraphNodeViewModel? InspectorNode => _node;
    public bool ShowInspectorNodeParameters => _node is not null && !_graph.IsTopologyCardSelected;
    public bool HasInspectorTarget => _node is not null;
    public bool HasUnsupportedParticleTopology => !ParticleAuthoringCapabilities.TrailChainAvailable && _node is not null &&
        ParticleTopology.IsContainer(_node.Definition.Kind) &&
        ParticleTopology.Read(_node.Parameters) is { Version: ParticleTopology.CurrentVersion };
    public bool ShowCpuRibbonDiagnostic => _node is not null &&
        CpuParticleSchema.IsContainer(_node.Definition.Kind);
    public bool ShowCpuRendererTopology => _node is not null && _graph.IsCpuParticleOverview &&
        CpuParticleSchema.IsRenderer(_node.Definition.Kind) && CpuRendererOwner() is ({ } _, { } _);
    public bool CanEditCpuRendererTopology => ShowCpuRendererTopology &&
        CpuRendererOwner() is ({ IsReadOnly: false } og, { IsLocked: false } on) &&
        og.IsRibbonAuthoringScope && !on.IsParameterLocked(ParticleTopology.ParameterId) &&
        ParticleTopologyGraph.ReadEffective(on.Parameters) is { Nodes.Count: > 0 };
    private string[] _cpuRendererTopologyOptions = ["(None)"];
    public IReadOnlyList<string> CpuRendererTopologyOptions => _cpuRendererTopologyOptions;

    private string[] BuildCpuRendererTopologyOptions()
    {
        if (CpuRendererOwner() is not (_, { } owner) ||
            ParticleTopologyGraph.ReadEffective(owner.Parameters) is not { Nodes.Count: > 0 } topoGraph)
            return ["(None)"];
        var options = new string[topoGraph.Nodes.Count + 1];
        options[0] = "(None)";
        for (var i = 0; i < topoGraph.Nodes.Count; i++)
        {
            var node = topoGraph.Nodes[i];
            var icon = node.Kind switch
            {
                ParticleTopologyGraphNodeKind.Trail => "●···●",
                ParticleTopologyGraphNodeKind.Spatial => "✳",
                ParticleTopologyGraphNodeKind.ShortestPath => "⎇",
                ParticleTopologyGraphNodeKind.NeighborPropagation => "⇄",
                ParticleTopologyGraphNodeKind.Filter => "◇",
                ParticleTopologyGraphNodeKind.Merge => "⑂",
                _ => "●─●─●"
            };
            options[i + 1] = !string.IsNullOrWhiteSpace(node.Name)
                ? $"{icon}  {node.Name}"
                : $"{icon}  {node.Kind}";
        }
        return options;
    }

    private void RefreshCpuRendererTopologyOptions()
    {
        var next = BuildCpuRendererTopologyOptions();
        if (_cpuRendererTopologyOptions.SequenceEqual(next, StringComparer.Ordinal))
            return;
        _cpuRendererTopologyOptions = next;
        OnPropertyChanged(nameof(CpuRendererTopologyOptions));
    }
    public int SelectedCpuRendererTopologyIndex
    {
        get
        {
            if (_node is null || CpuRendererOwner() is not (_, { } owner) ||
                ParticleTopologyGraph.ReadEffective(owner.Parameters) is not { Nodes.Count: > 0 } topoGraph)
                return 0;
            var boundId = ParticleTopology.ReadRendererTopologyId(_node.Parameters);
            if (boundId is { } id && id != Guid.Empty)
            {
                for (var i = 0; i < topoGraph.Nodes.Count; i++)
                {
                    if (topoGraph.Nodes[i].TopologyId == id)
                        return i + 1;
                }
            }
            var legacy = ParticleTopology.Read(owner.Parameters);
            if (legacy is not null && legacy.RibbonRendererId == _node.Id)
            {
                for (var i = 0; i < topoGraph.Nodes.Count; i++)
                {
                    if (topoGraph.Nodes[i].TopologyId == legacy.TopologyId)
                        return i + 1;
                }
                return 1;
            }
            return 0;
        }
        set
        {
            if (value < 0 || _node is null || CpuRendererOwner() is not ({ } ownerGraph, { } owner) ||
                ParticleTopologyGraph.ReadEffective(owner.Parameters) is not { Nodes.Count: > 0 } topoGraph)
                return;
            if (value == SelectedCpuRendererTopologyIndex) return;
            try
            {
                if (value >= 1 && value <= topoGraph.Nodes.Count)
                {
                    var selected = topoGraph.Nodes[value - 1];
                    _graph.SetParameter(_node, ParticleTopology.RendererTopologyParameterId,
                        System.Text.Json.JsonSerializer.SerializeToElement(selected.TopologyId.ToString("D")));
                }
                else
                {
                    _graph.SetParameter(_node, ParticleTopology.RendererTopologyParameterId,
                        System.Text.Json.JsonSerializer.SerializeToElement(string.Empty));
                    if (ParticleTopology.Read(owner.Parameters) is { } settings && settings.RibbonRendererId == _node.Id)
                        ownerGraph.SetParticleTopology(owner, ParticleTopology.Encode(settings with { RibbonRendererId = null }));
                }
                OnPropertyChanged(nameof(SelectedCpuRendererTopologyIndex));
                OnPropertyChanged(nameof(ShowCpuRendererRibbonMode));
                OnPropertyChanged(nameof(CanEditCpuRendererRibbonMode));
                OnPropertyChanged(nameof(SelectedCpuRendererRibbonModeIndex));
                RefreshCpuRibbonWidth();
            }
            catch (Exception ex) when (ex is InvalidOperationException or ArgumentException or InvalidDataException)
            {
                _graph.ReportStatus(ex.Message);
            }
        }
    }
    public bool ShowCpuRendererRibbonMode => ShowCpuRendererTopology && SelectedCpuRendererTopologyIndex >= 1;
    public bool CanEditCpuRendererRibbonMode => ShowCpuRendererRibbonMode && CanEditCpuRendererTopology;
    public int SelectedCpuRendererRibbonModeIndex
    {
        get => CpuRendererOwner() is (_, { } owner) &&
               ParticleTopology.Read(owner.Parameters)?.Ribbon == ParticleRibbonMode.Cross ? 1 : 0;
        set
        {
            if (!CanEditCpuRendererRibbonMode || value is not (0 or 1) || value == SelectedCpuRendererRibbonModeIndex)
                return;
            if (CpuRendererOwner() is ({ } og, { } owner))
            {
                try
                {
                    og.SetCpuRibbonMode(owner, value == 1 ? ParticleRibbonMode.Cross : ParticleRibbonMode.Single);
                    OnPropertyChanged(nameof(SelectedCpuRendererRibbonModeIndex));
                }
                catch (Exception ex) when (ex is InvalidOperationException or ArgumentException or InvalidDataException)
                {
                    _graph.ReportStatus(ex.Message);
                }
            }
        }
    }

    public IReadOnlyList<string> CpuRendererUvModeOptions { get; } =
        ["Stretch", "Tile (Fixed Length)", "3-Slice (Length)", "3-Slice (Ratio)"];

    private ParticleRibbonUvSettings CurrentCpuRendererUvSettings =>
        CpuRendererOwner() is (_, { } owner)
            ? ParticleTopology.Read(owner.Parameters)?.UvSettings ?? ParticleRibbonUvSettings.Default
            : ParticleRibbonUvSettings.Default;

    private ParticleRibbonCurveSettings CurrentCpuRendererCurveSettings =>
        CpuRendererOwner() is (_, { } owner)
            ? ParticleTopology.Read(owner.Parameters)?.CurveSettings ?? ParticleRibbonCurveSettings.Default
            : ParticleRibbonCurveSettings.Default;

    public int SelectedCpuRendererUvModeIndex
    {
        get => (int)CurrentCpuRendererUvSettings.Mode;
        set
        {
            if (!CanEditCpuRendererRibbonMode || value is < 0 or > 3 || value == SelectedCpuRendererUvModeIndex)
                return;
            UpdateCpuRendererUvSettings(CurrentCpuRendererUvSettings with { Mode = (ParticleRibbonUvMode)value });
        }
    }

    public bool ShowCpuRendererUvTile => ShowCpuRendererRibbonMode && CurrentCpuRendererUvSettings.Mode == ParticleRibbonUvMode.Tile;
    public bool ShowCpuRendererUvThreeSlice => ShowCpuRendererRibbonMode &&
        CurrentCpuRendererUvSettings.Mode is ParticleRibbonUvMode.ThreeSliceLength or ParticleRibbonUvMode.ThreeSliceRatio;
    public string CpuRendererUvHeadLabel => CurrentCpuRendererUvSettings.Mode == ParticleRibbonUvMode.ThreeSliceRatio
        ? "Head Ratio (0–1)" : "Head Length (m)";
    public string CpuRendererUvTailLabel => CurrentCpuRendererUvSettings.Mode == ParticleRibbonUvMode.ThreeSliceRatio
        ? "Tail Ratio (0–1)" : "Tail Length (m)";

    public string CpuRendererUvTileLengthText
    {
        get => CurrentCpuRendererUvSettings.TileLength.ToString("G", CultureInfo.CurrentCulture);
        set
        {
            if (double.TryParse(value, NumberStyles.Float, CultureInfo.CurrentCulture, out var parsed) &&
                double.IsFinite(parsed) && parsed > 0)
                UpdateCpuRendererUvSettings(CurrentCpuRendererUvSettings with { TileLength = parsed });
        }
    }

    public string CpuRendererUvHeadLengthText
    {
        get => CurrentCpuRendererUvSettings.HeadLength.ToString("G", CultureInfo.CurrentCulture);
        set
        {
            if (double.TryParse(value, NumberStyles.Float, CultureInfo.CurrentCulture, out var parsed) &&
                double.IsFinite(parsed) && parsed >= 0)
                UpdateCpuRendererUvSettings(CurrentCpuRendererUvSettings with { HeadLength = parsed });
        }
    }

    public string CpuRendererUvHeadEndText
    {
        get => CurrentCpuRendererUvSettings.HeadUvEnd.ToString("G", CultureInfo.CurrentCulture);
        set
        {
            if (double.TryParse(value, NumberStyles.Float, CultureInfo.CurrentCulture, out var parsed) &&
                double.IsFinite(parsed) && parsed is >= 0 and <= 1)
                UpdateCpuRendererUvSettings(CurrentCpuRendererUvSettings with { HeadUvEnd = parsed });
        }
    }

    public string CpuRendererUvTailLengthText
    {
        get => CurrentCpuRendererUvSettings.TailLength.ToString("G", CultureInfo.CurrentCulture);
        set
        {
            if (double.TryParse(value, NumberStyles.Float, CultureInfo.CurrentCulture, out var parsed) &&
                double.IsFinite(parsed) && parsed >= 0)
                UpdateCpuRendererUvSettings(CurrentCpuRendererUvSettings with { TailLength = parsed });
        }
    }

    public string CpuRendererUvTailStartText
    {
        get => CurrentCpuRendererUvSettings.TailUvStart.ToString("G", CultureInfo.CurrentCulture);
        set
        {
            if (double.TryParse(value, NumberStyles.Float, CultureInfo.CurrentCulture, out var parsed) &&
                double.IsFinite(parsed) && parsed is >= 0 and <= 1)
                UpdateCpuRendererUvSettings(CurrentCpuRendererUvSettings with { TailUvStart = parsed });
        }
    }

    public bool CpuRendererCurveEnabled
    {
        get => CurrentCpuRendererCurveSettings.Enabled;
        set
        {
            if (!CanEditCpuRendererRibbonMode || value == CpuRendererCurveEnabled)
                return;
            UpdateCpuRendererCurveSettings(CurrentCpuRendererCurveSettings with { Enabled = value });
        }
    }

    public string CpuRendererCurveSubdivisionsText
    {
        get => CurrentCpuRendererCurveSettings.Subdivisions.ToString(CultureInfo.CurrentCulture);
        set
        {
            if (int.TryParse(value, NumberStyles.Integer, CultureInfo.CurrentCulture, out var parsed) &&
                parsed is >= 1 and <= 16)
                UpdateCpuRendererCurveSettings(CurrentCpuRendererCurveSettings with { Subdivisions = parsed });
        }
    }

    private void UpdateCpuRendererUvSettings(ParticleRibbonUvSettings next)
    {
        if (!CanEditCpuRendererRibbonMode || CpuRendererOwner() is not ({ } og, { } owner)) return;
        try
        {
            og.SetCpuRibbonUvSettings(owner, next);
            NotifyCpuRendererUvAndCurveProperties();
        }
        catch (Exception ex) when (ex is InvalidOperationException or ArgumentException or InvalidDataException)
        {
            _graph.ReportStatus(ex.Message);
        }
    }

    private void UpdateCpuRendererCurveSettings(ParticleRibbonCurveSettings next)
    {
        if (!CanEditCpuRendererRibbonMode || CpuRendererOwner() is not ({ } og, { } owner)) return;
        try
        {
            og.SetCpuRibbonCurveSettings(owner, next);
            NotifyCpuRendererUvAndCurveProperties();
        }
        catch (Exception ex) when (ex is InvalidOperationException or ArgumentException or InvalidDataException)
        {
            _graph.ReportStatus(ex.Message);
        }
    }

    private void NotifyCpuRendererUvAndCurveProperties()
    {
        OnPropertyChanged(nameof(SelectedCpuRendererUvModeIndex));
        OnPropertyChanged(nameof(ShowCpuRendererUvTile));
        OnPropertyChanged(nameof(ShowCpuRendererUvThreeSlice));
        OnPropertyChanged(nameof(CpuRendererUvHeadLabel));
        OnPropertyChanged(nameof(CpuRendererUvTailLabel));
        OnPropertyChanged(nameof(CpuRendererUvTileLengthText));
        OnPropertyChanged(nameof(CpuRendererUvHeadLengthText));
        OnPropertyChanged(nameof(CpuRendererUvHeadEndText));
        OnPropertyChanged(nameof(CpuRendererUvTailLengthText));
        OnPropertyChanged(nameof(CpuRendererUvTailStartText));
        OnPropertyChanged(nameof(CpuRendererCurveEnabled));
        OnPropertyChanged(nameof(CpuRendererCurveSubdivisionsText));
    }
    private (GraphWorkspaceViewModel? Graph, GraphNodeViewModel? Node) CpuRendererOwner()
    {
        if (!_graph.IsCpuParticleOverview || _graph.CurrentGraphPath.Count == 0) return (null, null);
        var ownerGraph = _graph.WorkspaceAtPath(_graph.CurrentGraphPath.Take(_graph.CurrentGraphPath.Count - 1).ToArray());
        var ownerNode = ownerGraph.Nodes.FirstOrDefault(n => n.Id == _graph.CurrentGraphPath[^1]);
        return (ownerGraph, ownerNode);
    }
    public bool ShowCpuSpriteTopology => ShowCpuRibbonDiagnostic;
    public bool HasCpuSpriteTopology => ShowCpuSpriteTopology && CpuSpriteTopology.Read(_node!.Parameters) is not null;
    public bool CanEditCpuSpriteTopology => ShowCpuSpriteTopology && _node is not null &&
        _graph.Nodes.Contains(_node) && !_graph.IsReadOnly && !_node.IsLocked &&
        !_node.IsParameterLocked(CpuSpriteTopology.ParameterId) && (_graph.IsRootGraph || HasCpuSpriteTopology);
    public bool CanApplyCpuSpriteTopology => CanEditCpuSpriteTopology && _graph.IsRootGraph;
    private int _spriteDirection = -1, _spriteAggregate = -1, _spriteEmpty = -1, _spriteSelf = -1;
    private string _spriteBudget = "";
    public int SpriteDirection { get => _spriteDirection; set => SetProperty(ref _spriteDirection, value); }
    public int SpriteAggregate { get => _spriteAggregate; set => SetProperty(ref _spriteAggregate, value); }
    public int SpriteEmpty { get => _spriteEmpty; set => SetProperty(ref _spriteEmpty, value); }
    public int SpriteSelf { get => _spriteSelf; set => SetProperty(ref _spriteSelf, value); }
    public string SpriteBudget { get => _spriteBudget; set => SetProperty(ref _spriteBudget, value); }
    public IRelayCommand ApplyCpuSpriteTopologyCommand { get; }
    public IRelayCommand RemoveCpuSpriteTopologyCommand { get; }
    public ICommand? ExportCpuSpriteTopologyCommand { get; }
    public bool CanExportCpuSpriteTopology => ExportCpuSpriteTopologyCommand is not null && HasCpuSpriteTopology &&
        _graph.IsRootGraph && _graph.SelectedNodes.Count == 1 && ReferenceEquals(_graph.SelectedNode, _node);

    private void RefreshCpuSpriteTopology()
    {
        var settings = _node is not null && CpuParticleSchema.IsContainer(_node.Definition.Kind)
            ? CpuSpriteTopology.Read(_node.Parameters) : null;
        SpriteDirection = settings is null ? -1 : Array.IndexOf(new[] { "Outgoing", "Incoming", "Either" }, settings.Direction);
        SpriteAggregate = settings is null ? -1 : Array.IndexOf(new[] { "Sum", "Average", "Minimum", "Maximum" }, settings.Aggregate);
        SpriteEmpty = settings is null ? -1 : Array.IndexOf(new[] { "Error", "KeepInput", "Zero" }, settings.Empty);
        SpriteSelf = settings is null ? -1 : settings.IncludeSelf ? 1 : 0;
        SpriteBudget = settings?.Budget.ToString(CultureInfo.InvariantCulture) ?? "";
        OnPropertyChanged(nameof(ShowCpuSpriteTopology));
        OnPropertyChanged(nameof(HasCpuSpriteTopology));
        OnPropertyChanged(nameof(CanEditCpuSpriteTopology));
        OnPropertyChanged(nameof(CanApplyCpuSpriteTopology));
        OnPropertyChanged(nameof(CanExportCpuSpriteTopology));
    }
    public bool HasCpuRibbonDiagnostic => ShowCpuRibbonDiagnostic &&
        ParticleTopology.Read(_node!.Parameters) is { Version: ParticleTopology.DiagnosticVersion or ParticleTopology.CrossDiagnosticVersion or ParticleTopology.WidthProfileVersion or ParticleTopology.WidthWaveVersion or ParticleTopology.TrailVersion or ParticleTopology.SpatialVersion or ParticleTopology.ShortestPathVersion or ParticleTopology.NeighborPropagationVersion };
    private bool HasSharedCpuRibbon => _node is not null && ShowCpuRibbonDiagnostic &&
        CpuParticleSchema.TryResolveSharedRendererRoles(_graph.CreateCurrentSnapshot(), _node.Id, out _, out _, out _);
    public bool CanChangeCpuRibbonDiagnostic => ShowCpuRibbonDiagnostic && _node is not null &&
        !HasSharedCpuRibbon && _graph.Nodes.Contains(_node) && !_graph.IsReadOnly && !_node.IsLocked &&
        !_node.IsParameterLocked(ParticleTopology.ParameterId) &&
        (HasCpuRibbonDiagnostic || _graph.IsRibbonAuthoringScope && ParticleTopology.Read(_node.Parameters) is null);
    public string CpuRibbonDiagnosticAction => LocalizationService.Shared.Get(
        HasCpuRibbonDiagnostic ? "Cpu.Diagnostic.Disable" : "Cpu.Diagnostic.Enable");
    public IRelayCommand ToggleCpuRibbonDiagnosticCommand { get; }
    public bool ShowGpuRibbonDiagnostic => _node is not null &&
        GpuParticleEditorService.IsGpu(_node.Definition.Kind);
    public bool HasGpuRibbonDiagnostic => ShowGpuRibbonDiagnostic &&
        GpuParticleEditorService.ReadState(_node!).Program is { Version: 2 or 3 } program &&
        program.Flow.Any(flow => flow.Kind == LibraGpu.Core.FlowKind.RenderRibbon && flow.RendererId is not null);
    public bool CanEnableGpuRibbonDiagnostic => ShowGpuRibbonDiagnostic &&
        (_graph.IsRootGraph || _graph.ContainingSpawnable is not null) && !HasGpuRibbonDiagnostic &&
        _node is not null && _graph.Nodes.Contains(_node) && !_graph.IsReadOnly && !_node.IsLocked &&
        !_node.IsParameterLocked(GpuParticleEditorService.ParameterId);
    public bool ShowRibbonDiagnostic => ShowCpuRibbonDiagnostic || ShowGpuRibbonDiagnostic;
    private GraphWorkspaceViewModel TopologyOwnerGraph() =>
        _graph.IsCpuParticleOverview ? CpuRendererOwner().Graph ?? _graph : _graph;
    public bool HasCpuTopologyDraft => ShowCpuRibbonDiagnostic &&
        ParticleTopology.Read(_node!.Parameters) is { Version: ParticleTopology.CurrentVersion };
    public bool HasCpuTopologySettings => HasCpuRibbonDiagnostic || HasCpuTopologyDraft;
    public bool HasTopologySettings => HasCpuTopologySettings || HasGpuRibbonDiagnostic;
    public bool CanEditTopologyType
    {
        get
        {
            var og = TopologyOwnerGraph();
            return HasTopologySettings && _node is not null && og.Nodes.Contains(_node) && !og.IsReadOnly &&
                !_node.IsLocked &&
                (ShowGpuRibbonDiagnostic ? og.IsRootGraph || og.ContainingSpawnable is not null : og.IsRibbonAuthoringScope) &&
                !_node.IsParameterLocked(ShowGpuRibbonDiagnostic ? GpuParticleEditorService.ParameterId : ParticleTopology.ParameterId);
        }
    }
    public IReadOnlyList<string> TopologyTypeOptions { get; } =
    [
        $"●─●─●  {LocalizationService.Shared.Get("Particle.RibbonTopology.Chain")}",
        $"●···●  {LocalizationService.Shared.Get("Particle.RibbonTopology.Trail")}",
        "✳  Spatial (Radius / Nearest-K)",
        "⎇  Shortest Path (Graph Distance)",
        "⇄  Neighbor Propagation (Aggregate)"
    ];
    public int SelectedTopologyTypeIndex
    {
        get
        {
            if (HasCpuNeighborPropagationTopology) return 4;
            if (HasCpuShortestPathTopology) return 3;
            if (HasCpuSpatialTopology) return 2;
            if (HasCpuRibbonTrail || HasGpuRibbonTrail ||
                (HasCpuTopologyDraft && ParticleTopology.Read(_node!.Parameters)?.Topology == ParticleTopologyMode.Trail))
                return 1;
            return 0;
        }
        set
        {
            if (!CanEditTopologyType || _node is not { } node || value is < 0 or > 4 || value == SelectedTopologyTypeIndex)
                return;
            var og = TopologyOwnerGraph();
            try
            {
                if (HasCpuTopologyDraft && ParticleTopology.Read(node.Parameters) is { } draft)
                {
                    var mode = value switch
                    {
                        1 => ParticleTopologyMode.Trail,
                        2 => ParticleTopologyMode.Spatial,
                        3 => ParticleTopologyMode.ShortestPath,
                        4 => ParticleTopologyMode.NeighborPropagation,
                        _ => ParticleTopologyMode.Chain
                    };
                    og.SetParticleTopology(node, ParticleTopology.Encode(draft with
                    {
                        Topology = mode,
                        SpatialSettings = mode == ParticleTopologyMode.Spatial
                            ? draft.SpatialSettings ?? CpuTopologySpatialSettings.Default : null,
                        ShortestPathSettings = mode == ParticleTopologyMode.ShortestPath
                            ? draft.ShortestPathSettings ?? CpuTopologyShortestPathSettings.Default : null,
                        NeighborPropagationSettings = mode == ParticleTopologyMode.NeighborPropagation
                            ? draft.NeighborPropagationSettings ?? CpuTopologyNeighborPropagationSettings.Default : null
                    }));
                }
                else if (HasCpuRibbonDiagnostic && ParticleTopology.Read(node.Parameters) is { } current)
                {
                    if (value == 4)
                    {
                        og.SetParticleTopology(node, ParticleTopology.Encode(new ParticleTopologySettings(
                            ParticleTopology.NeighborPropagationVersion, ParticleTopologyMode.NeighborPropagation, current.Ribbon, current.Width)
                        {
                            TopologyId = current.TopologyId,
                            TopologyName = current.TopologyName,
                            NeighborPropagationSettings = current.NeighborPropagationSettings ?? CpuTopologyNeighborPropagationSettings.Default
                        }));
                    }
                    else if (value == 3)
                    {
                        og.SetParticleTopology(node, ParticleTopology.Encode(new ParticleTopologySettings(
                            ParticleTopology.ShortestPathVersion, ParticleTopologyMode.ShortestPath, current.Ribbon, current.Width)
                        {
                            TopologyId = current.TopologyId,
                            TopologyName = current.TopologyName,
                            ShortestPathSettings = current.ShortestPathSettings ?? CpuTopologyShortestPathSettings.Default
                        }));
                    }
                    else if (value == 2)
                    {
                        og.SetParticleTopology(node, ParticleTopology.Encode(new ParticleTopologySettings(
                            ParticleTopology.SpatialVersion, ParticleTopologyMode.Spatial, current.Ribbon, current.Width)
                        {
                            TopologyId = current.TopologyId,
                            TopologyName = current.TopologyName,
                            SpatialSettings = current.SpatialSettings ?? CpuTopologySpatialSettings.Default
                        }));
                    }
                    else if (value == 1)
                    {
                        if (current.Version is ParticleTopology.SpatialVersion or ParticleTopology.ShortestPathVersion or ParticleTopology.NeighborPropagationVersion)
                            og.SetParticleTopology(node, ParticleTopology.Encode(new ParticleTopologySettings(
                                ParticleTopology.TrailVersion, ParticleTopologyMode.Trail, current.Ribbon, current.Width)
                            {
                                TopologyId = current.TopologyId,
                                TopologyName = current.TopologyName,
                                TrailSettings = CpuRibbonTrailSettings.Default
                            }));
                        else
                            og.SetCpuRibbonTrail(node, CpuRibbonTrailSettings.Default);
                    }
                    else
                    {
                        if (current.Version is ParticleTopology.SpatialVersion or ParticleTopology.ShortestPathVersion or ParticleTopology.NeighborPropagationVersion)
                            og.SetParticleTopology(node, ParticleTopology.Encode(new ParticleTopologySettings(
                                ParticleTopology.DiagnosticVersion, ParticleTopologyMode.SequentialDiagnostic, current.Ribbon, current.Width)
                            {
                                TopologyId = current.TopologyId,
                                TopologyName = current.TopologyName
                            }));
                        else
                            og.SetCpuRibbonTrail(node, null);
                    }
                }
                else if (HasGpuRibbonDiagnostic && value is 0 or 1)
                {
                    var capacity = GpuParticleEditorService.ReadState(node).Program.Capacity;
                    GpuParticleEditorService.SetRibbonTrail(og, node.Id, value == 1 ? new((int)capacity, 8, 0.1) : null);
                }
                OnPropertyChanged(nameof(SelectedTopologyTypeIndex));
                OnPropertyChanged(nameof(HasCpuSpatialTopology));
                OnPropertyChanged(nameof(CpuSpatialRadius));
                OnPropertyChanged(nameof(CpuSpatialMaxNeighbors));
                OnPropertyChanged(nameof(CpuSpatialBudget));
                OnPropertyChanged(nameof(HasCpuShortestPathTopology));
                OnPropertyChanged(nameof(CpuShortestPathRadius));
                OnPropertyChanged(nameof(CpuShortestPathMaxNeighbors));
                OnPropertyChanged(nameof(CpuShortestPathBudget));
                OnPropertyChanged(nameof(CpuShortestPathMaxDistance));
                OnPropertyChanged(nameof(CpuShortestPathMetricIndex));
                OnPropertyChanged(nameof(CpuShortestPathFalloffIndex));
                OnPropertyChanged(nameof(HasCpuNeighborPropagationTopology));
                NotifyNeighborPropagationChanged();
            }
            catch (Exception ex) when (ex is InvalidDataException or InvalidOperationException or ArgumentException)
            {
                _graph.ReportStatus(ex.Message);
            }
        }
    }
    public bool HasCpuSpatialTopology => ShowCpuRibbonDiagnostic &&
        ParticleTopology.Read(_node!.Parameters)?.Topology == ParticleTopologyMode.Spatial;
    public string CpuSpatialRadius
    {
        get => (CpuSpatial()?.Radius ?? CpuTopologySpatialSettings.Default.Radius).ToString("0.###", CultureInfo.InvariantCulture);
        set => EditCpuSpatial(value, (s, n) => s with { Radius = n }, false);
    }
    public string CpuSpatialMaxNeighbors
    {
        get => (CpuSpatial()?.MaxNeighbors ?? CpuTopologySpatialSettings.Default.MaxNeighbors).ToString(CultureInfo.InvariantCulture);
        set => EditCpuSpatial(value, (s, n) => s with { MaxNeighbors = checked((int)n) }, true);
    }
    public string CpuSpatialBudget
    {
        get => (CpuSpatial()?.Budget ?? CpuTopologySpatialSettings.Default.Budget).ToString(CultureInfo.InvariantCulture);
        set => EditCpuSpatial(value, (s, n) => s with { Budget = checked((int)n) }, true);
    }
    private CpuTopologySpatialSettings? CpuSpatial() =>
        HasCpuSpatialTopology && _node is { } node ? ParticleTopology.Read(node.Parameters)?.SpatialSettings : null;
    private void EditCpuSpatial(string text, Func<CpuTopologySpatialSettings, double, CpuTopologySpatialSettings> update, bool integer)
    {
        if (!CanEditTopologyType || _node is not { } node ||
            ParticleTopology.Read(node.Parameters) is not { Topology: ParticleTopologyMode.Spatial } current)
            return;
        var baseSettings = current.SpatialSettings ?? CpuTopologySpatialSettings.Default;
        var parsed = integer
            ? (int.TryParse(text, NumberStyles.Integer, CultureInfo.InvariantCulture, out var i) ? (double?)i : null)
            : (double.TryParse(text, NumberStyles.Float, CultureInfo.InvariantCulture, out var d) ? d : null);
        if (parsed is not { } num)
        {
            _graph.ReportStatus("Invalid Spatial topology parameter.");
            OnPropertyChanged(nameof(CpuSpatialRadius));
            OnPropertyChanged(nameof(CpuSpatialMaxNeighbors));
            OnPropertyChanged(nameof(CpuSpatialBudget));
            return;
        }
        try
        {
            var next = update(baseSettings, num);
            CpuTopologySpatialSettings.Validate(next);
            TopologyOwnerGraph().SetParticleTopology(node, ParticleTopology.Encode(current with { SpatialSettings = next }));
        }
        catch (Exception ex) when (ex is InvalidDataException or InvalidOperationException or ArgumentException)
        {
            _graph.ReportStatus(ex.Message);
        }
        OnPropertyChanged(nameof(CpuSpatialRadius));
        OnPropertyChanged(nameof(CpuSpatialMaxNeighbors));
        OnPropertyChanged(nameof(CpuSpatialBudget));
    }
    public bool HasCpuShortestPathTopology => ShowCpuRibbonDiagnostic &&
        ParticleTopology.Read(_node!.Parameters)?.Topology == ParticleTopologyMode.ShortestPath;
    public IReadOnlyList<string> ShortestPathMetricOptions { get; } = ["Hops", "Weighted"];
    public IReadOnlyList<string> ShortestPathFalloffOptions { get; } = ["Linear", "Smoothstep", "Constant"];
    public string CpuShortestPathRadius
    {
        get => (CpuShortestPath()?.Radius ?? CpuTopologyShortestPathSettings.Default.Radius).ToString("0.###", CultureInfo.InvariantCulture);
        set => EditCpuShortestPath(value, (s, n) => s with { Radius = n }, false);
    }
    public string CpuShortestPathMaxNeighbors
    {
        get => (CpuShortestPath()?.MaxNeighbors ?? CpuTopologyShortestPathSettings.Default.MaxNeighbors).ToString(CultureInfo.InvariantCulture);
        set => EditCpuShortestPath(value, (s, n) => s with { MaxNeighbors = checked((int)n) }, true);
    }
    public string CpuShortestPathBudget
    {
        get => (CpuShortestPath()?.Budget ?? CpuTopologyShortestPathSettings.Default.Budget).ToString(CultureInfo.InvariantCulture);
        set => EditCpuShortestPath(value, (s, n) => s with { Budget = checked((int)n) }, true);
    }
    public string CpuShortestPathMaxDistance
    {
        get => (CpuShortestPath()?.MaxDistance ?? CpuTopologyShortestPathSettings.Default.MaxDistance).ToString("0.###", CultureInfo.InvariantCulture);
        set => EditCpuShortestPath(value, (s, n) => s with { MaxDistance = n }, false);
    }
    public int CpuShortestPathMetricIndex
    {
        get => CpuShortestPath()?.Metric ?? CpuTopologyShortestPathSettings.Default.Metric;
        set
        {
            if (value is < 0 or > 1) return;
            EditCpuShortestPath(value.ToString(CultureInfo.InvariantCulture), (s, n) => s with { Metric = (int)n }, true);
        }
    }
    public int CpuShortestPathFalloffIndex
    {
        get => CpuShortestPath()?.Falloff ?? CpuTopologyShortestPathSettings.Default.Falloff;
        set
        {
            if (value is < 0 or > 2) return;
            EditCpuShortestPath(value.ToString(CultureInfo.InvariantCulture), (s, n) => s with { Falloff = (int)n }, true);
        }
    }
    private CpuTopologyShortestPathSettings? CpuShortestPath() =>
        HasCpuShortestPathTopology && _node is { } node ? ParticleTopology.Read(node.Parameters)?.ShortestPathSettings : null;
    private void EditCpuShortestPath(string text, Func<CpuTopologyShortestPathSettings, double, CpuTopologyShortestPathSettings> update, bool integer)
    {
        if (!CanEditTopologyType || _node is not { } node ||
            ParticleTopology.Read(node.Parameters) is not { Topology: ParticleTopologyMode.ShortestPath } current)
            return;
        var baseSettings = current.ShortestPathSettings ?? CpuTopologyShortestPathSettings.Default;
        var parsed = integer
            ? (int.TryParse(text, NumberStyles.Integer, CultureInfo.InvariantCulture, out var i) ? (double?)i : null)
            : (double.TryParse(text, NumberStyles.Float, CultureInfo.InvariantCulture, out var d) ? d : null);
        if (parsed is not { } num)
        {
            _graph.ReportStatus("Invalid ShortestPath topology parameter.");
            NotifyShortestPathChanged();
            return;
        }
        try
        {
            var next = update(baseSettings, num);
            CpuTopologyShortestPathSettings.Validate(next);
            TopologyOwnerGraph().SetParticleTopology(node, ParticleTopology.Encode(current with { ShortestPathSettings = next }));
        }
        catch (Exception ex) when (ex is InvalidDataException or InvalidOperationException or ArgumentException)
        {
            _graph.ReportStatus(ex.Message);
        }
        NotifyShortestPathChanged();
    }
    private void NotifyShortestPathChanged()
    {
        OnPropertyChanged(nameof(CpuShortestPathRadius));
        OnPropertyChanged(nameof(CpuShortestPathMaxNeighbors));
        OnPropertyChanged(nameof(CpuShortestPathBudget));
        OnPropertyChanged(nameof(CpuShortestPathMaxDistance));
        OnPropertyChanged(nameof(CpuShortestPathMetricIndex));
        OnPropertyChanged(nameof(CpuShortestPathFalloffIndex));
    }
    public bool HasCpuNeighborPropagationTopology => ShowCpuRibbonDiagnostic &&
        ParticleTopology.Read(_node!.Parameters)?.Topology == ParticleTopologyMode.NeighborPropagation;
    public IReadOnlyList<string> NeighborPropagationAggregateOptions { get; } = ["Sum", "Average", "Minimum", "Maximum"];
    public string CpuNeighborPropRadius
    {
        get => (CpuNeighborProp()?.Radius ?? CpuTopologyNeighborPropagationSettings.Default.Radius).ToString("0.###", CultureInfo.InvariantCulture);
        set => EditCpuNeighborProp(value, (s, n) => s with { Radius = n }, false);
    }
    public string CpuNeighborPropMaxNeighbors
    {
        get => (CpuNeighborProp()?.MaxNeighbors ?? CpuTopologyNeighborPropagationSettings.Default.MaxNeighbors).ToString(CultureInfo.InvariantCulture);
        set => EditCpuNeighborProp(value, (s, n) => s with { MaxNeighbors = checked((int)n) }, true);
    }
    public string CpuNeighborPropBudget
    {
        get => (CpuNeighborProp()?.Budget ?? CpuTopologyNeighborPropagationSettings.Default.Budget).ToString(CultureInfo.InvariantCulture);
        set => EditCpuNeighborProp(value, (s, n) => s with { Budget = checked((int)n) }, true);
    }
    public int CpuNeighborPropAggregateIndex
    {
        get => CpuNeighborProp()?.Aggregate ?? CpuTopologyNeighborPropagationSettings.Default.Aggregate;
        set
        {
            if (value is < 0 or > 3) return;
            EditCpuNeighborProp(value.ToString(CultureInfo.InvariantCulture), (s, n) => s with { Aggregate = (int)n }, true);
        }
    }
    public bool CpuNeighborPropIncludeSelf
    {
        get => CpuNeighborProp()?.IncludeSelf ?? CpuTopologyNeighborPropagationSettings.Default.IncludeSelf;
        set => EditCpuNeighborProp(value ? "1" : "0", (s, n) => s with { IncludeSelf = n != 0 }, true);
    }
    public string CpuNeighborPropPasses
    {
        get => (CpuNeighborProp()?.Passes ?? CpuTopologyNeighborPropagationSettings.Default.Passes).ToString(CultureInfo.InvariantCulture);
        set => EditCpuNeighborProp(value, (s, n) => s with { Passes = checked((int)n) }, true);
    }
    public string CpuNeighborPropBlendWeight
    {
        get => (CpuNeighborProp()?.BlendWeight ?? CpuTopologyNeighborPropagationSettings.Default.BlendWeight).ToString("0.###", CultureInfo.InvariantCulture);
        set => EditCpuNeighborProp(value, (s, n) => s with { BlendWeight = n }, false);
    }
    private CpuTopologyNeighborPropagationSettings? CpuNeighborProp() =>
        HasCpuNeighborPropagationTopology && _node is { } node ? ParticleTopology.Read(node.Parameters)?.NeighborPropagationSettings : null;
    private void EditCpuNeighborProp(string text, Func<CpuTopologyNeighborPropagationSettings, double, CpuTopologyNeighborPropagationSettings> update, bool integer)
    {
        if (!CanEditTopologyType || _node is not { } node ||
            ParticleTopology.Read(node.Parameters) is not { Topology: ParticleTopologyMode.NeighborPropagation } current)
            return;
        var baseSettings = current.NeighborPropagationSettings ?? CpuTopologyNeighborPropagationSettings.Default;
        var parsed = integer
            ? (int.TryParse(text, NumberStyles.Integer, CultureInfo.InvariantCulture, out var i) ? (double?)i : null)
            : (double.TryParse(text, NumberStyles.Float, CultureInfo.InvariantCulture, out var d) ? d : null);
        if (parsed is not { } num)
        {
            _graph.ReportStatus("Invalid NeighborPropagation topology parameter.");
            NotifyNeighborPropagationChanged();
            return;
        }
        try
        {
            var next = update(baseSettings, num);
            CpuTopologyNeighborPropagationSettings.Validate(next);
            TopologyOwnerGraph().SetParticleTopology(node, ParticleTopology.Encode(current with { NeighborPropagationSettings = next }));
        }
        catch (Exception ex) when (ex is InvalidDataException or InvalidOperationException or ArgumentException)
        {
            _graph.ReportStatus(ex.Message);
        }
        NotifyNeighborPropagationChanged();
    }
    private void NotifyNeighborPropagationChanged()
    {
        OnPropertyChanged(nameof(CpuNeighborPropRadius));
        OnPropertyChanged(nameof(CpuNeighborPropMaxNeighbors));
        OnPropertyChanged(nameof(CpuNeighborPropBudget));
        OnPropertyChanged(nameof(CpuNeighborPropAggregateIndex));
        OnPropertyChanged(nameof(CpuNeighborPropIncludeSelf));
        OnPropertyChanged(nameof(CpuNeighborPropPasses));
        OnPropertyChanged(nameof(CpuNeighborPropBlendWeight));
    }
    public IReadOnlyList<string> RibbonModeOptions { get; } =
    [
        LocalizationService.Shared.Get("Particle.RibbonModeSingle"),
        LocalizationService.Shared.Get("Particle.RibbonModeCross")
    ];
    public int SelectedRibbonModeIndex
    {
        get => IsCrossRibbon ? 1 : 0;
        set
        {
            if (value is not (0 or 1) || value == SelectedRibbonModeIndex) return;
            if (ChangeRibbonModeCommand.CanExecute(null)) ChangeRibbonModeCommand.Execute(null);
            OnPropertyChanged(nameof(SelectedRibbonModeIndex));
        }
    }
    public bool HasRibbonDiagnostic => HasCpuRibbonDiagnostic || HasGpuRibbonDiagnostic;
    public ICommand? ExportRibbonDiagnosticCommand { get; }
    public ICommand? ExportRibbonMaterialCommand { get; }
    public ICommand? ExportGpuSpawnableRibbonCommand { get; }
    public ICommand? ExportCpuRibbonEffectCommand { get; }
    public bool CanExportCpuRibbonEffect => CpuRibbonAuthoring.EffectExportAvailable;
    public bool ShowCpuRibbonEffectPending => HasCpuRibbonDiagnostic && !CanExportCpuRibbonEffect;
    public string CpuRibbonEffectHelp => LocalizationService.Shared.Get(!CanExportCpuRibbonEffect
        ? "SharedRibbon.EffectPending" : CpuRibbonAuthoring.MixedExportAvailable
            ? "SharedRibbon.MixedHelp" : "SharedRibbon.EffectHelp");
    public bool ShowRootRibbonColorTest => _graph.IsRootGraph;
    public bool ShowRootRibbonSelectionHint => ShowRootRibbonColorTest && !CanExportRibbonDiagnostic &&
        !HasSharedCpuRibbon &&
        !(ShowGpuRibbonDiagnostic && HasGpuRibbonDiagnostic &&
          GpuParticleEditorService.ReadState(_node!).Program.SharedTopology is not null);
    public bool ShowSpawnableRibbonMaterialExport => _graph.IsSpawnableOnlyGraph && HasCpuRibbonDiagnostic;
    public bool ShowGpuSpawnableRibbonExport => _graph.IsRibbonAuthoringScope && HasGpuRibbonDiagnostic;
    public bool CanExportSpawnableRibbonMaterial => ShowSpawnableRibbonMaterialExport &&
        (!HasSharedCpuRibbon || CpuParticleSchema.SpawnableSharedRendererExportAvailable) &&
        ExportRibbonMaterialCommand is not null && _graph.SelectedNodes.Count == 1 && ReferenceEquals(_graph.SelectedNode, _node);
    public bool CanExportRibbonDiagnostic => ExportRibbonDiagnosticCommand is not null && HasRibbonDiagnostic &&
        _graph.IsRootGraph && _graph.SelectedNodes.Count == 1 && ReferenceEquals(_graph.SelectedNode, _node) &&
        !HasSharedCpuRibbon &&
        (!ShowGpuRibbonDiagnostic || GpuParticleEditorService.ReadState(_node!).Program.SharedTopology is null);
    public string RibbonTopologyStatus => LocalizationService.Shared.Get(
        HasCpuRibbonTrail || HasGpuRibbonTrail ? "Particle.RibbonTopology.Trail" : "Particle.RibbonTopology.Chain");
    public string RibbonDiagnosticTitle => LocalizationService.Shared.Get(!_graph.IsRootGraph
        ? "SpawnableRibbon.Title" : ShowGpuRibbonDiagnostic ? "Gpu.Diagnostic.AuthorTitle" : "Cpu.Diagnostic.AuthorTitle");
    public string RibbonDiagnosticHelp => LocalizationService.Shared.Get(ShowGpuRibbonDiagnostic && HasGpuRibbonDiagnostic &&
        GpuParticleEditorService.ReadState(_node!).Program.SharedTopology is not null ? "Gpu.SharedSpritePending" : !_graph.IsRootGraph
        ? ShowGpuRibbonDiagnostic ? "SpawnableRibbon.GpuHelp" : "SpawnableRibbon.CpuHelp"
        : ShowGpuRibbonDiagnostic ? "Gpu.Diagnostic.AuthorHelp" : "Cpu.Diagnostic.AuthorHelp");
    public string RibbonDiagnosticEnabled => LocalizationService.Shared.Get(!_graph.IsRootGraph
        ? "SpawnableRibbon.Enabled" : ShowGpuRibbonDiagnostic ? "Gpu.Diagnostic.Enabled" : "Cpu.Diagnostic.Enabled");
    public string RibbonDiagnosticAction => ShowGpuRibbonDiagnostic
        ? LocalizationService.Shared.Get("Gpu.Diagnostic.Enable") : CpuRibbonDiagnosticAction;
    public bool ShowRibbonDiagnosticAction => !ShowGpuRibbonDiagnostic || !HasGpuRibbonDiagnostic;
    public bool ShowRibbonDiagnosticLocked => ShowRibbonDiagnosticAction && !CanChangeRibbonDiagnostic;
    public bool CanChangeRibbonDiagnostic => ShowGpuRibbonDiagnostic ? CanEnableGpuRibbonDiagnostic : CanChangeCpuRibbonDiagnostic;
    public string RibbonDiagnosticLocked => LocalizationService.Shared.Get(HasSharedCpuRibbon
        ? "SharedRibbon.TopologyLocked" : !_graph.IsRootGraph
        ? "SpawnableRibbon.Locked" : ShowGpuRibbonDiagnostic ? "Gpu.Diagnostic.Locked" : "Cpu.Diagnostic.Locked");
    public IRelayCommand ChangeRibbonDiagnosticCommand { get; }
    public bool CanChangeRibbonMode
    {
        get
        {
            var og = TopologyOwnerGraph();
            return HasRibbonDiagnostic &&
                (ShowGpuRibbonDiagnostic ? og.IsRootGraph || og.ContainingSpawnable is not null : og.IsRibbonAuthoringScope) &&
                _node is not null && og.Nodes.Contains(_node) && !og.IsReadOnly && !_node.IsLocked &&
                !_node.IsParameterLocked(ShowGpuRibbonDiagnostic ? GpuParticleEditorService.ParameterId : ParticleTopology.ParameterId);
        }
    }
    public bool IsCrossRibbon => _node is not null && (ShowGpuRibbonDiagnostic
        ? GpuParticleEditorService.ReadState(_node).RibbonMode == "Cross"
        : HasCpuRibbonDiagnostic && ParticleTopology.Read(_node.Parameters)?.Ribbon == ParticleRibbonMode.Cross);
    public string RibbonModeStatus => LocalizationService.Shared.Get(IsCrossRibbon ? "Particle.RibbonModeCross" : "Particle.RibbonModeSingle");
    public string RibbonModeAction => LocalizationService.Shared.Get(IsCrossRibbon ? "Particle.RibbonModeUseSingle" : "Particle.RibbonModeUseCross");
    public IRelayCommand ChangeRibbonModeCommand { get; }
    public bool HasCpuRibbonTrail => HasCpuRibbonDiagnostic &&
        ParticleTopology.Read(_node!.Parameters) is { Version: ParticleTopology.TrailVersion };
    public string CpuTrailAction => LocalizationService.Shared.Get(HasCpuRibbonTrail ? "Cpu.Trail.UseChain" : "Cpu.Trail.UseTrail");
    public string CpuTrailMaxParticles
    {
        get => (CpuTrail()?.MaxParticles ?? CpuRibbonTrailSettings.Default.MaxParticles).ToString(CultureInfo.InvariantCulture);
        set => EditCpuTrail(value, (trail, number) => trail with { MaxParticles = checked((int)number) }, true);
    }
    public string CpuTrailMaxPoints
    {
        get => (CpuTrail()?.MaxPoints ?? CpuRibbonTrailSettings.Default.MaxPoints).ToString(CultureInfo.InvariantCulture);
        set => EditCpuTrail(value, (trail, number) => trail with { MaxPoints = checked((int)number) }, true);
    }
    public string CpuTrailMinDistance
    {
        get => GpuWidthNumber(CpuTrail()?.MinDistance ?? CpuRibbonTrailSettings.Default.MinDistance);
        set => EditCpuTrail(value, (trail, number) => trail with { MinDistance = number }, false);
    }
    public IRelayCommand ToggleCpuRibbonTrailCommand { get; }
    public bool HasGpuRibbonTrail => HasGpuRibbonDiagnostic && _node is { } node &&
        GpuParticleEditorService.ReadState(node).RibbonTrail is not null;
    public bool CanChangeGpuRibbonTrail => ShowGpuRibbonDiagnostic && CanChangeRibbonMode &&
        _node is { } node && (HasGpuRibbonTrail || GpuParticleEditorService.ReadState(node).Program.Capacity <= 1_000_000);
    public bool ShowGpuTrailCapacityWarning => HasGpuRibbonDiagnostic && !HasGpuRibbonTrail &&
        _node is { } node && GpuParticleEditorService.ReadState(node).Program.Capacity > 1_000_000;
    public string GpuTrailAction => LocalizationService.Shared.Get(HasGpuRibbonTrail ? "Gpu.Trail.UseChain" : "Gpu.Trail.UseTrail");
    public string GpuTrailCapacity => _node is { } node && ShowGpuRibbonDiagnostic
        ? GpuParticleEditorService.ReadState(node).Program.Capacity.ToString(CultureInfo.InvariantCulture) : "";
    public string GpuTrailMaxPoints
    {
        get => (GpuTrail()?.MaxPoints ?? 8).ToString(CultureInfo.InvariantCulture);
        set => EditGpuTrail(value, (trail, number) => trail with { MaxPoints = checked((int)number) }, true);
    }
    public string GpuTrailMinDistance
    {
        get => GpuWidthNumber(GpuTrail()?.MinDistance ?? 0.1);
        set => EditGpuTrail(value, (trail, number) => trail with { MinDistance = number }, false);
    }
    public IRelayCommand ToggleGpuRibbonTrailCommand { get; }
    private GraphNodeViewModel? CpuRibbonWidthOwner() => ShowCpuRendererRibbonMode ? CpuRendererOwner().Node : _node;
    public bool ShowCpuRibbonWidth => ShowCpuRendererRibbonMode || HasCpuRibbonDiagnostic;
    public bool CanEditCpuRibbonWidth => ShowCpuRibbonWidth &&
        (ShowCpuRendererRibbonMode ? CanEditCpuRendererRibbonMode : CanChangeCpuRibbonDiagnostic);
    public bool ShowRibbonWidthCard => ShowCpuRibbonWidth || ShowGpuRibbonWidth;
    public ObservableCollection<CpuRibbonWidthKeyViewModel> CpuRibbonWidthKeys { get; } = [];
    public string CpuRibbonWidthScale
    {
        get => (ParticleTopology.Read(CpuRibbonWidthOwner()?.Parameters)?.Width ?? 1).ToString("G17", CultureInfo.InvariantCulture);
        set
        {
            if (!double.TryParse(value, NumberStyles.Float, CultureInfo.InvariantCulture, out var width))
            {
                _graph.ReportStatus(LocalizationService.Shared.Get("Cpu.RibbonWidth.Invalid"));
                OnPropertyChanged(nameof(CpuRibbonWidthScale));
                return;
            }
            if (CpuRibbonWidthOwner() is not { } node || !CanEditCpuRibbonWidth) return;
            ApplyCpuRibbonWidth(node, width, ParticleTopology.Read(node.Parameters)?.WidthCurve);
        }
    }
    public IRelayCommand AddCpuRibbonWidthKeyCommand { get; }
    public bool CanAddCpuRibbonWidthKey => CanEditCpuRibbonWidth && CpuRibbonWidthKeys.Count < CpuRibbonWidthProfile.MaximumKeys;
    public bool HasCpuRibbonWidthProfile => ShowCpuRibbonWidth && CpuRibbonWidthOwner() is { } node &&
        ParticleTopology.Read(node.Parameters)?.WidthCurve is not null;
    public bool HasCpuRibbonWave => ShowCpuRibbonWidth && CpuRibbonWidthOwner() is { } node &&
        ParticleTopology.Read(node.Parameters)?.WidthWave is not null;
    public string CpuWaveAction => LocalizationService.Shared.Get(HasCpuRibbonWave ? "Cpu.RibbonWidth.DisableWave" : "Cpu.RibbonWidth.EnableWave");
    public string CpuWaveAmplitude
    {
        get => GpuWidthNumber(CpuParticleWave()?.Amplitude ?? 0.5);
        set => EditCpuWaveNumber(value, (wave, number) => wave with { Amplitude = number });
    }
    public string CpuWaveDistanceCycles
    {
        get => GpuWidthNumber(CpuParticleWave()?.DistanceCycles ?? 1);
        set => EditCpuWaveNumber(value, (wave, number) => wave with { DistanceCycles = number });
    }
    public string CpuWaveCyclesPerSecond
    {
        get => GpuWidthNumber(CpuParticleWave()?.CyclesPerSecond ?? 1);
        set => EditCpuWaveNumber(value, (wave, number) => wave with { CyclesPerSecond = number });
    }
    public string CpuWavePhaseCycles
    {
        get => GpuWidthNumber(CpuParticleWave()?.PhaseCycles ?? 0);
        set => EditCpuWaveNumber(value, (wave, number) => wave with { PhaseCycles = number });
    }
    public IRelayCommand ToggleCpuRibbonWaveCommand { get; }
    public IRelayCommand RemoveCpuRibbonWidthProfileCommand { get; }
    public bool ShowGpuRibbonWidth => HasGpuRibbonDiagnostic;
    public bool CanEditGpuRibbonWidth => ShowGpuRibbonWidth && CanChangeRibbonMode;
    public ObservableCollection<CpuRibbonWidthKeyViewModel> GpuRibbonWidthKeys { get; } = [];
    public bool CanAddGpuRibbonWidthKey => CanEditGpuRibbonWidth && GpuRibbonWidthKeys.Count < 32;
    public bool HasGpuRibbonWidthProfile => ShowGpuRibbonWidth && _node is { } node &&
        GpuParticleEditorService.ReadState(node).RibbonWidthProfile is not null;
    public bool HasGpuRibbonWave => ShowGpuRibbonWidth && _node is { } node &&
        GpuParticleEditorService.ReadState(node).RibbonWidthWave is not null;
    public string GpuRibbonWidthScale
    {
        get => GpuWidthNumber(GpuParticleWidth()?.WidthScale ?? 1);
        set => EditGpuWidthNumber(value, (profile, wave, number) => (profile with { WidthScale = number }, wave));
    }
    public string GpuWaveAmplitude
    {
        get => GpuWidthNumber(GpuParticleWave()?.Amplitude ?? 0.5);
        set => EditGpuWidthNumber(value, (profile, wave, number) => (profile, wave! with { Amplitude = number }), requireWave: true);
    }
    public string GpuWaveDistanceCycles
    {
        get => GpuWidthNumber(GpuParticleWave()?.DistanceCycles ?? 1);
        set => EditGpuWidthNumber(value, (profile, wave, number) => (profile, wave! with { DistanceCycles = number }), requireWave: true);
    }
    public string GpuWaveCyclesPerSecond
    {
        get => GpuWidthNumber(GpuParticleWave()?.CyclesPerSecond ?? 1);
        set => EditGpuWidthNumber(value, (profile, wave, number) => (profile, wave! with { CyclesPerSecond = number }), requireWave: true);
    }
    public string GpuWavePhaseCycles
    {
        get => GpuWidthNumber(GpuParticleWave()?.PhaseCycles ?? 0);
        set => EditGpuWidthNumber(value, (profile, wave, number) => (profile, wave! with { PhaseCycles = number }), requireWave: true);
    }
    public string GpuWaveAction => LocalizationService.Shared.Get(HasGpuRibbonWave ? "Gpu.RibbonWidth.DisableWave" : "Gpu.RibbonWidth.EnableWave");
    public IRelayCommand AddGpuRibbonWidthKeyCommand { get; }
    public IRelayCommand ToggleGpuRibbonWaveCommand { get; }
    public IRelayCommand RemoveGpuRibbonWidthProfileCommand { get; }
    public bool CanRemoveUnsupportedParticleTopology => HasUnsupportedParticleTopology &&
        _node is not null && _graph.Nodes.Contains(_node) && !_graph.IsReadOnly &&
        !_node.IsLocked && !_node.IsParameterLocked(ParticleTopology.ParameterId);
    public string RemoveUnsupportedParticleTopologyHint => LocalizationService.Shared.Get(
        CanRemoveUnsupportedParticleTopology ? "Particle.TopologyRemoveHelp" : "Particle.TopologyRemoveUnavailable");
    public IRelayCommand RemoveUnsupportedParticleTopologyCommand { get; }
    public bool ShowRootEffectSettings => _graph.IsRootGraph && !HasInspectorTarget;
    public bool CanEditRootWarmup => ShowRootEffectSettings && !_graph.IsReadOnly;
    public string RootWarmupTime
    {
        get => _graph.WarmupTime.ToString("0.###", CultureInfo.InvariantCulture);
        set
        {
            if (!CanEditRootWarmup) return;
            if (!double.TryParse(value, NumberStyles.Float, CultureInfo.InvariantCulture, out var parsed))
            {
                _graph.ReportStatus("Warmup time must be a valid number (0..600).");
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
                _graph.ReportStatus("Warmup FPS must be an integer (1..240).");
                OnPropertyChanged(nameof(RootWarmupFps));
                return;
            }
            try { _graph.SetRootWarmup(_graph.WarmupTime, parsed); }
            catch (InvalidDataException ex) { _graph.ReportStatus(ex.Message); }
            OnPropertyChanged(nameof(RootWarmupFps));
            OnPropertyChanged(nameof(RootWarmupSummary));
        }
    }
    public string RootWarmupSummary => WarmupSettings.FormatSummary(_graph.WarmupTime, _graph.WarmupFps);
    public IRelayCommand<string> SetRootWarmupFpsCommand { get; }

    public bool ShowSpawnableWarmupSettings => _node is not null && _node.Definition.Kind == GraphNodeKind.SpawnableGroup;
    public bool CanEditSpawnableWarmup => ShowSpawnableWarmupSettings && !_graph.IsReadOnly && !_node!.IsLocked;
    public string SpawnableWarmupTime
    {
        get => (_node?.ChildGraph?.WarmupTime ?? 0).ToString("0.###", CultureInfo.InvariantCulture);
        set
        {
            if (!CanEditSpawnableWarmup || _node is not { } node) return;
            if (!double.TryParse(value, NumberStyles.Float, CultureInfo.InvariantCulture, out var parsed))
            {
                _graph.ReportStatus("Warmup time must be a valid number (0..600).");
                OnPropertyChanged(nameof(SpawnableWarmupTime));
                return;
            }
            try { _graph.SetSpawnableWarmup(node, parsed, node.ChildGraph?.WarmupFps ?? WarmupSettings.DefaultFps); }
            catch (InvalidDataException ex) { _graph.ReportStatus(ex.Message); }
            OnPropertyChanged(nameof(SpawnableWarmupTime));
            OnPropertyChanged(nameof(SpawnableWarmupSummary));
        }
    }
    public string SpawnableWarmupFps
    {
        get => (_node?.ChildGraph?.WarmupFps ?? WarmupSettings.DefaultFps).ToString(CultureInfo.InvariantCulture);
        set
        {
            if (!CanEditSpawnableWarmup || _node is not { } node) return;
            if (!int.TryParse(value, NumberStyles.Integer, CultureInfo.InvariantCulture, out var parsed))
            {
                _graph.ReportStatus("Warmup FPS must be an integer (1..240).");
                OnPropertyChanged(nameof(SpawnableWarmupFps));
                return;
            }
            try { _graph.SetSpawnableWarmup(node, node.ChildGraph?.WarmupTime ?? 0, parsed); }
            catch (InvalidDataException ex) { _graph.ReportStatus(ex.Message); }
            OnPropertyChanged(nameof(SpawnableWarmupFps));
            OnPropertyChanged(nameof(SpawnableWarmupSummary));
        }
    }
    public string SpawnableWarmupSummary => WarmupSettings.FormatSummary(
        _node?.ChildGraph?.WarmupTime ?? 0,
        _node?.ChildGraph?.WarmupFps ?? WarmupSettings.DefaultFps);
    public IRelayCommand<string> SetSpawnableWarmupFpsCommand { get; }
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
    public bool IsInspectingContainingSpawnable =>
        _node is not null && ReferenceEquals(_node, _graph.ContainingSpawnable) && _graph.SelectedNode is null;
    public bool ShowSelectedConnections => !IsPinned && !IsInspectingContainingSpawnable && _graph.IncidentConnections.Count > 0;
    public string InspectorTitle => LocalizationService.Shared.Get(
        IsInspectingContainingSpawnable ? "Panels.ContainingSpawnable" : "Editor.SelectedNode");
    public string InspectorNodeName
    {
        get => _node?.Name ?? string.Empty;
        set { if (_node is not null && !IsInspectingContainingSpawnable) _node.Name = value; }
    }
    public string InspectorNodeType => _node is { } node
        ? LocalizationService.Shared.GetNodeLabel(node.Definition.DisplayNameKey, node.Definition.Name) : string.Empty;
    public bool CanManageGroup => IsGroup && !IsInspectingContainingSpawnable && !IsPinned;
    public bool IsStandardGroup => CurrentAsset?.Origin == GroupAssetOrigin.Standard;
    public bool IsProjectLinkedGroup => IsLinkedGroup && !IsStandardGroup;
    public bool CanCloneGroup => CanManageGroup && IsStandardGroup && _graph.GroupAssets?.HasLibraryDirectory == true;
    public bool CanConfigureGroupItems => HasExposedItems && !IsInspectingContainingSpawnable && !IsPinned;
    public ObservableCollection<NodeParameterEditorViewModel> Parameters { get; } = [];
    public IReadOnlyList<NodeParameterEditorViewModel> VisibleParameters =>
        Parameters.Where(parameter => !parameter.IsAdvanced || _node?.IsAdvancedExpanded == true || parameter.HasConnection).ToArray();
    public string GroupExposedDiagnostics => string.Join(Environment.NewLine,
        _unavailableExposedItems.Select(name => LocalizationService.Shared.Get("Panels.GroupExposedUnavailable", name)));
    public IRelayCommand SaveGroupCommand { get; }
    public IRelayCommand ToggleGroupLockCommand { get; }
    public IRelayCommand CloneGroupCommand { get; }
    public IRelayCommand UnlinkGroupCommand { get; }
    public IRelayCommand PublishCurvesCommand { get; }
    public bool CanPublishCurves => !IsPinned && _graph.CanPublishGroupCurves();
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
        AssetBrowserCoordinator? assetBrowser = null, ExecutionDebugPaneViewModel? debugger = null,
        ICommand? exportRibbonDiagnostic = null, ICommand? exportCpuSpriteTopology = null,
        ICommand? exportRibbonMaterial = null, ICommand? exportGpuSpawnableRibbon = null,
        ICommand? exportCpuRibbonEffect = null)
    {
        _activeGraph = activeGraph;
        _playback = playback;
        _assetBrowser = assetBrowser;
        _debugger = debugger;
        ExportRibbonDiagnosticCommand = exportRibbonDiagnostic;
        ExportRibbonMaterialCommand = exportRibbonMaterial;
        ExportGpuSpawnableRibbonCommand = exportGpuSpawnableRibbon;
        ExportCpuRibbonEffectCommand = exportCpuRibbonEffect;
        ExportCpuSpriteTopologyCommand = exportCpuSpriteTopology;
        _graph = activeGraph.Graph;
        ApplyCpuSpriteTopologyCommand = new RelayCommand(() =>
        {
            if (!CanEditCpuSpriteTopology || !_graph.IsRootGraph || _node is not { } node) return;
            var renderers = node.ChildGraph?.Nodes.Where(n => CpuParticleSchema.IsRenderer(n.Kind)).ToArray();
            if (renderers is not { Length: 1 } ||
                CpuParticleSchema.Name(renderers[0].Kind) != "CpuParticleSpriteDraw" ||
                SpriteDirection is < 0 or > 2 || SpriteAggregate is < 0 or > 3 ||
                SpriteEmpty is < 0 or > 2 || SpriteSelf is < 0 or > 1 ||
                !ulong.TryParse(SpriteBudget, NumberStyles.None, CultureInfo.InvariantCulture, out var budget) ||
                budget is < 1 or > 65792)
            {
                _graph.ReportStatus(LocalizationService.Shared.Get("Cpu.SpriteTopology.Invalid"));
                return;
            }
            try
            {
                _graph.SetCpuSpriteTopology(node, new(renderers[0].Id,
                    new[] { "Outgoing", "Incoming", "Either" }[SpriteDirection],
                    new[] { "Sum", "Average", "Minimum", "Maximum" }[SpriteAggregate],
                    new[] { "Error", "KeepInput", "Zero" }[SpriteEmpty], SpriteSelf == 1, budget));
            }
            catch (Exception ex) when (ex is InvalidOperationException or InvalidDataException or ArgumentException)
            { _graph.ReportStatus(LocalizationService.Shared.Get("Cpu.SpriteTopology.Invalid")); }
        });
        RemoveCpuSpriteTopologyCommand = new RelayCommand(() =>
        {
            if (!CanEditCpuSpriteTopology || _node is not { } node) return;
            try { _graph.SetCpuSpriteTopology(node, null); }
            catch (Exception ex) when (ex is InvalidOperationException or InvalidDataException or ArgumentException)
            { _graph.ReportStatus(LocalizationService.Shared.Get("Cpu.SpriteTopology.Invalid")); }
        });
        Parameters.CollectionChanged += (_, _) => OnPropertyChanged(nameof(VisibleParameters));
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
        PublishCurvesCommand = new RelayCommand(() => RunGroupAction(() => _graph.PublishGroupCurves()),
            () => CanPublishCurves);
        RemoveUnsupportedParticleTopologyCommand = new RelayCommand(() =>
        {
            if (CanRemoveUnsupportedParticleTopology && _node is { } node)
                _graph.SetParticleTopology(node, ParticleTopology.Encode(null));
        }, () => CanRemoveUnsupportedParticleTopology);
        ToggleCpuRibbonDiagnosticCommand = new RelayCommand(() =>
        {
            if (CanChangeCpuRibbonDiagnostic && _node is { } node)
                _graph.SetCpuRibbonDiagnostic(node, !HasCpuRibbonDiagnostic);
        }, () => CanChangeCpuRibbonDiagnostic);
        ChangeRibbonDiagnosticCommand = new RelayCommand(() =>
        {
            if (ShowCpuRibbonDiagnostic) ToggleCpuRibbonDiagnosticCommand.Execute(null);
            else if (CanEnableGpuRibbonDiagnostic && _node is { } node)
                try { GpuParticleEditorService.EnableRibbonDiagnostic(_graph, node.Id); }
                catch (Exception ex) when (ex is InvalidDataException or InvalidOperationException or
                                           ArgumentException or LibraGpu.Core.GpuValidationException)
                { _graph.ReportStatus(LocalizationService.Shared.Get("Gpu.Diagnostic.EnableFailed", ex.Message)); }
        }, () => CanChangeRibbonDiagnostic);
        ChangeRibbonModeCommand = new RelayCommand(() =>
        {
            if (!CanChangeRibbonMode || _node is not { } node) return;
            var og = TopologyOwnerGraph();
            try
            {
                if (ShowGpuRibbonDiagnostic)
                    GpuParticleEditorService.SetRibbonMode(og, node.Id, IsCrossRibbon ? "Single" : "Cross");
                else
                    og.SetCpuRibbonMode(node, IsCrossRibbon ? ParticleRibbonMode.Single : ParticleRibbonMode.Cross);
            }
            catch (Exception ex) when (ex is InvalidDataException or InvalidOperationException or ArgumentException)
            { _graph.ReportStatus(LocalizationService.Shared.Get("Particle.RibbonModeFailed", ex.Message)); }
        }, () => CanChangeRibbonMode);
        ToggleCpuRibbonTrailCommand = new RelayCommand(() =>
        {
            if (!CanChangeRibbonMode || _node is not { } node || !ShowCpuRibbonDiagnostic) return;
            try { TopologyOwnerGraph().SetCpuRibbonTrail(node, HasCpuRibbonTrail ? null : CpuRibbonTrailSettings.Default); }
            catch (Exception ex) when (ex is InvalidDataException or InvalidOperationException or ArgumentException)
            { _graph.ReportStatus(LocalizationService.Shared.Get("Cpu.Trail.Invalid")); }
        }, () => CanChangeRibbonMode && ShowCpuRibbonDiagnostic);
        ToggleGpuRibbonTrailCommand = new RelayCommand(() =>
        {
            if (!CanChangeGpuRibbonTrail || _node is not { } node) return;
            try
            {
                var capacity = GpuParticleEditorService.ReadState(node).Program.Capacity;
                GpuParticleEditorService.SetRibbonTrail(_graph, node.Id,
                    HasGpuRibbonTrail ? null : new((int)capacity, 8, 0.1));
            }
            catch (Exception ex) when (ex is InvalidDataException or InvalidOperationException or ArgumentException)
            { _graph.ReportStatus(LocalizationService.Shared.Get("Gpu.Trail.Invalid")); }
        }, () => CanChangeGpuRibbonTrail);
        AddCpuRibbonWidthKeyCommand = new RelayCommand(AddCpuRibbonWidthKey, () => CanAddCpuRibbonWidthKey);
        ToggleCpuRibbonWaveCommand = new RelayCommand(() =>
        {
            if (!CanEditCpuRibbonWidth || CpuRibbonWidthOwner() is not { } node) return;
            ApplyCpuRibbonWave(node, CpuParticleWave() is null ? new(0.5, 1, 1, 0) : null);
        }, () => CanEditCpuRibbonWidth);
        RemoveCpuRibbonWidthProfileCommand = new RelayCommand(() =>
        {
            if (!CanEditCpuRibbonWidth || CpuRibbonWidthOwner() is not { } node) return;
            try { TopologyOwnerGraph().RemoveCpuRibbonWidthProfile(node); }
            catch (Exception ex) when (ex is ArgumentException or InvalidOperationException or InvalidDataException)
            { _graph.ReportStatus(LocalizationService.Shared.Get("Cpu.RibbonWidth.Invalid")); }
        }, () => CanEditCpuRibbonWidth && HasCpuRibbonWidthProfile);
        AddGpuRibbonWidthKeyCommand = new RelayCommand(AddGpuRibbonWidthKey, () => CanAddGpuRibbonWidthKey);
        ToggleGpuRibbonWaveCommand = new RelayCommand(ToggleGpuRibbonWave, () => CanEditGpuRibbonWidth);
        RemoveGpuRibbonWidthProfileCommand = new RelayCommand(() =>
        {
            if (_node is { } node && CanEditGpuRibbonWidth) ApplyGpuRibbonWidth(node, null, null);
        }, () => CanEditGpuRibbonWidth && HasGpuRibbonWidthProfile);
        ToggleNodeLockCommand = new RelayCommand(() =>
        {
            if (_node is not null && CanToggleNodeLock)
                _graph.SetNodeLocked(_node, !IsNodeLocked);
        }, () => CanToggleNodeLock);
        SetRootWarmupFpsCommand = new RelayCommand<string>(fps =>
        {
            if (fps is not null) RootWarmupFps = fps;
        });
        SetSpawnableWarmupFpsCommand = new RelayCommand<string>(fps =>
        {
            if (fps is not null) SpawnableWarmupFps = fps;
        });
        _activeGraph.PropertyChanged += OnActiveGraphChanged;
        InspectorPluginService.Shared.DefaultsChanged += OnInspectorDefaultsChanged;
        InspectorPluginService.Shared.PropertyChanged += OnInspectorPluginServiceChanged;
        _graph.PropertyChanged += OnGraphChanged;
        _graph.Nodes.CollectionChanged += OnNodesChanged;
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
        if (e.PropertyName == nameof(ActiveGraphProvider.ActiveGpuInspector))
        {
            OnPropertyChanged(nameof(ActiveGpuInspector));
            OnPropertyChanged(nameof(HasGpuInspector));
            return;
        }
        if (e.PropertyName != nameof(ActiveGraphProvider.Graph)) return;
        _graph.PropertyChanged -= OnGraphChanged;
        _graph.Nodes.CollectionChanged -= OnNodesChanged;
        _graph.Connections.CollectionChanged -= OnConnectionsChanged;
        if (_graph.GroupAssets is { } previous) previous.Changed -= OnGroupAssetsChanged;
        _graph = _activeGraph.Graph;
        _pinnedNode = null;
        _graph.PropertyChanged += OnGraphChanged;
        _graph.Nodes.CollectionChanged += OnNodesChanged;
        _graph.Connections.CollectionChanged += OnConnectionsChanged;
        if (_graph.GroupAssets is { } current) current.Changed += OnGroupAssetsChanged;
        OnPropertyChanged(nameof(Graph));
        RefreshNode();
    }

    private void OnInspectorDefaultsChanged(object? sender, EventArgs e) => RefreshNode();

    private void OnInspectorPluginServiceChanged(object? sender, PropertyChangedEventArgs e)
    {
        if (e.PropertyName == nameof(InspectorPluginService.Status)) OnPropertyChanged(nameof(PluginStatus));
    }

    private void OnGraphChanged(object? sender, PropertyChangedEventArgs e)
    {
        if (e.PropertyName == nameof(GraphWorkspaceViewModel.InspectorNode) && !IsPinned) RefreshNode();
        if (e.PropertyName == nameof(GraphWorkspaceViewModel.SelectedNode))
        {
            OnPropertyChanged(nameof(CanExportRibbonDiagnostic));
            OnPropertyChanged(nameof(ShowRootRibbonSelectionHint));
            OnPropertyChanged(nameof(CanExportSpawnableRibbonMaterial));
            OnPropertyChanged(nameof(CanExportCpuSpriteTopology));
        }
        if (e.PropertyName is nameof(GraphWorkspaceViewModel.WarmupTime) or nameof(GraphWorkspaceViewModel.WarmupFps))
        {
            OnPropertyChanged(nameof(RootWarmupTime));
            OnPropertyChanged(nameof(RootWarmupFps));
            OnPropertyChanged(nameof(RootWarmupSummary));
        }
        if (e.PropertyName == nameof(GraphWorkspaceViewModel.IsRootGraph))
        {
            OnPropertyChanged(nameof(ShowRootEffectSettings));
            OnPropertyChanged(nameof(CanEditRootWarmup));
            OnPropertyChanged(nameof(ShowRootRibbonColorTest));
            OnPropertyChanged(nameof(ShowRootRibbonSelectionHint));
            RefreshNodeLockState();
        }
        if (e.PropertyName is nameof(GraphWorkspaceViewModel.IsRibbonAuthoringScope) or nameof(GraphWorkspaceViewModel.IsSpawnableOnlyGraph) or
            nameof(GraphWorkspaceViewModel.ContainingSpawnable))
            RefreshNodeLockState();
        if (e.PropertyName == nameof(GraphWorkspaceViewModel.IsReadOnly)) RefreshNodeLockState();
        if (e.PropertyName == nameof(GraphWorkspaceViewModel.SelectionCount))
        {
            OnPropertyChanged(nameof(CanPublishCurves));
            OnPropertyChanged(nameof(CanExportRibbonDiagnostic));
            OnPropertyChanged(nameof(ShowRootRibbonSelectionHint));
            OnPropertyChanged(nameof(CanExportSpawnableRibbonMaterial));
            OnPropertyChanged(nameof(CanExportCpuSpriteTopology));
            PublishCurvesCommand.NotifyCanExecuteChanged();
        }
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
            RefreshCpuSpriteTopology();
            OnPropertyChanged(nameof(HasUnsupportedParticleTopology));
        OnPropertyChanged(nameof(ShowCpuRendererTopology));
        OnPropertyChanged(nameof(CanEditCpuRendererTopology));
        RefreshCpuRendererTopologyOptions();
        OnPropertyChanged(nameof(SelectedCpuRendererTopologyIndex));
        OnPropertyChanged(nameof(ShowCpuRendererRibbonMode));
        OnPropertyChanged(nameof(CanEditCpuRendererRibbonMode));
        OnPropertyChanged(nameof(SelectedCpuRendererRibbonModeIndex));
        NotifyCpuRendererUvAndCurveProperties();
            RefreshCpuRibbonWidth();
            RefreshNodeLockState();
            foreach (var parameter in Parameters) parameter.Refresh();
        }
        if (e.PropertyName == nameof(GraphNodeViewModel.IsLocked)) RefreshNodeLockState();
        if (e.PropertyName == nameof(GraphNodeViewModel.GroupAsset)) RefreshGroupState();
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
        InspectorPluginService.Shared.RefreshLocalizedText();
        OnPropertyChanged(nameof(PluginStatus));
        OnPropertyChanged(nameof(GroupExposedDiagnostics));
        OnPropertyChanged(nameof(InspectorTitle));
        OnPropertyChanged(nameof(InspectorNodeType));
        OnPropertyChanged(nameof(InspectorPinHint));
        OnPropertyChanged(nameof(CpuRibbonEffectHelp));
        RefreshNodeLockState();
        RefreshGroupState();
    }

    private void RefreshNodeLockState()
    {
        OnPropertyChanged(nameof(CanEditCpuSpriteTopology));
        OnPropertyChanged(nameof(CanApplyCpuSpriteTopology));
        OnPropertyChanged(nameof(CanExportCpuSpriteTopology));
        OnPropertyChanged(nameof(IsNodeLocked));
        OnPropertyChanged(nameof(CanToggleNodeLock));
        OnPropertyChanged(nameof(NodeLockIcon));
        OnPropertyChanged(nameof(NodeLockHint));
        OnPropertyChanged(nameof(CanRemoveUnsupportedParticleTopology));
        OnPropertyChanged(nameof(RemoveUnsupportedParticleTopologyHint));
        RemoveUnsupportedParticleTopologyCommand.NotifyCanExecuteChanged();
        OnPropertyChanged(nameof(ShowCpuRibbonDiagnostic));
        OnPropertyChanged(nameof(HasCpuRibbonDiagnostic));
        OnPropertyChanged(nameof(ShowCpuRibbonEffectPending));
        OnPropertyChanged(nameof(CpuRibbonEffectHelp));
        OnPropertyChanged(nameof(CanChangeCpuRibbonDiagnostic));
        OnPropertyChanged(nameof(CpuRibbonDiagnosticAction));
        ToggleCpuRibbonDiagnosticCommand.NotifyCanExecuteChanged();
        OnPropertyChanged(nameof(ShowGpuRibbonDiagnostic));
        OnPropertyChanged(nameof(HasGpuRibbonDiagnostic));
        OnPropertyChanged(nameof(CanEnableGpuRibbonDiagnostic));
        OnPropertyChanged(nameof(ShowRibbonDiagnostic));
        OnPropertyChanged(nameof(HasRibbonDiagnostic));
        OnPropertyChanged(nameof(HasCpuTopologyDraft));
        OnPropertyChanged(nameof(HasCpuTopologySettings));
        OnPropertyChanged(nameof(HasTopologySettings));
        OnPropertyChanged(nameof(CanEditTopologyType));
        OnPropertyChanged(nameof(SelectedTopologyTypeIndex));
        OnPropertyChanged(nameof(SelectedRibbonModeIndex));
        OnPropertyChanged(nameof(CanExportRibbonDiagnostic));
        OnPropertyChanged(nameof(ShowRootRibbonSelectionHint));
        OnPropertyChanged(nameof(ShowSpawnableRibbonMaterialExport));
        OnPropertyChanged(nameof(ShowGpuSpawnableRibbonExport));
        OnPropertyChanged(nameof(CanExportSpawnableRibbonMaterial));
        OnPropertyChanged(nameof(RibbonTopologyStatus));
        OnPropertyChanged(nameof(CanChangeRibbonMode));
        OnPropertyChanged(nameof(IsCrossRibbon));
        OnPropertyChanged(nameof(RibbonModeStatus));
        OnPropertyChanged(nameof(RibbonModeAction));
        ChangeRibbonModeCommand.NotifyCanExecuteChanged();
        OnPropertyChanged(nameof(HasCpuRibbonTrail));
        OnPropertyChanged(nameof(HasCpuSpatialTopology));
        OnPropertyChanged(nameof(CpuSpatialRadius));
        OnPropertyChanged(nameof(CpuSpatialMaxNeighbors));
        OnPropertyChanged(nameof(CpuSpatialBudget));
        OnPropertyChanged(nameof(HasCpuShortestPathTopology));
        NotifyShortestPathChanged();
        OnPropertyChanged(nameof(HasCpuNeighborPropagationTopology));
        NotifyNeighborPropagationChanged();
        OnPropertyChanged(nameof(CpuTrailAction));
        OnPropertyChanged(nameof(CpuTrailMaxParticles));
        OnPropertyChanged(nameof(CpuTrailMaxPoints));
        OnPropertyChanged(nameof(CpuTrailMinDistance));
        ToggleCpuRibbonTrailCommand.NotifyCanExecuteChanged();
        OnPropertyChanged(nameof(HasGpuRibbonTrail));
        OnPropertyChanged(nameof(CanChangeGpuRibbonTrail));
        OnPropertyChanged(nameof(ShowGpuTrailCapacityWarning));
        OnPropertyChanged(nameof(GpuTrailAction));
        OnPropertyChanged(nameof(GpuTrailCapacity));
        OnPropertyChanged(nameof(GpuTrailMaxPoints));
        OnPropertyChanged(nameof(GpuTrailMinDistance));
        ToggleGpuRibbonTrailCommand.NotifyCanExecuteChanged();
        RefreshCpuRibbonWidth();
        RefreshGpuRibbonWidth();
        OnPropertyChanged(nameof(RibbonDiagnosticTitle));
        OnPropertyChanged(nameof(RibbonDiagnosticHelp));
        OnPropertyChanged(nameof(RibbonDiagnosticEnabled));
        OnPropertyChanged(nameof(RibbonDiagnosticAction));
        OnPropertyChanged(nameof(ShowRibbonDiagnosticAction));
        OnPropertyChanged(nameof(ShowRibbonDiagnosticLocked));
        OnPropertyChanged(nameof(CanChangeRibbonDiagnostic));
        OnPropertyChanged(nameof(RibbonDiagnosticLocked));
        ChangeRibbonDiagnosticCommand.NotifyCanExecuteChanged();
        RemoveUnsupportedParticleTopologyCommand.NotifyCanExecuteChanged();
        ToggleNodeLockCommand.NotifyCanExecuteChanged();
    }

    private CpuRibbonTrailSettings? CpuTrail() => ParticleTopology.Read(_node?.Parameters)?.TrailSettings;

    private GpuRibbonTrailSettings? GpuTrail() => _node is { } node && ShowGpuRibbonDiagnostic
        ? GpuParticleEditorService.ReadState(node).RibbonTrail : null;

    private void EditGpuTrail(string value, Func<GpuRibbonTrailSettings, double, GpuRibbonTrailSettings> change, bool integer)
    {
        if (!HasGpuRibbonTrail || !CanChangeGpuRibbonTrail || _node is not { } node) return;
        try
        {
            if (!double.TryParse(value, NumberStyles.Float, CultureInfo.InvariantCulture, out var number) ||
                !double.IsFinite(number) || integer && number != Math.Truncate(number))
                throw new InvalidDataException();
            GpuParticleEditorService.SetRibbonTrail(_graph, node.Id, change(GpuTrail()!, number));
        }
        catch (Exception ex) when (ex is InvalidDataException or InvalidOperationException or ArgumentException or OverflowException)
        {
            _graph.ReportStatus(LocalizationService.Shared.Get("Gpu.Trail.Invalid"));
            OnPropertyChanged(nameof(GpuTrailMaxPoints));
            OnPropertyChanged(nameof(GpuTrailMinDistance));
        }
    }

    private void EditCpuTrail(string value, Func<CpuRibbonTrailSettings, double, CpuRibbonTrailSettings> change, bool integer)
    {
        if (!HasCpuRibbonTrail || !CanChangeRibbonMode || _node is not { } node) return;
        try
        {
            if (!double.TryParse(value, NumberStyles.Float, CultureInfo.InvariantCulture, out var number) ||
                !double.IsFinite(number) || integer && number != Math.Truncate(number))
                throw new InvalidDataException();
            _graph.SetCpuRibbonTrail(node, change(CpuTrail()!, number));
        }
        catch (Exception ex) when (ex is InvalidDataException or InvalidOperationException or ArgumentException or OverflowException)
        {
            _graph.ReportStatus(LocalizationService.Shared.Get("Cpu.Trail.Invalid"));
            OnPropertyChanged(nameof(CpuTrailMaxParticles));
            OnPropertyChanged(nameof(CpuTrailMaxPoints));
            OnPropertyChanged(nameof(CpuTrailMinDistance));
        }
    }

    private void RefreshCpuRibbonWidth()
    {
        CpuRibbonWidthKeys.Clear();
        if (ShowCpuRibbonWidth && CpuRibbonWidthOwner() is { } node &&
            ParticleTopology.Read(node.Parameters) is { } settings)
        {
            var curve = settings.WidthCurve ?? CpuRibbonWidthProfile.Identity(1).Curve;
            foreach (var key in curve.Keys)
                CpuRibbonWidthKeys.Add(new CpuRibbonWidthKeyViewModel(key, CanEditCpuRibbonWidth,
                    curve.Keys.Count > 1, (replacement, remove) => ChangeCpuRibbonWidthKey(node, curve, key.Id, replacement, remove),
                    () => { _graph.ReportStatus(LocalizationService.Shared.Get("Cpu.RibbonWidth.Invalid")); RefreshCpuRibbonWidth(); }));
        }
        OnPropertyChanged(nameof(ShowRibbonWidthCard));
        OnPropertyChanged(nameof(ShowCpuRibbonWidth));
        OnPropertyChanged(nameof(CanEditCpuRibbonWidth));
        OnPropertyChanged(nameof(CpuRibbonWidthScale));
        OnPropertyChanged(nameof(CanAddCpuRibbonWidthKey));
        AddCpuRibbonWidthKeyCommand.NotifyCanExecuteChanged();
        OnPropertyChanged(nameof(HasCpuRibbonWidthProfile));
        OnPropertyChanged(nameof(HasCpuRibbonWave));
        OnPropertyChanged(nameof(CpuWaveAction));
        OnPropertyChanged(nameof(CpuWaveAmplitude));
        OnPropertyChanged(nameof(CpuWaveDistanceCycles));
        OnPropertyChanged(nameof(CpuWaveCyclesPerSecond));
        OnPropertyChanged(nameof(CpuWavePhaseCycles));
        ToggleCpuRibbonWaveCommand.NotifyCanExecuteChanged();
        RemoveCpuRibbonWidthProfileCommand.NotifyCanExecuteChanged();
    }

    private void ChangeCpuRibbonWidthKey(GraphNodeViewModel node, FCurveSnapshot original, Guid id, FCurveKey replacement, bool remove)
    {
        if (!ReferenceEquals(node, CpuRibbonWidthOwner()) || !CanEditCpuRibbonWidth) return;
        var current = ParticleTopology.Read(node.Parameters)!;
        var currentCurve = current.WidthCurve;
        if (currentCurve is not null && !currentCurve.Keys.SequenceEqual(original.Keys)) return;
        var keys = original.Keys.Where(key => !remove || key.Id != id)
            .Select(key => !remove && key.Id == id ? replacement : key)
            .OrderBy(key => key.TimeSeconds).ToArray();
        ApplyCpuRibbonWidth(node, current.Width, new(keys));
    }

    private void AddCpuRibbonWidthKey()
    {
        if (!CanAddCpuRibbonWidthKey || CpuRibbonWidthOwner() is not { } node) return;
        var settings = ParticleTopology.Read(node.Parameters)!;
        var curve = settings.WidthCurve ?? CpuRibbonWidthProfile.Identity(1).Curve;
        var boundaries = new[] { 0d }.Concat(curve.Keys.Select(key => key.TimeSeconds)).Concat([1d]).ToArray();
        var best = Enumerable.Range(0, boundaries.Length - 1).MaxBy(i => boundaries[i + 1] - boundaries[i]);
        var distance = (boundaries[best] + boundaries[best + 1]) / 2;
        var value = FCurve.Evaluate(curve, distance);
        if (!double.IsFinite(value) || value < 0 || value > 1_000_000)
        {
            _graph.ReportStatus(LocalizationService.Shared.Get("Cpu.RibbonWidth.Invalid"));
            return;
        }
        var key = new FCurveKey(Guid.NewGuid(), distance, value, 0, 0, CurveInterpolation.Linear);
        ApplyCpuRibbonWidth(node, settings.Width, new(curve.Keys.Append(key).OrderBy(item => item.TimeSeconds).ToArray()));
    }

    private void ApplyCpuRibbonWidth(GraphNodeViewModel node, double width, FCurveSnapshot? curve)
    {
        try { TopologyOwnerGraph().SetCpuRibbonWidthProfile(node, width, curve); }
        catch (Exception ex) when (ex is ArgumentException or InvalidOperationException or InvalidDataException)
        {
            _graph.ReportStatus(LocalizationService.Shared.Get("Cpu.RibbonWidth.Invalid"));
            RefreshCpuRibbonWidth();
        }
    }

    private CpuRibbonWidthWave? CpuParticleWave() =>
        ShowCpuRibbonWidth && CpuRibbonWidthOwner() is { } node ? ParticleTopology.Read(node.Parameters)?.WidthWave : null;

    private void EditCpuWaveNumber(string text, Func<CpuRibbonWidthWave, double, CpuRibbonWidthWave> update)
    {
        if (!CanEditCpuRibbonWidth || CpuRibbonWidthOwner() is not { } node || CpuParticleWave() is not { } wave) return;
        if (!double.TryParse(text, NumberStyles.Float, CultureInfo.InvariantCulture, out var value))
        {
            _graph.ReportStatus(LocalizationService.Shared.Get("Cpu.RibbonWidth.Invalid"));
            RefreshCpuRibbonWidth();
            return;
        }
        ApplyCpuRibbonWave(node, update(wave, value));
    }

    private void ApplyCpuRibbonWave(GraphNodeViewModel node, CpuRibbonWidthWave? wave)
    {
        try { TopologyOwnerGraph().SetCpuRibbonWidthWave(node, wave); }
        catch (Exception ex) when (ex is ArgumentException or InvalidOperationException or InvalidDataException)
        {
            _graph.ReportStatus(LocalizationService.Shared.Get("Cpu.RibbonWidth.Invalid"));
            RefreshCpuRibbonWidth();
        }
    }

    private GpuRibbonWidthProfile? GpuParticleWidth() =>
        ShowGpuRibbonWidth && _node is { } node ? GpuParticleEditorService.ReadState(node).RibbonWidthProfile : null;
    private GpuRibbonWidthWave? GpuParticleWave() =>
        ShowGpuRibbonWidth && _node is { } node ? GpuParticleEditorService.ReadState(node).RibbonWidthWave : null;
    private static string GpuWidthNumber(double value) => value.ToString("G17", CultureInfo.InvariantCulture);

    private void RefreshGpuRibbonWidth()
    {
        GpuRibbonWidthKeys.Clear();
        if (ShowGpuRibbonWidth && _node is { } node)
        {
            var profile = GpuParticleWidth() ?? GpuRibbonWidthProfile.Identity();
            for (var index = 0; index < profile.Keys.Count; index++)
            {
                var position = index;
                var item = profile.Keys[index];
                var key = new FCurveKey(Guid.NewGuid(), item.Distance, item.Value, item.InSlope, item.OutSlope,
                    (CurveInterpolation)item.Interpolation, item.InWeight, item.OutWeight);
                GpuRibbonWidthKeys.Add(new CpuRibbonWidthKeyViewModel(key, CanEditGpuRibbonWidth, profile.Keys.Count > 1,
                    (replacement, remove) => ChangeGpuRibbonWidthKey(node, profile, position, replacement, remove),
                    () => { _graph.ReportStatus(LocalizationService.Shared.Get("Gpu.RibbonWidth.Invalid")); RefreshGpuRibbonWidth(); }));
            }
        }
        OnPropertyChanged(nameof(ShowRibbonWidthCard));
        OnPropertyChanged(nameof(ShowGpuRibbonWidth));
        OnPropertyChanged(nameof(CanEditGpuRibbonWidth));
        OnPropertyChanged(nameof(HasGpuRibbonWidthProfile));
        OnPropertyChanged(nameof(HasGpuRibbonWave));
        OnPropertyChanged(nameof(CanAddGpuRibbonWidthKey));
        OnPropertyChanged(nameof(GpuRibbonWidthScale));
        OnPropertyChanged(nameof(GpuWaveAmplitude));
        OnPropertyChanged(nameof(GpuWaveDistanceCycles));
        OnPropertyChanged(nameof(GpuWaveCyclesPerSecond));
        OnPropertyChanged(nameof(GpuWavePhaseCycles));
        OnPropertyChanged(nameof(GpuWaveAction));
        AddGpuRibbonWidthKeyCommand.NotifyCanExecuteChanged();
        ToggleGpuRibbonWaveCommand.NotifyCanExecuteChanged();
        RemoveGpuRibbonWidthProfileCommand.NotifyCanExecuteChanged();
    }

    private void ChangeGpuRibbonWidthKey(GraphNodeViewModel node, GpuRibbonWidthProfile original,
        int index, FCurveKey replacement, bool remove)
    {
        if (!ReferenceEquals(node, _node) || !CanEditGpuRibbonWidth) return;
        var state = GpuParticleEditorService.ReadState(node);
        var current = state.RibbonWidthProfile ?? GpuRibbonWidthProfile.Identity();
        if (current.WidthScale != original.WidthScale || !current.Keys.SequenceEqual(original.Keys)) return;
        var keys = current.Keys.ToList();
        if (remove) keys.RemoveAt(index);
        else keys[index] = new(replacement.TimeSeconds, replacement.Value, replacement.InSlope, replacement.OutSlope,
            replacement.InWeight, replacement.OutWeight, (int)replacement.Interpolation);
        ApplyGpuRibbonWidth(node, current with { Keys = keys.OrderBy(key => key.Distance).ToArray() }, state.RibbonWidthWave);
    }

    private void AddGpuRibbonWidthKey()
    {
        if (!CanAddGpuRibbonWidthKey || _node is not { } node) return;
        var state = GpuParticleEditorService.ReadState(node);
        var profile = state.RibbonWidthProfile ?? GpuRibbonWidthProfile.Identity();
        var boundaries = new[] { 0d }.Concat(profile.Keys.Select(key => key.Distance)).Concat([1d]).ToArray();
        var best = Enumerable.Range(0, boundaries.Length - 1).MaxBy(i => boundaries[i + 1] - boundaries[i]);
        var distance = (boundaries[best] + boundaries[best + 1]) / 2;
        var curve = new FCurveSnapshot(profile.Keys.Select(key => new FCurveKey(Guid.NewGuid(), key.Distance, key.Value,
            key.InSlope, key.OutSlope, (CurveInterpolation)key.Interpolation, key.InWeight, key.OutWeight)).ToArray());
        var value = FCurve.Evaluate(curve, distance);
        if (!double.IsFinite(value) || value < 0 || value > 1_000_000)
        {
            _graph.ReportStatus(LocalizationService.Shared.Get("Gpu.RibbonWidth.Invalid"));
            return;
        }
        var added = new GpuRibbonWidthKey(distance, value, 0, 0, FCurve.DefaultTangentWeight, FCurve.DefaultTangentWeight, 1);
        ApplyGpuRibbonWidth(node, profile with { Keys = profile.Keys.Append(added).OrderBy(key => key.Distance).ToArray() }, state.RibbonWidthWave);
    }

    private void ToggleGpuRibbonWave()
    {
        if (!CanEditGpuRibbonWidth || _node is not { } node) return;
        var state = GpuParticleEditorService.ReadState(node);
        var wave = state.RibbonWidthWave is null ? new GpuRibbonWidthWave(0.5, 1, 1, 0) : null;
        ApplyGpuRibbonWidth(node, state.RibbonWidthProfile ?? GpuRibbonWidthProfile.Identity(), wave);
    }

    private void EditGpuWidthNumber(string text,
        Func<GpuRibbonWidthProfile, GpuRibbonWidthWave?, double, (GpuRibbonWidthProfile, GpuRibbonWidthWave?)> update,
        bool requireWave = false)
    {
        if (!CanEditGpuRibbonWidth || _node is not { } node) return;
        var state = GpuParticleEditorService.ReadState(node);
        if (requireWave && state.RibbonWidthWave is null) return;
        if (!double.TryParse(text, NumberStyles.Float, CultureInfo.InvariantCulture, out var value))
        {
            _graph.ReportStatus(LocalizationService.Shared.Get("Gpu.RibbonWidth.Invalid"));
            RefreshGpuRibbonWidth();
            return;
        }
        var (profile, wave) = update(state.RibbonWidthProfile ?? GpuRibbonWidthProfile.Identity(), state.RibbonWidthWave, value);
        ApplyGpuRibbonWidth(node, profile, wave);
    }

    private void ApplyGpuRibbonWidth(GraphNodeViewModel node, GpuRibbonWidthProfile? profile, GpuRibbonWidthWave? wave)
    {
        try { GpuParticleEditorService.SetRibbonWidthProfile(_graph, node.Id, profile, wave); }
        catch (Exception ex) when (ex is ArgumentException or InvalidOperationException or InvalidDataException)
        {
            _graph.ReportStatus(LocalizationService.Shared.Get("Gpu.RibbonWidth.Invalid"));
            RefreshGpuRibbonWidth();
        }
    }

    private void RefreshGroupState()
    {
        OnPropertyChanged(nameof(IsGroup));
        OnPropertyChanged(nameof(IsStandardGroup));
        OnPropertyChanged(nameof(IsProjectLinkedGroup));
        OnPropertyChanged(nameof(CanCloneGroup));
        OnPropertyChanged(nameof(CanManageGroup));
        OnPropertyChanged(nameof(CanConfigureGroupItems));
        OnPropertyChanged(nameof(HasExposedCurves));
        OnPropertyChanged(nameof(CanEditGroupCurves));
        OnPropertyChanged(nameof(CanEditColorCurves));
        OnPropertyChanged(nameof(CanEditVectorCurves));
        OnPropertyChanged(nameof(HasExposedItems));
        OnPropertyChanged(nameof(CanPublishCurves));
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
        RefreshCpuSpriteTopology();
        foreach (var parameter in Parameters) parameter.Dispose();
        Parameters.Clear();
        _unavailableExposedItems.Clear();
        OnPropertyChanged(nameof(GroupExposedDiagnostics));
        OnPropertyChanged(nameof(InspectorNode));
        OnPropertyChanged(nameof(ShowInspectorNodeParameters));
        OnPropertyChanged(nameof(HasUnsupportedParticleTopology));
        OnPropertyChanged(nameof(ShowCpuRendererTopology));
        OnPropertyChanged(nameof(CanEditCpuRendererTopology));
        RefreshCpuRendererTopologyOptions();
        OnPropertyChanged(nameof(SelectedCpuRendererTopologyIndex));
        OnPropertyChanged(nameof(ShowCpuRendererRibbonMode));
        OnPropertyChanged(nameof(CanEditCpuRendererRibbonMode));
        OnPropertyChanged(nameof(SelectedCpuRendererRibbonModeIndex));
        NotifyCpuRendererUvAndCurveProperties();
        OnPropertyChanged(nameof(HasInspectorTarget));
        OnPropertyChanged(nameof(ShowRootEffectSettings));
        OnPropertyChanged(nameof(CanEditRootWarmup));
        OnPropertyChanged(nameof(RootWarmupTime));
        OnPropertyChanged(nameof(RootWarmupFps));
        OnPropertyChanged(nameof(RootWarmupSummary));
        OnPropertyChanged(nameof(ShowSpawnableWarmupSettings));
        OnPropertyChanged(nameof(CanEditSpawnableWarmup));
        OnPropertyChanged(nameof(SpawnableWarmupTime));
        OnPropertyChanged(nameof(SpawnableWarmupFps));
        OnPropertyChanged(nameof(SpawnableWarmupSummary));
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
        if (_node is null) return;
        _node.PropertyChanged += OnNodeChanged;
        var graph = _graph;
        var selectedNode = _node;
        bool IsCurrentTarget() => selectionGeneration == _selectionGeneration &&
            ReferenceEquals(_activeGraph.Graph, graph) && (IsPinned
                ? ReferenceEquals(_pinnedNode, selectedNode) && graph.Nodes.Contains(selectedNode)
                : graph.IsCurrentInspectorTarget(selectedNode));
        foreach (var definition in _node.Definition.Parameters.Where(parameter =>
                     !parameter.Hidden &&
                     !_node.IsGpuParticle &&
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
            var display = definition with { Name = displayName, DisplayNameKey = null, DefaultValue = initial.Clone(), Editor = editor, Advanced = false };
            Parameters.Add(new NodeParameterEditorViewModel(graph, selectedNode, display, item, IsCurrentTarget,
                itemMetadata?.DescriptionKey, _assetBrowser));
        }
        OnPropertyChanged(nameof(GroupExposedDiagnostics));
    }

    public CurveEditorViewModel CreateGroupCurveEditor() => new(_activeGraph, _playback);

    public void Dispose()
    {
        _activeGraph.PropertyChanged -= OnActiveGraphChanged;
        InspectorPluginService.Shared.DefaultsChanged -= OnInspectorDefaultsChanged;
        InspectorPluginService.Shared.PropertyChanged -= OnInspectorPluginServiceChanged;
        _graph.PropertyChanged -= OnGraphChanged;
        _graph.Nodes.CollectionChanged -= OnNodesChanged;
        _graph.Connections.CollectionChanged -= OnConnectionsChanged;
        if (_graph.GroupAssets is { } catalog) catalog.Changed -= OnGroupAssetsChanged;
        if (_node is { } node) node.PropertyChanged -= OnNodeChanged;
        foreach (var parameter in Parameters) parameter.Dispose();
        Parameters.Clear();
        _selectionGeneration++;
    }
}
