using System.Globalization;
using Avalonia.Controls;
using Avalonia.Layout;
using Avalonia.Media;
using LiberaFx.Models.Graph;
using LiberaFx.ViewModels.Graph;

namespace LiberaFx.Views.Graph;

public sealed class TopologyDagNodeInspectorView : UserControl
{
    private readonly GraphWorkspaceViewModel _graph;
    private readonly Guid _systemId;
    private readonly Guid _topologyId;
    private readonly StackPanel _panel = new() { Spacing = 8 };
    private readonly TextBlock _error = new() { TextWrapping = TextWrapping.Wrap, Foreground = Brushes.OrangeRed };

    public TopologyDagNodeInspectorView(GraphWorkspaceViewModel graph, Guid systemId, Guid topologyId)
    {
        _graph = graph;
        _systemId = systemId;
        _topologyId = topologyId;
        Content = _panel;
        AttachedToVisualTree += (_, _) =>
        {
            _graph.History.StateChanged += OnChanged;
            Refresh();
        };
        DetachedFromVisualTree += (_, _) => _graph.History.StateChanged -= OnChanged;
        Refresh();
    }

    private void OnChanged(object? sender, EventArgs e) => Refresh();

    private void Refresh()
    {
        _panel.Children.Clear();
        _error.Text = string.Empty;
        var system = _graph.Nodes.FirstOrDefault(n => n.Id == _systemId);
        var dag = system is null ? null : ParticleTopologyGraph.ReadEffective(system.Parameters);
        var node = dag?.Nodes.FirstOrDefault(n => n.TopologyId == _topologyId);
        if (system is null || dag is null || node is null)
            return;

        var editable = !_graph.IsReadOnly && !system.IsLocked && !system.IsParameterLocked(ParticleTopologyGraph.ParameterId);

        _panel.Children.Add(new TextBlock { Text = $"Topology Node ({node.Kind})", FontWeight = FontWeight.SemiBold });
        _panel.Children.Add(new TextBlock { Text = $"ID: {node.TopologyId:D}", FontSize = 11, Opacity = 0.7 });

        // Name
        _panel.Children.Add(new TextBlock { Text = "Name" });
        var nameBox = new TextBox { Text = node.Name ?? string.Empty, IsEnabled = editable, MaxLength = 128 };
        nameBox.LostFocus += (_, _) => CommitName(system, nameBox.Text);
        _panel.Children.Add(nameBox);

        // Relation
        _panel.Children.Add(new TextBlock { Text = "Relation ID" });
        var relationBox = new TextBox
        {
            Text = node.Relation.ToString(CultureInfo.InvariantCulture),
            IsEnabled = editable
        };
        relationBox.LostFocus += (_, _) =>
        {
            if (uint.TryParse(relationBox.Text, NumberStyles.Integer, CultureInfo.InvariantCulture, out var rel))
                UpdateNode(system, dag, n => n with { Relation = rel });
            else
                _error.Text = "Relation ID must be a nonnegative integer.";
        };
        _panel.Children.Add(relationBox);

        // Parents summary
        var parentNames = node.ParentTopologyIds
            .Select(pid => dag.Nodes.FirstOrDefault(p => p.TopologyId == pid))
            .Where(p => p is not null)
            .Select(p => string.IsNullOrWhiteSpace(p!.Name) ? p.Kind.ToString() : p.Name!)
            .ToArray();
        _panel.Children.Add(new TextBlock
        {
            Text = parentNames.Length == 0 ? "Parents: (root)" : $"Parents: {string.Join(", ", parentNames)}",
            TextWrapping = TextWrapping.Wrap,
            Opacity = 0.85
        });

        // Mode-specific parameters
        if (node.Kind == ParticleTopologyGraphNodeKind.Filter)
        {
            var filter = node.FilterSettings ?? ParticleTopologyFilterSettings.Default;
            _panel.Children.Add(new TextBlock { Text = "Max Edge Length (0 = unlimited)" });
            var lenBox = new TextBox
            {
                Text = filter.MaxEdgeLength.ToString(CultureInfo.InvariantCulture),
                IsEnabled = editable
            };
            lenBox.LostFocus += (_, _) =>
            {
                if (double.TryParse(lenBox.Text, NumberStyles.Float, CultureInfo.InvariantCulture, out var val) &&
                    double.IsFinite(val) && val >= 0)
                    UpdateNode(system, dag, n => n with { FilterSettings = filter with { MaxEdgeLength = val } });
                else
                    _error.Text = "Max Edge Length must be a finite nonnegative number.";
            };
            _panel.Children.Add(lenBox);
        }
        else if (node.Kind == ParticleTopologyGraphNodeKind.Spatial)
        {
            var s = node.Settings?.SpatialSettings ?? CpuTopologySpatialSettings.Default;
            AddDoubleField("Radius", s.Radius, editable, v => UpdateSettings(system, dag, node,
                st => st with { SpatialSettings = s with { Radius = v } }));
            AddIntField("Max Neighbors (1..64)", s.MaxNeighbors, editable, v => UpdateSettings(system, dag, node,
                st => st with { SpatialSettings = s with { MaxNeighbors = v } }));
        }
        else if (node.Kind == ParticleTopologyGraphNodeKind.ShortestPath)
        {
            var s = node.Settings?.ShortestPathSettings ?? CpuTopologyShortestPathSettings.Default;
            AddDoubleField("Max Distance", s.MaxDistance, editable, v => UpdateSettings(system, dag, node,
                st => st with { ShortestPathSettings = s with { MaxDistance = v } }));
        }
        else if (node.Kind == ParticleTopologyGraphNodeKind.NeighborPropagation)
        {
            var s = node.Settings?.NeighborPropagationSettings ?? CpuTopologyNeighborPropagationSettings.Default;
            AddIntField("Passes (1..4)", s.Passes, editable, v => UpdateSettings(system, dag, node,
                st => st with { NeighborPropagationSettings = s with { Passes = v } }));
            AddDoubleField("Blend Weight (0..1)", s.BlendWeight, editable, v => UpdateSettings(system, dag, node,
                st => st with { NeighborPropagationSettings = s with { BlendWeight = v } }));
        }

        _panel.Children.Add(_error);
    }

