using System.Collections.Specialized;
using System.ComponentModel;
using Avalonia.Controls;
using Avalonia.Interactivity;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;

namespace LiberaFx.Views.Graph;

public sealed record CpuParticleFlowStage(GraphNodeViewModel? Node, string Title,
    string Detail, string ButtonText, bool HasPredecessor, bool IsSelected,
    bool IsDraw = false, bool CanRemove = false, bool IsTopology = false, bool CanToggleTopology = false,
    bool IsSharedRibbon = false, string RemoveText = "",
    bool HasTopologyName = false, string? TopologyName = null, Guid TopologyOwnerId = default,
    bool CanCreateTopology = false, bool CanDeleteTopologyDraft = false, bool CanAddTopologyRenderer = false,
    string AddTopologyRendererText = "", bool CanEditTopologyName = false, Guid TopologyId = default,
    bool ShowAddTopologyRenderer = false)
{
    public bool CanActivate => Node is not null || IsTopology;
}

public partial class CpuParticleFlowView : UserControl
{
    private GraphWorkspaceViewModel? _graph;
    private bool _attached;

    public CpuParticleFlowView()
    {
        InitializeComponent();
        TrailChainUnavailable.IsVisible = !ParticleAuthoringCapabilities.TrailChainAvailable;
        AttachedToVisualTree += (_, _) =>
        {
            _attached = true;
            Observe(true);
            RefreshStages();
        };
        DetachedFromVisualTree += (_, _) =>
        {
            Observe(false);
            _attached = false;
        };
    }

    protected override void OnDataContextChanged(EventArgs e)
    {
        Observe(false);
        _graph = DataContext as GraphWorkspaceViewModel;
        Observe(_attached);
        RefreshStages();
        base.OnDataContextChanged(e);
    }

    private void Observe(bool subscribe)
    {
        LocalizationService.Shared.LanguageChanged -= OnLanguageChanged;
        if (_graph is not null)
        {
            _graph.Nodes.CollectionChanged -= OnNodesChanged;
            _graph.Connections.CollectionChanged -= OnConnectionsChanged;
            _graph.PropertyChanged -= OnGraphChanged;
            _graph.History.StateChanged -= OnHistoryChanged;
            _graph.SpecializedNavigationRequested -= OnSpecializedNavigation;
        }
        if (subscribe)
        {
            LocalizationService.Shared.LanguageChanged += OnLanguageChanged;
            if (_graph is not null)
            {
                _graph.Nodes.CollectionChanged += OnNodesChanged;
                _graph.Connections.CollectionChanged += OnConnectionsChanged;
                _graph.PropertyChanged += OnGraphChanged;
                _graph.History.StateChanged += OnHistoryChanged;
                _graph.SpecializedNavigationRequested += OnSpecializedNavigation;
            }
        }
    }

    private void OnLanguageChanged(object? sender, EventArgs e) => RefreshStages();
    private void OnHistoryChanged(object? sender, EventArgs e) => RefreshStages();
    private void OnNodesChanged(object? sender, NotifyCollectionChangedEventArgs e) => RefreshStages();
    private void OnConnectionsChanged(object? sender, NotifyCollectionChangedEventArgs e) => RefreshStages();

    private void OnGraphChanged(object? sender, PropertyChangedEventArgs e)
    {
        if (e.PropertyName is nameof(GraphWorkspaceViewModel.IsCpuParticleOverview) or
            nameof(GraphWorkspaceViewModel.SelectedNode))
        {
            RefreshStages();
        }
    }

