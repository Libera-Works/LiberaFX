using System.Collections.Specialized;
using System.ComponentModel;
using Avalonia;
using Avalonia.Controls;
using Avalonia.Input;
using Avalonia.Interactivity;
using Avalonia.VisualTree;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;

namespace LiberaFx.Views.Graph;

public sealed record CpuParticleFlowStage(GraphNodeViewModel? Node, string Title,
    string Detail, string ButtonText, bool HasPredecessor, bool IsSelected,
    bool IsDraw = false, bool CanRemove = false, string RemoveText = "", bool IsTopology = false, bool IsConstraint = false)
{
    public bool CanActivate => Node is not null || IsTopology || IsConstraint;
    /// <summary>A Target card (post-process.md §1.2): the renderers after it draw into its buffer.</summary>
    public bool IsTarget { get; init; }
    /// <summary>The Target's render target slot; null for the Framebuffer.</summary>
    public string? TargetSlot { get; init; }
    public bool HasAction => !IsTarget && ButtonText.Length > 0;
    public bool HasAnyAction => HasAction || CanRemove;
    public bool HasNodeDisplayName => Node is not null;
    public bool CanAddRenderer { get; init; } = true;
    public IReadOnlyList<CpuParticleFlowStage>? Children { get; init; }
    public string AddRendererText { get; init; } = "";
    public int SiblingIndex { get; init; }
    public int SiblingCount { get; init; }
    public int GroupIndex { get; init; }
    /// <summary>#391: what is not drawn in the graph this card stands for (Constraint, Topology), and the way to it.</summary>
    public NotDrawnState? Inside { get; init; }
    public Action? OpenInside { get; init; }
    /// <summary>#391: drawn at none of the checked quality levels.</summary>
    public bool IsFaded { get; init; }
    public bool IsInsideNotDrawn => Inside is { IsNotDrawn: true };
}

public partial class CpuParticleFlowView : UserControl
{
    private GraphWorkspaceViewModel? _graph;
    private bool _attached;
    private Border? _dragCard;
    private CpuParticleFlowStage? _dragStage;
    private Point? _dragStart;
    private bool _isDragging;

