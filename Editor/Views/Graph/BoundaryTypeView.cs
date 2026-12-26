using Avalonia.Automation;
using Avalonia.Controls;
using Avalonia.Layout;
using Avalonia.Media;
using Avalonia.Threading;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;

namespace LiberaFx.Views.Graph;

/// <summary>#361: the Type of an input or output card in the Inspector.</summary>
public sealed class BoundaryTypeView : UserControl
{
    private readonly GraphWorkspaceViewModel _graph;
    private readonly Guid _node;
    private readonly StackPanel _rows = new() { Spacing = 4 };
    private bool _attached, _queued;

    public BoundaryTypeView(GraphWorkspaceViewModel graph, Guid node)
    {
        (_graph, _node, Content) = (graph, node, _rows);
        AttachedToVisualTree += (_, _) =>
        {
            _attached = true;
            _graph.History.StateChanged += OnChanged;
            LocalizationService.Shared.LanguageChanged += OnChanged;
            Refresh();
        };
        DetachedFromVisualTree += (_, _) =>
        {
            _attached = false;
            _graph.History.StateChanged -= OnChanged;
            LocalizationService.Shared.LanguageChanged -= OnChanged;
        };
        Refresh();
    }

    public bool Shows(GraphWorkspaceViewModel graph, Guid node) => ReferenceEquals(graph, _graph) && node == _node;

    private void OnChanged(object? sender, EventArgs e)
    {
        if (_queued) return;
        _queued = true;
        Dispatcher.UIThread.Post(() => { _queued = false; if (_attached) Refresh(); });
    }

    private GraphNodeViewModel? Node => _graph.Nodes.FirstOrDefault(node => node.Id == _node);

    private void Refresh()
    {
        _rows.Children.Clear();
        if (Node is not { } node) return;
        var types = _graph.BoundaryChoices(node);
        var type = new ComboBox
        {
            Name = "BoundaryType", ItemsSource = types.Select(GraphWorkspaceViewModel.BoundaryTypeLabel).ToArray(),
            SelectedIndex = types.ToList().FindIndex(item => item.Kind == node.BaseDefinition.Kind),
            IsEnabled = !_graph.IsReadOnly && !node.IsLocked, HorizontalAlignment = HorizontalAlignment.Stretch
        };
        var title = LocalizationService.Shared.Get("Editor.BoundaryType");
        AutomationProperties.SetName(type, title);
        type.SelectionChanged += (_, _) =>
        {
            if (type.SelectedIndex >= 0 && Node is { } current && types[type.SelectedIndex].Kind is var next && next != current.BaseDefinition.Kind)
                _graph.RunAuthoringAction(() => _graph.SetBoundaryType(current, next));
        };
        var row = new Grid { ColumnDefinitions = new ColumnDefinitions("*,2*"), ColumnSpacing = 6 };
        Grid.SetColumn(type, 1);
        row.Children.AddRange([new TextBlock { Text = title, VerticalAlignment = VerticalAlignment.Center }, type]);
        _rows.Children.Add(row);
        _rows.Children.Add(new TextBlock { Text = LocalizationService.Shared.Get("Editor.BoundaryType.Hint"), TextWrapping = TextWrapping.Wrap, Opacity = 0.7 });
    }
}