    private void AddDoubleField(string label, double current, bool editable, Action<double> commit)
    {
        _panel.Children.Add(new TextBlock { Text = label });
        var box = new TextBox { Text = current.ToString(CultureInfo.InvariantCulture), IsEnabled = editable };
        box.LostFocus += (_, _) =>
        {
            if (double.TryParse(box.Text, NumberStyles.Float, CultureInfo.InvariantCulture, out var v) && double.IsFinite(v))
                commit(v);
            else
                _error.Text = $"{label} must be a finite number.";
        };
        _panel.Children.Add(box);
    }

    private void AddIntField(string label, int current, bool editable, Action<int> commit)
    {
        _panel.Children.Add(new TextBlock { Text = label });
        var box = new TextBox { Text = current.ToString(CultureInfo.InvariantCulture), IsEnabled = editable };
        box.LostFocus += (_, _) =>
        {
            if (int.TryParse(box.Text, NumberStyles.Integer, CultureInfo.InvariantCulture, out var v))
                commit(v);
            else
                _error.Text = $"{label} must be an integer.";
        };
        _panel.Children.Add(box);
    }

    private void CommitName(GraphNodeViewModel system, string? text)
    {
        try { _graph.RenameTopologyGraphNode(system, _topologyId, text); }
        catch (Exception ex) { _error.Text = ex.Message; }
    }

    private void UpdateSettings(GraphNodeViewModel system, ParticleTopologyGraph dag,
        ParticleTopologyGraphNode node, Func<ParticleTopologySettings, ParticleTopologySettings> update)
    {
        var baseSettings = node.Settings ?? new ParticleTopologySettings(
            ParticleTopology.CurrentVersion,
            ParticleTopologyGraph.ToLegacyMode(node.Kind) ?? ParticleTopologyMode.Chain,
            ParticleRibbonMode.Single, 1.0)
        {
            TopologyId = node.TopologyId,
            TopologyName = node.Name
        };
        UpdateNode(system, dag, n => n with { Settings = update(baseSettings) });
    }

    private void UpdateNode(GraphNodeViewModel system, ParticleTopologyGraph dag,
        Func<ParticleTopologyGraphNode, ParticleTopologyGraphNode> update)
    {
        try
        {
            var updatedNodes = dag.Nodes.Select(n => n.TopologyId == _topologyId ? update(n) : n).ToArray();
            _graph.SetParticleTopologyGraph(system, dag with { Nodes = updatedNodes });
        }
        catch (Exception ex)
        {
            _error.Text = ex.Message;
        }
    }
}