    public CpuParticleFlowView()
    {
        InitializeComponent();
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

    private bool _needsLanguageRefresh;

    private void OnLanguageChanged(object? sender, EventArgs e)
    {
        if (!IsVisible)
        {
            _needsLanguageRefresh = true;
            return;
        }
        RefreshStages();
    }

    protected override void OnPropertyChanged(AvaloniaPropertyChangedEventArgs change)
    {
        base.OnPropertyChanged(change);
        if (change.Property == IsVisibleProperty && IsVisible && _needsLanguageRefresh)
        {
            _needsLanguageRefresh = false;
            RefreshStages();
        }
    }
    private void OnHistoryChanged(object? sender, EventArgs e) => RefreshStages();
    private void OnNodesChanged(object? sender, NotifyCollectionChangedEventArgs e) => RefreshStages();
    private void OnConnectionsChanged(object? sender, NotifyCollectionChangedEventArgs e) => RefreshStages();

    private void OnGraphChanged(object? sender, PropertyChangedEventArgs e)
    {
        if (e.PropertyName is nameof(GraphWorkspaceViewModel.IsCpuParticleOverview) or nameof(GraphWorkspaceViewModel.RendererJudge) or nameof(GraphWorkspaceViewModel.FadedNodes) or
            nameof(GraphWorkspaceViewModel.SelectedNode))
        {
            RefreshStages();
        }
    }

    private void OnNotDrawnOpen(object? sender, RoutedEventArgs e)
    {
        if (sender is not Control { DataContext: CpuParticleFlowStage stage }) return;
        if (stage.OpenInside is { } open) open();
        else stage.Node?.OpenNextNotDrawn();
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
        var direct = graph.IsDirectDrawOverview;
        FlowTitle.Text = text.Get(direct ? "DirectDraw.Flow.Title" : "Cpu.Flow.Title");
        FlowSummary.Text = text.Get(direct ? "DirectDraw.Flow.Summary" : "Cpu.Flow.Summary");
        var items = direct ? new List<CpuParticleFlowStage>() : new List<CpuParticleFlowStage>
        {
            Stage(graph.Nodes.FirstOrDefault(item => ParticleEmission.IsStage(item.Definition.Kind)),
                $"1. {text.Get("Emission.Node.ParticleEmission")}", text.Get("Emission.Detail"), text.Get("Cpu.Flow.OpenStage"), false),
            Stage(graph.Nodes.FirstOrDefault(item => CpuParticleSchema.Name(item.Definition.Kind) == "CpuParticleSpawn"),
                $"2. {text.Get("Cpu.Flow.Spawn")}", text.Get("Cpu.Flow.SpawnDetail"), text.Get("Cpu.Flow.OpenStage"), true),
            Stage(graph.Nodes.FirstOrDefault(item => CpuParticleSchema.Name(item.Definition.Kind) == "CpuParticleUpdate"),
                $"3. {text.Get("Cpu.Flow.Update")}", text.Get("Cpu.Flow.UpdateDetail"), text.Get("Cpu.Flow.OpenStage"), true)
        };
        // 4. Constraint (#193): the shapes and the solver that run after Update, before the Topology is built.
        // 5. Topology: the particle's own Topology Graph (Trail / Chain / Radial from this particle).
        var particlePath = graph.CurrentGraphPath;
        if (!direct)
        {
            var topologyNames = particlePath.Count > 0 ? graph.ParticleTopologyNames(particlePath[^1]) : [];
            var (solver, shapes) = particlePath.Count > 0 ? graph.ParticleConstraint(particlePath[^1]) : default;
            var links = solver is null ? "" : string.Join(", ", new[] { "stretchTopology", "bendTopology" }
                .Select(id => TopologyLayer.Text(solver, id)).Where(name => name.Length > 0).Select(name => "◆ " + name));
            var constraint = graph.NotDrawnInParticle(GraphLayers.ParticleConstraintKind);
            var topology = graph.NotDrawnInParticle(GraphLayers.ParticleTopologyKind);
            items.Add(new(null, $"4. {text.Get("Particle.Constraint.Title")}",
                solver is null ? text.Get("Particle.Constraint.Empty") : text.Get("Particle.Constraint.Summary", links.Length > 0 ? links : "—", shapes),
                text.Get("Layers.EditGraph"), true, false, IsConstraint: true) { Inside = constraint.State, OpenInside = constraint.Open });
            items.Add(new(null, $"5. {text.Get("Particle.Topology.Title")}",
                topologyNames.Count == 0 ? text.Get("Particle.Topology.Empty") : text.Get("Particle.Topology.Names", string.Join(", ", topologyNames.Select(name => "◆ " + name))),
                text.Get("Layers.EditGraph"), true, false, IsTopology: true) { Inside = topology.State, OpenInside = topology.Open });
        }
        var first = direct ? 1 : 6;
        var draws = graph.Nodes.Where(item => CpuParticleSchema.IsRenderer(item.Definition.Kind) ||
            RibbonRendererSchema.Is(item.Definition.Kind)).ToArray();
        // Renderer cards under their Target cards (post-process.md §1.2): the Framebuffer first, then each Render
        // Texture slot in use. A renderer's number stays its position among all renderers.
        var number = draws.Select((draw, index) => (draw, index)).ToDictionary(item => item.draw, item => first + item.index);
        var targets = RenderTargets.TargetOrder(draws.Select(draw => RenderTargets.Slot(draw.Parameters)));
        // No Targets: the place draws nothing, which is valid (a particle may only write Fields, for example).
        if (targets.Count == 0) items.Add(new(null, text.Get("RenderTarget.Flow.Empty"), "", "", !direct || items.Count > 0, false));
        var scopes = graph.DrawOrderScopes();
        var scope = DrawOrder.ScopeOfPath(scopes, particlePath);
        foreach (var slot in targets)
        {
            int GroupOf(GraphNodeViewModel draw) =>
                slot is null ? DrawOrder.GroupIndex(scope.Groups, DrawOrder.Group(draw.Parameters)) : 0;
            var slotDraws = draws.Where(draw => RenderTargets.Slot(draw.Parameters) == slot)
                .OrderBy(GroupOf)
                .ThenBy(draw => DrawOrder.Order(draw.Parameters))
                .ToArray();
            var groupCounts = slotDraws.GroupBy(GroupOf).ToDictionary(g => g.Key, g => g.Count());
            var groupOffsets = new Dictionary<int, int>();
            var children = slotDraws
                .Select((draw, idx) =>
                {
                    var groupIdx = GroupOf(draw);
                    var posInGroup = groupOffsets.GetValueOrDefault(groupIdx);
                    groupOffsets[groupIdx] = posInGroup + 1;
                    return DrawStage(draw, number[draw], idx > 0) with
                    {
                        TargetSlot = slot,
                        GroupIndex = groupIdx,
                        SiblingIndex = posInGroup,
                        SiblingCount = groupCounts[groupIdx]
                    };
                }).ToArray();
            var target = TargetStage(text, slot, !direct && items.Count > 0, !graph.IsReadOnly) with
            {
                CanAddRenderer = !graph.IsReadOnly,
                Children = children
            };
            items.Add(target);
        }

        // Constraint and Topology have no node of their own here: they go with the particle.
        var particleFaded = particlePath.Count > 0 && graph.FadedNodes.Contains(particlePath[^1]);
        CpuParticleFlowStage Faded(CpuParticleFlowStage stage) => stage with
        {
            IsFaded = stage.Node is { } node ? graph.FadedNodes.Contains(node.Id) : particleFaded && !stage.IsTarget,
            Children = stage.Children?.Select(Faded).ToArray()
        };
        StageList.ItemsSource = graph.FadedNodes.Count == 0 ? items : items.Select(Faded).ToList();

        CpuParticleFlowStage Stage(GraphNodeViewModel? node, string title, string detail, string action, bool hasPredecessor) =>
            new(node, title, detail, action, hasPredecessor, node is not null && ReferenceEquals(node, graph.SelectedNode));

        CpuParticleFlowStage DrawStage(GraphNodeViewModel draw, int index, bool hasPredecessor)
        {
            var topology = RibbonRendererSchema.Is(draw.Definition.Kind)
                ? draw.Parameters?.FirstOrDefault(p => p.Id == TopologyLayer.DrawParameter)?.Value is { ValueKind: System.Text.Json.JsonValueKind.String } value ? value.GetString() : null
                : null;
            if (RibbonRendererSchema.Is(draw.Definition.Kind) && direct && string.IsNullOrEmpty(topology))
            {
                // A Direct Ribbon Renderer without a ◆ topology: the point list on its Points pin, placed by its Render Graph.
                return new(draw, $"{index}. {draw.Name}", text.Get("DirectDraw.Ribbon.Detail"),
                    text.Get("Cpu.RenderGraph.Open"), hasPredecessor, ReferenceEquals(draw, graph.SelectedNode), IsDraw: true,
                    CanRemove: !graph.IsReadOnly, RemoveText: text.Get("Cpu.Flow.RemoveRenderer"));
            }
            if (RibbonRendererSchema.Is(draw.Definition.Kind))
            {
                // A Ribbon renderer draws the ◆ topology it names (selected by clicking the card); its Render Graph
                // places each strip point (#127).
                return new(draw, $"{index}. {draw.Name}",
                    string.IsNullOrEmpty(topology) ? text.Get("Particle.Ribbon.NoTopology") : text.Get("Particle.Ribbon.Draws", "◆ " + topology),
                    text.Get("Cpu.RenderGraph.Open"), hasPredecessor, ReferenceEquals(draw, graph.SelectedNode), IsDraw: true,
                    CanRemove: !graph.IsReadOnly, RemoveText: text.Get("Cpu.Flow.RemoveRenderer"));
            }
            var detail = string.IsNullOrEmpty(draw.CpuSpriteDrawSummary)
                ? text.Get("Cpu.Flow.DrawDetail")
                : $"{draw.CpuSpriteDrawSummary} — {text.Get("Cpu.Flow.DrawDetail")}";
            return new(draw, $"{index}. {draw.Name}", detail, text.Get("Cpu.RenderGraph.Open"), hasPredecessor,
                ReferenceEquals(draw, graph.SelectedNode), IsDraw: true,
                CanRemove: !graph.IsReadOnly, RemoveText: text.Get("Cpu.Flow.RemoveRenderer"));
        }
    }

    /// <summary>A Target card: its title and detail come from the target-card definition and the project's slot.</summary>
    internal static CpuParticleFlowStage TargetStage(LocalizationService text, string? slot, bool hasPredecessor, bool canRemove = false)
    {
        var card = RenderTargets.Card(RenderTargets.Kind(slot));
        var label = string.IsNullOrEmpty(card.DisplayNameKey) ? card.Name : text.Get(card.DisplayNameKey);
        var definition = RenderTargets.FindSlot(slot);
        var detail = slot is null ? text.Get("RenderTarget.Flow.FramebufferDetail")
            : definition is null ? text.Get("RenderTarget.Flow.UnknownSlot", slot)
            : text.Get("RenderTarget.Flow.SlotDetail", definition.Blend, RenderTargets.ChannelSummary(definition));
        return new(null, slot is null ? text.Get("RenderTarget.Flow.Target", label) : text.Get("RenderTarget.Flow.TargetSlot", label, slot),
            detail, "", hasPredecessor, false, CanRemove: canRemove && card.Removable, RemoveText: text.Get("RenderTarget.Flow.RemoveTarget"))
        {
            IsTarget = true,
            TargetSlot = slot,
            AddRendererText = text.Get("Cpu.Flow.AddRenderer")
        };
    }

    private static (GraphWorkspaceViewModel? Graph, GraphNodeViewModel? Node) Owner(GraphWorkspaceViewModel overview)
    {
        var path = overview.CurrentGraphPath;
        if (path.Count == 0) return (null, null);
        var graph = overview.WorkspaceAtPath(path.Take(path.Count - 1).ToArray());
        return (graph, graph.Nodes.FirstOrDefault(node => node.Id == path[^1]));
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
            sender is not Border { DataContext: CpuParticleFlowStage stage } card)
            return;
        if (stage.Node is { } node && graph.Nodes.Contains(node))
        {
            graph.SelectNode(node);
            if (e.GetCurrentPoint(card).Properties.IsLeftButtonPressed &&
                stage.IsDraw && !graph.IsReadOnly && stage.SiblingCount > 1 &&
                e.Source is Visual v && !v.GetSelfAndVisualAncestors().OfType<Button>().Any() &&
                card.FindAncestorOfType<ItemsControl>() is { } list)
            {
                _dragCard = card;
                _dragStage = stage;
                _dragStart = e.GetPosition(list);
                _isDragging = false;
            }
            e.Handled = true;
        }
    }

