using System.Collections.ObjectModel;
using System.Collections.Specialized;
using System.ComponentModel;
using Avalonia.Threading;
using CommunityToolkit.Mvvm.ComponentModel;
using CommunityToolkit.Mvvm.Input;
using Dock.Model.Mvvm.Controls;
using LiberaFx.Models.Graph;
using LiberaFx.Converter.Cpu;
using LiberaFx.Services.Preview;
using LiberaFx.ViewModels.Graph;

namespace LiberaFx.ViewModels.Panels;

public sealed partial class OutlinerViewModel : Tool
{
    private readonly ActiveGraphProvider _activeGraph;
    private readonly PreviewVisibilityState? _previewVisibility;
    private GraphWorkspaceViewModel _graph;
    private string _searchText = string.Empty;
    private bool _showOnlyRenderNodes;
    private bool _refreshPending;
    private bool _refreshing;
    private OutlinerNode? _selectedNode;
    private Dictionary<Guid, OutlinerNode> _nodesById = [];

    public ObservableCollection<OutlinerNode> Nodes { get; } = [];
    public GraphWorkspaceViewModel Graph => _graph;
    /// <summary>#391: the quality levels whose draws keep their full strength.</summary>
    public QualityViewState? QualityView { get; }
    public bool ShowOnlyRenderNodes
    {
        get => _showOnlyRenderNodes;
        set
        {
            if (SetProperty(ref _showOnlyRenderNodes, value))
                Refresh();
        }
    }
    public bool HasActiveVisibilityFilter => _previewVisibility?.HasActiveFilter == true;
    public OutlinerNode? SelectedNode
    {
        get => _selectedNode;
        set
        {
            if (SetProperty(ref _selectedNode, value) && !_refreshing && value is not null)
                Select(value);
        }
    }

    public string SearchText
    {
        get => _searchText;
        set
        {
            if (SetProperty(ref _searchText, value ?? string.Empty))
                Refresh();
        }
    }

    public OutlinerViewModel(ActiveGraphProvider activeGraph, PreviewVisibilityState? previewVisibility = null, QualityViewState? qualityView = null)
    {
        QualityView = qualityView;
        _activeGraph = activeGraph;
        _previewVisibility = previewVisibility;
        _graph = activeGraph.Graph;
        _activeGraph.PropertyChanged += OnActiveGraphChanged;
        if (_previewVisibility is not null)
            _previewVisibility.Changed += OnPreviewVisibilityChanged;
        Subscribe();
        Refresh();
    }

    [RelayCommand]
    private void ClearVisibilityFilters() => _previewVisibility?.Clear();

    private void OnPreviewVisibilityChanged(object? sender, EventArgs e)
    {
        OnPropertyChanged(nameof(HasActiveVisibilityFilter));
        foreach (var node in _nodesById.Values) node.NotifyVisibilityChanged();
    }

    public void Select(OutlinerNode node) => _graph.NavigateToNode(node.ParentPath, node.Id);

    private void OnActiveGraphChanged(object? sender, PropertyChangedEventArgs e)
    {
        if (e.PropertyName != nameof(ActiveGraphProvider.Graph)) return;
        Unsubscribe();
        _graph = _activeGraph.Graph;
        Subscribe();
        OnPropertyChanged(nameof(Graph));
        ScheduleRefresh();
    }

    private void Subscribe()
    {
        _graph.History.StateChanged += OnHistoryChanged;
        _graph.Breadcrumbs.CollectionChanged += OnBreadcrumbsChanged;
        _graph.PropertyChanged += OnGraphChanged;
    }

    private void Unsubscribe()
    {
        _graph.History.StateChanged -= OnHistoryChanged;
        _graph.Breadcrumbs.CollectionChanged -= OnBreadcrumbsChanged;
        _graph.PropertyChanged -= OnGraphChanged;
    }

    private void OnHistoryChanged(object? sender, EventArgs e) => ScheduleRefresh();
    private void OnGraphChanged(object? sender, PropertyChangedEventArgs e)
    {
        if (e.PropertyName == nameof(GraphWorkspaceViewModel.SelectedNode) && !_refreshing)
            SyncSelection();
        else if (e.PropertyName == nameof(GraphWorkspaceViewModel.FadedNodes))
            foreach (var node in _nodesById.Values) node.IsFaded = _graph.FadedNodes.Contains(node.Id);
    }

    private void OnBreadcrumbsChanged(object? sender, NotifyCollectionChangedEventArgs e) => ScheduleRefresh();

    private void ScheduleRefresh()
    {
        if (_refreshPending) return;
        _refreshPending = true;
        Dispatcher.UIThread.Post(() =>
        {
            _refreshPending = false;
            Refresh();
        }, DispatcherPriority.Background);
    }

