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
    bool IsDraw = false, bool CanRemove = false)
{
    public bool CanActivate => Node is not null;
    public Control? BindingEditor { get; init; }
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
        }
        if (subscribe)
        {
            LocalizationService.Shared.LanguageChanged += OnLanguageChanged;
            if (_graph is not null)
            {
                _graph.Nodes.CollectionChanged += OnNodesChanged;
                _graph.Connections.CollectionChanged += OnConnectionsChanged;
                _graph.PropertyChanged += OnGraphChanged;
            }
        }
    }

    private void OnLanguageChanged(object? sender, EventArgs e) => RefreshStages();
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
            Stage(graph.Nodes.FirstOrDefault(item => CpuParticleSchema.Name(item.Definition.Kind) == "CpuParticleSpawn"),
                $"1. {text.Get("Cpu.Flow.Spawn")}", text.Get("Cpu.Flow.SpawnDetail"), text.Get("Cpu.Flow.OpenStage"), false),
            Stage(graph.Nodes.FirstOrDefault(item => CpuParticleSchema.Name(item.Definition.Kind) == "CpuParticleUpdate"),
                $"2. {text.Get("Cpu.Flow.Update")}", text.Get("Cpu.Flow.UpdateDetail"), text.Get("Cpu.Flow.OpenStage"), true)
        };
        var draws = graph.Nodes.Where(item => CpuParticleSchema.IsRenderer(item.Definition.Kind)).ToArray();
        for (var i = 0; i < draws.Length; i++)
        {
            var draw = draws[i];
            var title = draws.Length == 1
                ? $"3. {text.Get("Cpu.Flow.Draw")}"
                : $"{3 + i}. {text.Get("Cpu.Flow.Draw")} #{i + 1}";
            var detail = string.IsNullOrEmpty(draw.CpuSpriteDrawSummary)
                ? text.Get("Cpu.Flow.DrawDetail")
                : $"{draw.CpuSpriteDrawSummary} — {text.Get("Cpu.Flow.DrawDetail")}";
            items.Add(new(draw, title, detail, text.Get("Cpu.Flow.InspectDraw"), true,
                ReferenceEquals(draw, graph.SelectedNode), IsDraw: true, CanRemove: draws.Length > 1 && !graph.IsReadOnly)
            {
                BindingEditor = new ParticleMaterialBindingsView(graph, draw.Id)
            });
        }
        StageList.ItemsSource = items;

        CpuParticleFlowStage Stage(GraphNodeViewModel? node, string title, string detail, string action, bool hasPredecessor) =>
            new(node, title, detail, action, hasPredecessor, node is not null && ReferenceEquals(node, graph.SelectedNode));
    }

    private void OnStageClick(object? sender, RoutedEventArgs e)
    {
        if (_graph is not { } graph ||
            sender is not Button { Tag: CpuParticleFlowStage { Node: { } node } } ||
            !graph.Nodes.Contains(node))
        {
            return;
        }
        graph.ActivateEditingWorkspace();
        if (CpuParticleSchema.IsStage(node.Definition.Kind))
            graph.EnterInlineStage(node);
        else
            graph.SelectNode(node);
    }

    private void OnAddRendererClick(object? sender, RoutedEventArgs e)
    {
        if (_graph is not { IsCpuParticleOverview: true, IsReadOnly: false } graph) return;
        var text = LocalizationService.Shared;
        string Label(GraphNodeDefinition def) =>
            string.IsNullOrEmpty(def.DisplayNameKey) ? def.Name : text.Get(def.DisplayNameKey);
        var renderers = GraphNodeDefinition.All
            .Where(d => d.IsCpuRenderer)
            .OrderBy(d => d.TypeName == "CpuParticleSpriteDraw" ? 0 : d.TypeName == "CpuParticleSpriteAnimationDraw" ? 1 : 2)
            .ThenBy(Label, StringComparer.CurrentCultureIgnoreCase)
            .ToArray();
        if (renderers.Length == 0) return;
        if (renderers.Length == 1 || sender is not Button anchor)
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
        anchor.Flyout = menu;
        menu.ShowAt(anchor);
    }

    private static void AddRenderer(GraphWorkspaceViewModel graph, GraphNodeDefinition drawDef)
    {
        var count = graph.Nodes.Count(n => CpuParticleSchema.IsRenderer(n.Definition.Kind));
        graph.RunAuthoringAction(() =>
        {
            var node = graph.CreateNode(drawDef.Kind, 720, 80 + count * 180);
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

    private void OnAddNoteClick(object? sender, RoutedEventArgs e)
    {
        if (_graph is { IsCpuParticleOverview: true, IsReadOnly: false } graph)
        {
            graph.RunAuthoringAction(() => graph.CreateNode(GraphNodeKind.Comment, 80, 400));
        }
    }
}