    private void OnStageCardPointerMoved(object? sender, PointerEventArgs e)
    {
        if (_dragCard is not { } card || _dragStart is not { } start || card.FindAncestorOfType<ItemsControl>() is not { } list)
            return;
        if (!e.GetCurrentPoint(list).Properties.IsLeftButtonPressed)
        {
            ClearDragState();
            return;
        }
        var current = e.GetPosition(list);
        if (!_isDragging && (Math.Abs(current.X - start.X) > 6 || Math.Abs(current.Y - start.Y) > 6))
        {
            _isDragging = true;
            Controls.CardDrag.Begin(card);
            e.Pointer.Capture(card);
        }
    }

    private void OnStageCardPointerReleased(object? sender, PointerReleasedEventArgs e)
    {
        if (!_isDragging || _dragCard is not { } card || _dragStage is not { Node: { } draw } stage ||
            _graph is not { IsReadOnly: false } graph || card.FindAncestorOfType<ItemsControl>() is not { } list)
        {
            ClearDragState();
            return;
        }
        var dropY = e.GetPosition(list).Y;
        var cards = list.GetVisualDescendants().OfType<Border>()
            .Where(b => b.Classes.Contains("cpu-flow-stage") && b.DataContext is CpuParticleFlowStage s && s.IsDraw && s.GroupIndex == stage.GroupIndex)
            .ToArray();
        var targetIndex = stage.SiblingIndex;
        for (var i = 0; i < cards.Length; i++)
        {
            var topLeft = cards[i].TranslatePoint(new Point(0, 0), list);
            if (topLeft is not { } tl) continue;
            var top = tl.Y;
            var bottom = top + cards[i].Bounds.Height;
            if (dropY >= top && dropY <= bottom) { targetIndex = i; break; }
            if (dropY < top) { targetIndex = i; break; }
            targetIndex = i;
        }
        ClearDragState();
        e.Pointer.Capture(null);
        if (targetIndex != stage.SiblingIndex)
        {
            MoveCpuRenderer(graph, draw, stage.TargetSlot, targetIndex);
            e.Handled = true;
        }
    }