    private void Refresh()
    {
        var search = SearchText.Trim();
        var root = _graph.CreateSnapshot();
        var current = new Dictionary<Guid, OutlinerNode>();
        _refreshing = true;
        try
        {
            var nodes = BuildNodes(root, [], search, current);
            Reconcile(Nodes, nodes);
            _nodesById = current;
        }
        finally
        {
            _refreshing = false;
        }
        SyncSelection();
    }

    private void SyncSelection()
    {
        var id = _graph.SelectedNode?.Id;
        var node = id is { } value && _nodesById.TryGetValue(value, out var item) ? item : null;
        _refreshing = true;
        try { SelectedNode = node; }
        finally { _refreshing = false; }
    }

    private IReadOnlyList<OutlinerNode> BuildNodes(GraphSnapshot graph, Guid[] path, string search,
        Dictionary<Guid, OutlinerNode> current)
    {
        var result = new List<OutlinerNode>();
        foreach (var node in graph.Nodes)
        {
            if (node.ExpressionOwner is not null) continue;
            var children = node.ChildGraph is null || ProceduralGraph.IsOwner(node.Kind) // its card editor shows the stages
                ? []
                : BuildNodes(node.ChildGraph, [.. path, node.Id], search, current);
            var toggleable = PreviewVisibilityFilter.IsToggleable(node.Kind);
            var matchesSearch = search.Length == 0 ||
                node.Name.Contains(search, StringComparison.OrdinalIgnoreCase) ||
                children.Count > 0 ||
                GraphNodeDefinition.TryFind(node.Kind.Value, out var definition) &&
                definition!.Name.Contains(search, StringComparison.OrdinalIgnoreCase);
            var matchesFilter = !_showOnlyRenderNodes || toggleable || children.Count > 0;
            if (matchesSearch && matchesFilter)
            {
                var item = _nodesById.GetValueOrDefault(node.Id) ?? new OutlinerNode(node.Id, _previewVisibility);
                item.Update(node.Name, GraphNodeDefinition.DisplayPortType(node.PortType), path, toggleable);
                item.IsFaded = _graph.FadedNodes.Contains(node.Id);
                Reconcile(item.Children, children);
                current[node.Id] = item;
                result.Add(item);
            }
        }
        return result;
    }

    private static void Reconcile(ObservableCollection<OutlinerNode> target, IReadOnlyList<OutlinerNode> desired)
    {
        for (var index = target.Count - 1; index >= 0; index--)
            if (!desired.Contains(target[index])) target.RemoveAt(index);
        for (var index = 0; index < desired.Count; index++)
        {
            var oldIndex = target.IndexOf(desired[index]);
            if (oldIndex < 0) target.Insert(index, desired[index]);
            else if (oldIndex != index) target.Move(oldIndex, index);
        }
    }
}

public sealed class OutlinerNode(Guid id, PreviewVisibilityState? previewVisibility = null) : ObservableObject
{
    private string _name = string.Empty;
    private string _portType = string.Empty;
    private bool _isVisibilityToggleable;
    public Guid Id { get; } = id;
    public string Name { get => _name; private set => SetProperty(ref _name, value); }
    public string PortType { get => _portType; private set => SetProperty(ref _portType, value); }
    public bool IsVisibilityToggleable { get => _isVisibilityToggleable; private set => SetProperty(ref _isVisibilityToggleable, value); }
    /// <summary>Drawn at none of the checked quality levels: half transparent, as its card.</summary>
    public bool IsFaded { get => _isFaded; internal set => SetProperty(ref _isFaded, value); }
    private bool _isFaded;
    public bool IsSolo
    {
        get => previewVisibility?.IsSolo(Id) == true;
        set
        {
            if (IsSolo != value) previewVisibility?.ToggleSolo(Id);
            OnPropertyChanged();
        }
    }
    public bool IsMuted
    {
        get => previewVisibility?.IsMuted(Id) == true;
        set
        {
            if (IsMuted != value) previewVisibility?.ToggleMute(Id);
            OnPropertyChanged();
        }
    }
    public Guid[] ParentPath { get; private set; } = [];
    public ObservableCollection<OutlinerNode> Children { get; } = [];

    internal void Update(string name, string portType, Guid[] path, bool isVisibilityToggleable)
    {
        Name = name;
        PortType = portType;
        ParentPath = path;
        IsVisibilityToggleable = isVisibilityToggleable;
        NotifyVisibilityChanged();
    }

    internal void NotifyVisibilityChanged()
    {
        OnPropertyChanged(nameof(IsSolo));
        OnPropertyChanged(nameof(IsMuted));
    }
}