    private void RefreshStages()
    {
        if (StageList is null) return;
        if (_graph is not { IsCpuParticleOverview: true } graph)
        {
            StageList.ItemsSource = Array.Empty<CpuParticleFlowStage>();
            return;
        }
        var text = LocalizationService.Shared;
        var items = new List<CpuParticleFlowStage>
        {
            Stage(graph.Nodes.FirstOrDefault(item => ParticleEmission.IsStage(item.Definition.Kind)),
                $"1. {text.Get("Emission.Node.ParticleEmission")}", text.Get("Emission.Detail"), text.Get("Cpu.Flow.OpenStage"), false),
            Stage(graph.Nodes.FirstOrDefault(item => CpuParticleSchema.Name(item.Definition.Kind) == "CpuParticleSpawn"),
                $"2. {text.Get("Cpu.Flow.Spawn")}", text.Get("Cpu.Flow.SpawnDetail"), text.Get("Cpu.Flow.OpenStage"), true),
            Stage(graph.Nodes.FirstOrDefault(item => CpuParticleSchema.Name(item.Definition.Kind) == "CpuParticleUpdate"),
                $"3. {text.Get("Cpu.Flow.Update")}", text.Get("Cpu.Flow.UpdateDetail"), text.Get("Cpu.Flow.OpenStage"), true)
        };
        var (ownerGraph, owner) = Owner(graph);
        var settings = owner is null ? null : ParticleTopology.Read(owner.Parameters);
        var ribbon = settings is
            { Version: ParticleTopology.DiagnosticVersion or ParticleTopology.CrossDiagnosticVersion or
                ParticleTopology.WidthProfileVersion or ParticleTopology.WidthWaveVersion or ParticleTopology.TrailVersion };
        var ribbonId = Guid.Empty;
        var spriteId = Guid.Empty;
        var shared = ownerGraph is not null && owner is not null && ownerGraph.IsRibbonAuthoringScope &&
            CpuParticleSchema.TryResolveSharedRendererRoles(ownerGraph.CreateCurrentSnapshot(), owner.Id,
                out ribbonId, out spriteId, out _);
        var editable = ownerGraph is not null && owner is not null && ownerGraph.IsRibbonAuthoringScope &&
            !ownerGraph.IsReadOnly && !owner.IsLocked && !owner.IsParameterLocked(ParticleTopology.ParameterId);
        var draft = settings is { Version: ParticleTopology.CurrentVersion };
        var draws = graph.Nodes.Where(item => CpuParticleSchema.IsRenderer(item.Definition.Kind)).ToArray();
        var boundNames = settings is { TopologyId: var tid } && tid != Guid.Empty
            ? draws.Where(d => ParticleTopology.ReadRendererTopologyId(d.Parameters) == tid || shared && d.Id == ribbonId)
                .Select(d => d.Name).ToArray()
            : [];
        var modeVisual = settings?.Topology switch
        {
            ParticleTopologyMode.Trail => $"●···●  Trail ({settings.TrailSettings?.MaxParticles ?? CpuRibbonTrailSettings.Default.MaxParticles} × {settings.TrailSettings?.MaxPoints ?? CpuRibbonTrailSettings.Default.MaxPoints} pts)",
            ParticleTopologyMode.Spatial => $"✳  Spatial (Radius {(settings.SpatialSettings ?? CpuTopologySpatialSettings.Default).Radius:0.##}, K={(settings.SpatialSettings ?? CpuTopologySpatialSettings.Default).MaxNeighbors})",
            ParticleTopologyMode.ShortestPath => $"⎇  Shortest Path (MaxDist {(settings.ShortestPathSettings ?? CpuTopologyShortestPathSettings.Default).MaxDistance:0.##}, R={(settings.ShortestPathSettings ?? CpuTopologyShortestPathSettings.Default).Radius:0.##})",
            ParticleTopologyMode.NeighborPropagation => $"⇄  Neighbor Prop (Passes {(settings.NeighborPropagationSettings ?? CpuTopologyNeighborPropagationSettings.Default).Passes}, Blend {(settings.NeighborPropagationSettings ?? CpuTopologyNeighborPropagationSettings.Default).BlendWeight:0.##})",
            _ when settings is not null => "●─●─●  Chain",
            _ => null
        };
        var topologyDetail = modeVisual is not null
            ? modeVisual + (boundNames.Length > 0 ? $"\nBound: {string.Join(", ", boundNames)}" : "")
            : text.Get("SpawnableRibbon.TopologyHelp");
        if (settings?.TopologyId is { } topologyId && topologyId != Guid.Empty)
            topologyDetail += "\n" + text.Get("SharedRibbon.TopologyId", topologyId);
        items.Add(new(null, text.Get("SpawnableRibbon.TopologyTitle"), topologyDetail,
            text.Get("SpawnableRibbon.TopologyAction"), false, false, IsTopology: true,
            CanToggleTopology: (ribbon || draft) && ownerGraph is not null && ownerGraph.IsRibbonAuthoringScope && owner is not null &&
                !ownerGraph.IsReadOnly && !owner.IsLocked && !owner.IsParameterLocked(ParticleTopology.ParameterId),
            HasTopologyName: ribbon || draft, TopologyName: settings?.TopologyName, TopologyOwnerId: owner?.Id ?? Guid.Empty,
            CanCreateTopology: editable && settings is null, CanDeleteTopologyDraft: editable && draft,
            CanAddTopologyRenderer: false,
            AddTopologyRendererText: text.Get(ribbon ? "SharedRibbon.AddSpriteRenderer" : "SharedRibbon.AddRenderer"),
            CanEditTopologyName: editable && (ribbon || draft), TopologyId: settings?.TopologyId ?? Guid.Empty,
            ShowAddTopologyRenderer: (draft || ribbon) && !shared));
        for (var i = 0; i < draws.Length; i++)
        {
            var draw = draws[i];
            var boundTopologyId = ParticleTopology.ReadRendererTopologyId(draw.Parameters);
            var isBoundRibbon = settings is not null && settings.TopologyId != Guid.Empty &&
                boundTopologyId == settings.TopologyId;
            var isSharedRibbon = isBoundRibbon || (shared && draw.Id == ribbonId);
            var title = $"{4 + i}. {draw.Name}";
            var detail = isSharedRibbon
                ? text.Get("SharedRibbon.RendererHelp")
                : ribbon && draws.Length == 1
                ? text.Get("SpawnableRibbon.CpuRendererHelp")
                : string.IsNullOrEmpty(draw.CpuSpriteDrawSummary)
                ? text.Get("Cpu.Flow.DrawDetail")
                : $"{draw.CpuSpriteDrawSummary} — {text.Get("Cpu.Flow.DrawDetail")}";
            if ((isSharedRibbon || shared && draw.Id == spriteId || ribbon && draws.Length == 1) &&
                settings?.TopologyId is { } linkedTopology && linkedTopology != Guid.Empty)
                detail += "\n" + text.Get("SharedRibbon.RendererTopology", linkedTopology);
            items.Add(new(draw, title, detail, text.Get("Cpu.RenderGraph.Open"), true,
                ReferenceEquals(draw, graph.SelectedNode), IsDraw: true,
                CanRemove: !graph.IsReadOnly && (isSharedRibbon || draws.Length > 1 && (!shared || draw.Id != spriteId)),
                IsSharedRibbon: isSharedRibbon,
                RemoveText: text.Get(isSharedRibbon ? "SharedRibbon.RemoveRenderer" : "Cpu.Flow.RemoveRenderer")));
        }

        StageList.ItemsSource = items;

        CpuParticleFlowStage Stage(GraphNodeViewModel? node, string title, string detail, string action, bool hasPredecessor) =>
            new(node, title, detail, action, hasPredecessor, node is not null && ReferenceEquals(node, graph.SelectedNode));
    }