    private void ClearDragState()
    {
        if (_dragCard is not null) Controls.CardDrag.End(_dragCard);
        _dragCard = null;
        _dragStage = null;
        _dragStart = null;
        _isDragging = false;
    }

    private void OnStageContextRequested(object? sender, ContextRequestedEventArgs e)
    {
        if (_graph is not { IsCpuParticleOverview: true, IsReadOnly: false } graph ||
            sender is not Control { DataContext: CpuParticleFlowStage stage } target)
            return;
        var menu = new ContextMenu();
        if (stage.IsTarget && stage.CanRemove)
        {
            var removeTarget = new MenuItem { Header = stage.RemoveText };
            removeTarget.Click += (_, _) =>
            {
                var renderers = graph.Nodes.Where(node => (CpuParticleSchema.IsRenderer(node.Definition.Kind) ||
                    RibbonRendererSchema.Is(node.Definition.Kind)) && RenderTargets.Slot(node.Parameters) == stage.TargetSlot).ToArray();
                graph.RunAuthoringAction(() => { foreach (var renderer in renderers) RemoveRenderer(graph, renderer); });
            };
            menu.Items.Add(removeTarget);
        }
        else if (stage.IsDraw && stage.Node is { } draw && graph.Nodes.Contains(draw))
        {
            var text = LocalizationService.Shared;
            var moveUp = new MenuItem { Header = text.Get("DrawOrder.MoveUp"), IsEnabled = stage.SiblingIndex > 0 };
            moveUp.Click += (_, _) => MoveCpuRenderer(graph, draw, stage.TargetSlot, stage.SiblingIndex - 1);
            var moveDown = new MenuItem { Header = text.Get("DrawOrder.MoveDown"), IsEnabled = stage.SiblingIndex + 1 < stage.SiblingCount };
            moveDown.Click += (_, _) => MoveCpuRenderer(graph, draw, stage.TargetSlot, stage.SiblingIndex + 1);
            var remove = new MenuItem { Header = stage.RemoveText, IsEnabled = stage.CanRemove };
            remove.Click += (_, _) => graph.RunAuthoringAction(() => RemoveRenderer(graph, draw));
            menu.Items.Add(moveUp);
            menu.Items.Add(moveDown);
            menu.Items.Add(new Separator());
            menu.Items.Add(remove);
        }
        if (menu.Items.Count == 0) return;
        target.ContextMenu = menu;
        menu.Open(target);
        e.Handled = true;
    }

