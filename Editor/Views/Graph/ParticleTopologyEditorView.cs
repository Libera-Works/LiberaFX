using System.Globalization;
using System.ComponentModel;
using Avalonia;
using Avalonia.Automation;
using Avalonia.Controls;
using Avalonia.Interactivity;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;

namespace LiberaFx.Views.Graph;

public sealed class ParticleTopologyEditorView : UserControl
{
    private readonly GraphWorkspaceViewModel _graph;
    private readonly Guid _nodeId;
    private readonly StackPanel _panel = new() { Spacing = 6 };
    private readonly ComboBox _topology = new() { Name = "TopologyMode" };
    private readonly ComboBox _ribbon = new() { Name = "RibbonMode" };
    private readonly TextBox _width = new() { Name = "RibbonWidth" };
    private readonly TextBlock _error = new() { Name = "TopologyError", TextWrapping = Avalonia.Media.TextWrapping.Wrap };
    private GraphNodeViewModel? _observedNode;
    private string? _observedValue;
    private bool _observedEditable;
    private string? _errorKey;

    public ParticleTopologyEditorView(GraphWorkspaceViewModel graph, Guid nodeId)
    {
        _graph = graph;
        _nodeId = nodeId;
        Content = _panel;
        _topology.SelectionChanged += (_, _) => UpdateFields();
        AttachedToVisualTree += (_, _) =>
        {
            _graph.History.StateChanged += OnChanged;
            _graph.PropertyChanged += OnGraphChanged;
            LocalizationService.Shared.LanguageChanged += OnLanguageChanged;
            Refresh();
        };
        DetachedFromVisualTree += (_, _) =>
        {
            _graph.History.StateChanged -= OnChanged;
            _graph.PropertyChanged -= OnGraphChanged;
            LocalizationService.Shared.LanguageChanged -= OnLanguageChanged;
        };
        Refresh();
    }

    private void OnChanged(object? sender, EventArgs e) => RefreshIfChanged();
    private void OnGraphChanged(object? sender, PropertyChangedEventArgs e)
    {
        if (e.PropertyName == nameof(GraphWorkspaceViewModel.IsReadOnly)) RefreshIfChanged();
    }

    private void RefreshIfChanged()
    {
        var node = _graph.Nodes.FirstOrDefault(item => item.Id == _nodeId);
        var value = node?.Parameters?.FirstOrDefault(item => item.Id == ParticleTopology.ParameterId)?.Value.GetRawText();
        var editable = node is not null && !_graph.IsReadOnly && !node.IsLocked &&
            !node.IsParameterLocked(ParticleTopology.ParameterId);
        if (!ReferenceEquals(node, _observedNode) || value != _observedValue || editable != _observedEditable)
            Refresh();
    }

    private void OnLanguageChanged(object? sender, EventArgs e)
    {
        var topology = (_topology.SelectedItem as ComboBoxItem)?.Tag as string;
        var ribbon = (_ribbon.SelectedItem as ComboBoxItem)?.Tag as string;
        var width = _width.Text;
        var errorKey = _errorKey;
        Refresh();
        if (topology is not null) Select(_topology, topology);
        if (ribbon is not null) Select(_ribbon, ribbon);
        _width.Text = width;
        if (errorKey is not null) SetError(errorKey);
    }

    private static void Select(ComboBox combo, string value) =>
        combo.SelectedItem = combo.Items.OfType<ComboBoxItem>().Single(item => (string?)item.Tag == value);

    private void SetError(string? key)
    {
        _errorKey = key;
        _error.Text = key is null ? "" : LocalizationService.Shared.Get(key);
        AutomationProperties.SetHelpText(_topology, key == "Particle.TopologySelectionInvalid"
            ? _error.Text : LocalizationService.Shared.Get("Particle.TopologyPresetHelp"));
        AutomationProperties.SetHelpText(_ribbon, key == "Particle.TopologySelectionInvalid"
            ? _error.Text : LocalizationService.Shared.Get("Particle.RibbonShapeHelp"));
        AutomationProperties.SetHelpText(_width, key == "Particle.TopologyInvalid"
            ? _error.Text : LocalizationService.Shared.Get("Particle.RibbonWidthHelp"));
    }