    private static (GraphWorkspaceViewModel? Graph, GraphNodeViewModel? Node) Owner(GraphWorkspaceViewModel overview)
    {
        var path = overview.CurrentGraphPath;
        if (path.Count == 0) return (null, null);
        var graph = overview.WorkspaceAtPath(path.Take(path.Count - 1).ToArray());
        return (graph, graph.Nodes.FirstOrDefault(node => node.Id == path[^1]));
    }

    private void OnTopologyToggleClick(object? sender, RoutedEventArgs e)
    {
        if (_graph is not { IsCpuParticleOverview: true } overview) return;
        var (graph, node) = Owner(overview);
        if (graph is null || node is null) return;
        try
        {
            var settings = ParticleTopology.Read(node.Parameters);
            if (settings is { Version: ParticleTopology.CurrentVersion } draft)
            {
                graph.SetParticleTopology(node, ParticleTopology.Encode(draft with
                {
                    Topology = draft.Topology == ParticleTopologyMode.Trail
                        ? ParticleTopologyMode.Chain : ParticleTopologyMode.Trail
                }));
                return;
            }
            if (settings is not { Version: ParticleTopology.DiagnosticVersion or ParticleTopology.CrossDiagnosticVersion or
                ParticleTopology.WidthProfileVersion or ParticleTopology.WidthWaveVersion or ParticleTopology.TrailVersion })
                throw new InvalidOperationException();
            graph.SetCpuRibbonTrail(node, settings.Version == ParticleTopology.TrailVersion ? null : CpuRibbonTrailSettings.Default);
        }
        catch (Exception ex) when (ex is InvalidOperationException or ArgumentException or InvalidDataException)
        {
            overview.ReportStatus(LocalizationService.Shared.Get("SpawnableRibbon.TopologyChangeFailed"));
        }
    }