    private static void MoveCpuRenderer(GraphWorkspaceViewModel graph, GraphNodeViewModel draw, string? slot, int targetIndex) =>
        graph.MoveDrawOrderEntry(draw.Id, slot, null, targetIndex);

    private void OnStageClick(object? sender, RoutedEventArgs e)
    {
        if (_graph is { } owner && sender is Button { Tag: CpuParticleFlowStage { IsTopology: var topology, IsConstraint: var constraint } } && (topology || constraint) &&
            owner.CurrentGraphPath is { Count: > 0 } path)
        {
            var parent = path.Take(path.Count - 1).ToArray();
            owner.RunAuthoringAction(() => _ = constraint ? owner.Document.EnterParticleConstraint(parent, path[^1])
                : owner.Document.EnterParticleTopology(parent, path[^1]));
            owner.Document.ActivateEditingWorkspace();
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
        // Ribbon renderers too (#127): a Direct Draw Ribbon card and a CPU particle's Ribbon renderer.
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
        // + Add Renderer of one Target card: every renderer whose definition declares a card for this place (a CPU
        // particle or a Direct Draw) that this Target can take, named and labelled by that card: project-defined
        // renderers appear the same way.
        var slot = (sender as Control)?.DataContext is CpuParticleFlowStage { IsTarget: true } target ? target.TargetSlot : null;
        var context = graph.IsDirectDrawOverview ? RendererCardContext.DirectDraw : RendererCardContext.CpuParticle;
        string Label(RendererCard card) => string.IsNullOrEmpty(card.DisplayNameKey) ? card.Name : text.Get(card.DisplayNameKey);
        var renderers = RendererCardContext.Offered(graph.AvailableNodeDefinitions, context, Label, RenderTargets.Kind(slot));
        if (renderers.Count == 0) return;
        if (sender is not Button anchor)
        {
            AddRenderer(graph, renderers[0], renderers[0].Card(context)!.Name, slot);
            return;
        }
        var menu = new MenuFlyout();
        foreach (var def in renderers)
        {
            var card = def.Card(context)!;
            var item = new MenuItem { Header = Label(card), Tag = def };
            Controls.NotDrawnMark.Put(item, graph.NotDrawnKind(def, slot));
            item.Click += (_, _) => AddRenderer(graph, def, card.Name, slot);
            menu.Items.Add(item);
        }
        anchor.Flyout = menu;
        menu.ShowAt(anchor);
    }

    // + Add Target: a Render Texture target for one of the project's free slots, created with its first renderer
    // (a Target exists while it holds a renderer; at most one per slot here).
    private void OnAddTargetClick(object? sender, RoutedEventArgs e)
    {
        if (_graph is not { IsCpuParticleOverview: true, IsReadOnly: false } graph || sender is not Button anchor) return;
        var text = LocalizationService.Shared;
        var context = graph.IsDirectDrawOverview ? RendererCardContext.DirectDraw : RendererCardContext.CpuParticle;
        string Label(RendererCard card) => string.IsNullOrEmpty(card.DisplayNameKey) ? card.Name : text.Get(card.DisplayNameKey);
        var menu = BuildAddTargetMenu(graph.Nodes.Where(node => CpuParticleSchema.IsRenderer(node.Definition.Kind) ||
                RibbonRendererSchema.Is(node.Definition.Kind)).Select(node => RenderTargets.Slot(node.Parameters)),
            kind => RendererCardContext.Offered(graph.AvailableNodeDefinitions, context, Label, kind),
            def => Label(def.Card(context)!), (def, slot) => AddRenderer(graph, def, def.Card(context)!.Name, slot), graph.NotDrawnKind);
        anchor.Flyout = menu;
        menu.ShowAt(anchor);
    }

    /// <summary>
    /// + Add Target's menu: the Framebuffer when the place has none, then Render Texture ▸ each free slot, each with the
    /// renderers that Target takes (at most one Framebuffer and one Target per slot per place).
    /// </summary>
    internal static MenuFlyout BuildAddTargetMenu(IEnumerable<string?> slotsInUse,
        Func<string, IReadOnlyList<GraphNodeDefinition>> renderers, Func<GraphNodeDefinition, string> label,
        Action<GraphNodeDefinition, string?> add, Func<GraphNodeDefinition, string?, NotDrawnState?>? notDrawn = null)
    {
        var text = LocalizationService.Shared;
        var used = slotsInUse.ToArray();
        var menu = new MenuFlyout();
        string CardLabel(string kind)
        {
            var card = RenderTargets.Card(kind);
            return string.IsNullOrEmpty(card.DisplayNameKey) ? card.Name : text.Get(card.DisplayNameKey);
        }
        void Item(string header, string tag, string? slot)
        {
            var offered = renderers(RenderTargets.Kind(slot));
            var targetItem = new MenuItem { Header = header, Tag = tag, IsEnabled = offered.Count > 0 };
            foreach (var def in offered)
            {
                var item = new MenuItem { Header = label(def), Tag = def };
                Controls.NotDrawnMark.Put(item, notDrawn?.Invoke(def, slot));
                item.Click += (_, _) => add(def, slot);
                targetItem.Items.Add(item);
            }
            menu.Items.Add(targetItem);
        }
        if (RenderTargets.FramebufferFree(used)) Item(CardLabel(RenderTargets.Framebuffer), RenderTargets.Framebuffer, null);
        var free = RenderTargets.FreeSlots(used);
        foreach (var slot in free)
            Item(text.Get("RenderTarget.Flow.AddTargetRenderer", CardLabel(RenderTargets.RenderTexture), slot.Name), slot.Name, slot.Name);
        if (menu.Items.Count == 0) menu.Items.Add(new MenuItem { Header = text.Get("RenderTarget.Flow.NoFreeSlot"), IsEnabled = false });
        return menu;
    }

    internal static void AddRenderer(GraphWorkspaceViewModel graph, GraphNodeDefinition drawDef, string? customName = null, string? slot = null)
    {
        var count = graph.Nodes.Count(n => CpuParticleSchema.IsRenderer(n.Definition.Kind) || RibbonRendererSchema.Is(n.Definition.Kind));
        graph.RunAuthoringAction(() =>
        {
            var node = graph.CreateNode(drawDef.Kind, 720, 80 + count * 180);
            if (!string.IsNullOrEmpty(customName)) node.Name = customName;
            if (!string.IsNullOrEmpty(slot))
            {
                graph.SetParameter(node, RenderTargets.ParameterId, System.Text.Json.JsonSerializer.SerializeToElement(slot));
                graph.AppendToDrawOrder(node); // #130: the end of the slot's Draw Stack section
            }
            // #181: every card, Ribbon included, takes its Material (and Model) through the container's pins.
            graph.WireRendererInputs(node);
            graph.SelectNode(node);
        });
    }

    private static void RemoveRenderer(GraphWorkspaceViewModel graph, GraphNodeViewModel draw) => graph.DeleteRendererCard(draw);
}
