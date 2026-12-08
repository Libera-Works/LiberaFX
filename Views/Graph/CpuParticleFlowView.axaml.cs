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
    bool IsDraw = false, bool CanRemove = false, string RemoveText = "", bool IsTopology = false)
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
        // 4. Topology: the particle's own Topology Graph (Trail / Chain / Radial from this particle).
        var particlePath = graph.CurrentGraphPath;
        if (!direct)
        {
            var topologyNames = particlePath.Count > 0 ? graph.ParticleTopologyNames(particlePath[^1]) : [];
            items.Add(new(null, $"4. {text.Get("Particle.Topology.Title")}",
                topologyNames.Count == 0 ? text.Get("Particle.Topology.Empty") : text.Get("Particle.Topology.Names", string.Join(", ", topologyNames.Select(name => "◆ " + name))),
                text.Get("Layers.EditGraph"), true, false, IsTopology: true));
        }
        var first = direct ? 1 : 5;
        var draws = graph.Nodes.Where(item => CpuParticleSchema.IsRenderer(item.Definition.Kind) ||
            CpuParticleSchema.IsRibbonRenderer(item.Definition.Kind)).ToArray();
        for (var i = 0; i < draws.Length; i++)
        {
            var draw = draws[i];
            if (CpuParticleSchema.IsRibbonRenderer(draw.Definition.Kind) && direct)
            {
                // A Direct Draw Ribbon card: the point list on its Points pin, placed by its Render Graph.
                items.Add(new(draw, $"{first + i}. {draw.Name}", text.Get("DirectDraw.Ribbon.Detail"),
                    text.Get("Cpu.RenderGraph.Open"), i > 0, ReferenceEquals(draw, graph.SelectedNode), IsDraw: true,
                    CanRemove: !graph.IsReadOnly && draws.Length > 1, RemoveText: text.Get("Cpu.Flow.RemoveRenderer")));
                continue;
            }
            if (CpuParticleSchema.IsRibbonRenderer(draw.Definition.Kind))
            {
                // A Ribbon renderer draws the ◆ topology it names; it has no Render Graph to open.
                var name = draw.Parameters?.FirstOrDefault(p => p.Id == TopologyLayer.DrawParameter)?.Value is { ValueKind: System.Text.Json.JsonValueKind.String } value ? value.GetString() : null;
                items.Add(new(draw, $"{first + i}. {draw.Name}",
                    string.IsNullOrEmpty(name) ? text.Get("Particle.Ribbon.NoTopology") : text.Get("Particle.Ribbon.Draws", "◆ " + name),
                    text.Get("Particle.Ribbon.Select"), true, ReferenceEquals(draw, graph.SelectedNode), IsDraw: true,
                    CanRemove: !graph.IsReadOnly, RemoveText: text.Get("Cpu.Flow.RemoveRenderer")));
                continue;
            }
            var detail = string.IsNullOrEmpty(draw.CpuSpriteDrawSummary)
                ? text.Get("Cpu.Flow.DrawDetail")
                : $"{draw.CpuSpriteDrawSummary} — {text.Get("Cpu.Flow.DrawDetail")}";
            items.Add(new(draw, $"{first + i}. {draw.Name}", detail, text.Get("Cpu.RenderGraph.Open"), !direct || i > 0,
                ReferenceEquals(draw, graph.SelectedNode), IsDraw: true,
                CanRemove: !graph.IsReadOnly && draws.Length > 1, RemoveText: text.Get("Cpu.Flow.RemoveRenderer")));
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
        if (stage.Node is { } node && graph.Nodes.Contains(node))
        {
            graph.SelectNode(node);
            e.Handled = true;
        }
    }

    private void OnStageClick(object? sender, RoutedEventArgs e)
    {
        if (_graph is { } owner && sender is Button { Tag: CpuParticleFlowStage { IsTopology: true } } &&
            owner.CurrentGraphPath is { Count: > 0 } path)
        {
            var parent = path.Take(path.Count - 1).ToArray();
            owner.RunAuthoringAction(() => owner.Document.EnterParticleTopology(parent, path[^1]));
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
        // A particle's Ribbon renderer is selected (it names a topology); a Direct Draw Ribbon card opens its Render Graph.
        if (CpuParticleSchema.IsStage(node.Definition.Kind) || ParticleEmission.IsStage(node.Definition.Kind) ||
            RenderGraphSchema.IsRenderer(node.Definition.Kind) &&
            (!CpuParticleSchema.IsRibbonRenderer(node.Definition.Kind) || graph.IsDirectDrawOverview))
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
        // In a Direct Draw the cards are "Direct ... Renderer" (DirectDrawSchema.CardName).
        var direct = graph.IsDirectDrawOverview;
        string Label(GraphNodeDefinition def) =>
            direct && DirectDrawSchema.CardName(def.Kind) is not null ? text.Get(DirectDrawSchema.CardNameKey(def.Kind)) :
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
            item.Click += (_, _) => AddRenderer(graph, def, direct ? DirectDrawSchema.CardName(def.Kind) : null);
            menu.Items.Add(item);
        }
        // Ribbon: in a particle it draws a ◆ topology of the particle (empty until the user picks one);
        // in a Direct Draw it draws the point list wired to its Points pin.
        var ribbonDefinition = GraphNodeDefinition.Find(TopologyLayer.DrawKind)!;
        var ribbonItem = new MenuItem { Header = direct ? Label(ribbonDefinition) : text.Get("Particle.Ribbon.Cpu") };
        ribbonItem.Click += (_, _) => AddRenderer(graph, ribbonDefinition, direct ? DirectDrawSchema.CardName(ribbonDefinition.Kind)
            : text.GetEnglishOrDefault("Particle.Ribbon.Cpu", "CPU Ribbon Renderer"));
        menu.Items.Add(ribbonItem);
        anchor.Flyout = menu;
        menu.ShowAt(anchor);
    }

    private static void AddRenderer(GraphWorkspaceViewModel graph, GraphNodeDefinition drawDef, string? customName = null)
    {
        var count = graph.Nodes.Count(n => CpuParticleSchema.IsRenderer(n.Definition.Kind) || CpuParticleSchema.IsRibbonRenderer(n.Definition.Kind));
        graph.RunAuthoringAction(() =>
        {
            var node = graph.CreateNode(drawDef.Kind, 720, 80 + count * 180);
            if (!string.IsNullOrEmpty(customName)) node.Name = customName;
            // A Ribbon takes its points (and in a Direct Draw nothing else) from pins, not Material inputs.
            if (!CpuParticleSchema.IsRibbonRenderer(drawDef.Kind)) WireRendererInputs(graph, node);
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
            sender is not Button { DataContext: CpuParticleFlowStage { Node: { } draw, CanRemove: true } } ||
            !graph.Nodes.Contains(draw))
        {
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
}