    private void OnTopologyNameLostFocus(object? sender, RoutedEventArgs e)
    {
        if (_graph is not { IsCpuParticleOverview: true } overview ||
            sender is not TextBox { Tag: CpuParticleFlowStage stage } input) return;
        var (graph, node) = Owner(overview);
        var current = node is null ? null : ParticleTopology.Read(node.Parameters);
        if (graph is null || node is null || stage.TopologyOwnerId != node.Id ||
            current?.TopologyId != stage.TopologyId || current.TopologyName != stage.TopologyName) return;
        try
        {
            var name = string.IsNullOrEmpty(input.Text) ? null : input.Text;
            if (ParticleTopology.Read(node.Parameters)?.Version == ParticleTopology.CurrentVersion)
                graph.SetParticleTopologyDraftName(node, name);
            else graph.SetCpuRibbonTopologyName(node, name);
        }
        catch (Exception ex) when (ex is InvalidOperationException or ArgumentException or InvalidDataException)
        {
            overview.ReportStatus(LocalizationService.Shared.Get("SharedRibbon.InvalidTopologyName"));
            RefreshStages();
        }
    }

    private void OnCreateTopologyClick(object? sender, RoutedEventArgs e) => EditTopology((graph, node) =>
        graph.CreateParticleTopologyDraft(node));

    private void OnDeleteTopologyDraftClick(object? sender, RoutedEventArgs e) => EditTopology((graph, node) =>
    {
        if (ParticleTopology.Read(node.Parameters)?.Version != ParticleTopology.CurrentVersion)
            throw new InvalidOperationException(LocalizationService.Shared.Get("SharedRibbon.DraftUnavailable"));
        graph.SetParticleTopology(node, ParticleTopology.Encode(null));
    });

    private void OnAddTopologyRendererClick(object? sender, RoutedEventArgs e) => EditTopology((graph, node) =>
        graph.AddSharedCpuRibbon(node.Id));

    private void OnEditTopologyDagClick(object? sender, RoutedEventArgs e)
    {
        if (_graph is not { IsCpuParticleOverview: true } overview) return;
        var (graph, node) = Owner(overview);
        if (graph is null || node is null) return;
        graph.OpenTopologyEditor(node);
    }