    private void Refresh()
    {
        var node = _graph.Nodes.FirstOrDefault(item => item.Id == _nodeId);
        _observedNode = node;
        _observedValue = node?.Parameters?.FirstOrDefault(item => item.Id == ParticleTopology.ParameterId)?.Value.GetRawText();
        var text = LocalizationService.Shared;
        var draft = node is null ? null : ParticleTopology.Read(node.Parameters);
        _panel.Children.Clear();
        _panel.IsEnabled = node is not null && ParticleTopology.IsContainer(node.Definition.Kind) &&
            !_graph.IsReadOnly && !node.IsLocked && !node.IsParameterLocked(ParticleTopology.ParameterId);
        _observedEditable = _panel.IsEnabled;
        _panel.Children.Add(new TextBlock { Text = text.Get("Particle.TopologyTitle"), FontWeight = Avalonia.Media.FontWeight.SemiBold });
        if (!ParticleAuthoringCapabilities.TrailChainAvailable)
            AddHelp("TopologyDraftOnly", "Particle.TopologyDraftOnly");
        AddChoices(_topology, "Particle.TopologyMode",
            [("", "Particle.TopologyNone"), ("Trail", "Particle.TopologyTrail"), ("Chain", "Particle.TopologyChain")],
            draft?.Topology.ToString() ?? "");
        AddHelp("TopologyPresetHelp", "Particle.TopologyPresetHelp");
        AutomationProperties.SetHelpText(_topology, text.Get("Particle.TopologyPresetHelp"));
        AddChoices(_ribbon, "Particle.RibbonMode",
            [("Single", "Particle.RibbonSingle"), ("Cross", "Particle.RibbonCross")], draft?.Ribbon.ToString() ?? "Single");
        AddHelp("RibbonShapeHelp", "Particle.RibbonShapeHelp");
        AutomationProperties.SetHelpText(_ribbon, text.Get("Particle.RibbonShapeHelp"));
        var label = text.Get("Particle.RibbonWidth");
        _panel.Children.Add(new TextBlock { Text = label });
        AutomationProperties.SetName(_width, label);
        _width.Text = NumberText.Show(draft?.Width ?? 1, CultureInfo.CurrentCulture);
        _panel.Children.Add(_width);
        AddHelp("RibbonWidthHelp", "Particle.RibbonWidthHelp");
        AutomationProperties.SetHelpText(_width, text.Get("Particle.RibbonWidthHelp"));
        var apply = new Button { Name = "ApplyTopology", Content = text.Get("Particle.TopologyApply") };
        AutomationProperties.SetName(apply, text.Get("Particle.TopologyApply"));
        AutomationProperties.SetHelpText(apply, text.Get("Particle.TopologySaveHelp"));
        apply.Click += Apply;
        _panel.Children.Add(apply);
        AddHelp("TopologySaveHelp", "Particle.TopologySaveHelp");
        SetError(null);
        _panel.Children.Add(_error);
        UpdateFields();

        void AddChoices(ComboBox combo, string key, (string Value, string Key)[] items, string selected)
        {
            var title = text.Get(key);
            _panel.Children.Add(new TextBlock { Text = title });
            AutomationProperties.SetName(combo, title);
            combo.ItemsSource = items.Select(item => new ComboBoxItem { Tag = item.Value, Content = text.Get(item.Key) }).ToArray();
            Select(combo, selected);
            _panel.Children.Add(combo);
        }
        void AddHelp(string name, string key) => _panel.Children.Add(new TextBlock
        {
            Name = name, Text = text.Get(key), TextWrapping = Avalonia.Media.TextWrapping.Wrap
        });
    }

    private void UpdateFields()
    {
        var enabled = _topology.SelectedItem is ComboBoxItem { Tag: string value } && value.Length != 0;
        _ribbon.IsEnabled = _width.IsEnabled = enabled;
    }

    private void Apply(object? sender, RoutedEventArgs e)
    {
        var node = _graph.Nodes.FirstOrDefault(item => item.Id == _nodeId);
        if (node is null) return;
        var topology = (_topology.SelectedItem as ComboBoxItem)?.Tag as string;
        if (topology == "")
        {
            Commit(ParticleTopology.Encode(null));
            return;
        }
        if (_ribbon.SelectedItem is not ComboBoxItem { Tag: string ribbon } || ribbon is not ("Single" or "Cross") ||
            topology is not ("Trail" or "Chain"))
        {
            SetError("Particle.TopologySelectionInvalid");
            return;
        }
        if (!double.TryParse(_width.Text, NumberStyles.Float, CultureInfo.CurrentCulture, out var width) ||
            !double.IsFinite(width) || width < 0 || width > ParticleTopology.MaxWidth)
        {
            SetError("Particle.TopologyInvalid");
            return;
        }
        Commit(ParticleTopology.Encode(new(ParticleTopologySettingsKind.Draft,
            topology == "Trail" ? ParticleTopologyMode.Trail : ParticleTopologyMode.Chain,
            ribbon == "Single" ? ParticleRibbonMode.Single : ParticleRibbonMode.Cross, width)));

        void Commit(System.Text.Json.JsonElement value)
        {
            try { _graph.SetParticleTopology(node, value); SetError(null); }
            catch (Exception ex) when (ex is InvalidOperationException or ArgumentException or InvalidDataException)
            { SetError("Particle.TopologyEditUnavailable"); }
        }
    }
}