    private void EditTopology(Action<GraphWorkspaceViewModel, GraphNodeViewModel> action)
    {
        if (_graph is not { IsCpuParticleOverview: true } overview) return;
        var (graph, node) = Owner(overview);
        if (graph is null || node is null) return;
        try { action(graph, node); }
        catch (Exception ex) when (ex is InvalidOperationException or ArgumentException or InvalidDataException)
        { overview.ReportStatus(LocalizationService.Shared.Get("SharedRibbon.TopologyOperationFailed", ex.Message)); }
    }

    private void OnBackgroundPointerPressed(object? sender, Avalonia.Input.PointerPressedEventArgs e)
    {
        if (e.Handled || _graph is not { IsCpuParticleOverview: true } graph) return;
        var (_, owner) = Owner(graph);
        if (owner is not null)
        {
            graph.SelectContainer(owner);
        }
    }

    private void OnStageCardPointerPressed(object? sender, Avalonia.Input.PointerPressedEventArgs e)
    {
        if (_graph is not { } graph ||
            sender is not Border { DataContext: CpuParticleFlowStage stage })
            return;
        if (stage.IsTopology)
        {
            var (_, owner) = Owner(graph);
            if (owner is not null) graph.SelectTopology(owner);
            e.Handled = true;
            return;
        }
        if (stage.Node is { } node && graph.Nodes.Contains(node))
        {
            graph.SelectNode(node);
            e.Handled = true;
        }
    }

    private void OnStageClick(object? sender, RoutedEventArgs e)
    {
        if (_graph is { IsCpuParticleOverview: true } overview &&
            sender is Button { Tag: CpuParticleFlowStage { IsTopology: true } })
        {
            var path = overview.CurrentGraphPath;
            if (path.Count == 0) return;
            var document = overview.Document;
            document.NavigateToNode(path.Take(path.Count - 1).ToArray(), path[^1]);
            document.ActivateEditingWorkspace();
            return;
        }
        if (_graph is not { } graph ||
            sender is not Button { Tag: CpuParticleFlowStage { Node: { } node } } ||
            !graph.Nodes.Contains(node))
        {
            return;
        }
        graph.ActivateEditingWorkspace();
        // Every renderer owns a mandatory Render Graph child graph: open it like a stage.
        if (CpuParticleSchema.IsStage(node.Definition.Kind) || ParticleEmission.IsStage(node.Definition.Kind) ||
            RenderGraphSchema.IsRenderer(node.Definition.Kind))
            graph.EnterInlineStage(node);
        else
            graph.SelectNode(node);
    }

    private void OnSpecializedNavigation(object? sender, (Guid? Node, string? Kernel) entry)
    {
        if (_graph?.Nodes.FirstOrDefault(node => node.Id == entry.Node &&
                RenderGraphSchema.IsRenderer(node.Definition.Kind)) is { } renderer)
            _graph.EnterInlineStage(renderer);
    }

    private void OnAddRendererClick(object? sender, RoutedEventArgs e)
    {
        if (_graph is not { IsCpuParticleOverview: true, IsReadOnly: false } graph) return;
        var text = LocalizationService.Shared;
        string Label(GraphNodeDefinition def) =>
            string.IsNullOrEmpty(def.DisplayNameKey) ? def.Name : text.Get(def.DisplayNameKey);
        var renderers = graph.AvailableNodeDefinitions
            .Where(d => d.IsCpuRenderer)
            .OrderBy(d => d.TypeName == "CpuParticleSpriteDraw" ? 0 : d.TypeName == "CpuParticleSpriteAnimationDraw" ? 1 : 2)
            .ThenBy(Label, StringComparer.CurrentCultureIgnoreCase)
            .ToArray();
        if (renderers.Length == 0) return;
        if (sender is not Button anchor)
        {
            AddRenderer(graph, renderers[0]);
            return;
        }
        var menu = new MenuFlyout();
        foreach (var def in renderers)
        {
            var item = new MenuItem { Header = Label(def), Tag = def };
            item.Click += (_, _) => AddRenderer(graph, def);
            menu.Items.Add(item);
        }
        var spriteDef = renderers.FirstOrDefault(d => d.TypeName == "CpuParticleSpriteDraw") ?? renderers[0];
        var ribbonItem = new MenuItem
        {
            Header = text.Get("SharedRibbon.AddRenderer")
        };
        ribbonItem.Click += (_, _) => AddRenderer(
            graph,
            spriteDef,
            text.GetEnglishOrDefault("SharedRibbon.DefaultName", spriteDef.Name));
        menu.Items.Add(ribbonItem);
        anchor.Flyout = menu;
        menu.ShowAt(anchor);
    }

    private static void AddRenderer(GraphWorkspaceViewModel graph, GraphNodeDefinition drawDef, string? customName = null)
    {
        var count = graph.Nodes.Count(n => CpuParticleSchema.IsRenderer(n.Definition.Kind));
        graph.RunAuthoringAction(() =>
        {
            var node = graph.CreateNode(drawDef.Kind, 720, 80 + count * 180);
            if (!string.IsNullOrEmpty(customName)) node.Name = customName;
            WireRendererInputs(graph, node);
            graph.SelectNode(node);
        });
    }

    private static void WireRendererInputs(GraphWorkspaceViewModel graph, GraphNodeViewModel draw)
    {
        if (draw.Definition.InputPorts is not { } ports) return;
        var offsetY = 0.0;
        foreach (var port in ports)
        {
            var inputTypeName = port.PortType switch
            {
                "Material" or "ProceduralMaterial" => "CpuParticleInputMaterial",
                _ => null
            };
            if (inputTypeName is null) continue;
            var inputDef = GraphNodeDefinition.All.Single(d => d.TypeName == inputTypeName);
            var inputNode = graph.CreateNode(inputDef.Kind, draw.X - 240, draw.Y + offsetY);
            graph.TryConnectNodes(inputNode, draw, out _, targetPortId: port.Id, sourcePortId: "value");
            offsetY += 80;
        }
    }

    private void OnRemoveRendererClick(object? sender, RoutedEventArgs e)
    {
        if (_graph is not { IsCpuParticleOverview: true, IsReadOnly: false } graph ||
            sender is not Button { DataContext: CpuParticleFlowStage { Node: { } draw, CanRemove: true } stage } ||
            !graph.Nodes.Contains(draw))
        {
            return;
        }

        if (stage.IsSharedRibbon)
        {
            var (ownerGraph, owner) = Owner(graph);
            if (ownerGraph is null || owner is null) return;
            try { ownerGraph.RemoveSharedCpuRibbon(owner.Id); }
            catch (Exception ex) when (ex is InvalidOperationException or ArgumentException or InvalidDataException)
            { graph.ReportStatus(LocalizationService.Shared.Get("SharedRibbon.RemoveFailed", ex.Message)); }
            return;
        }

        graph.RunAuthoringAction(() =>
        {
            var inputsToRemove = graph.Connections
                .Where(c => c.Target == draw)
                .Select(c => c.Source)
                .Distinct()
                .Where(src => CpuParticleSchema.IsInput(src.Definition.Kind) &&
                    graph.Connections.All(c => c.Source != src || c.Target == draw))
                .ToArray();
            graph.DeleteNode(draw);
            foreach (var input in inputsToRemove)
            {
                if (graph.Nodes.Contains(input))
                {
                    graph.DeleteNode(input);
                }
            }
        });
    }

    private void OnAddNoteClick(object? sender, RoutedEventArgs e)
    {
        if (_graph is { IsCpuParticleOverview: true, IsReadOnly: false } graph)
        {
            graph.RunAuthoringAction(() => graph.CreateNode(GraphNodeKind.Comment, 80, 400));
        }
    }
}
