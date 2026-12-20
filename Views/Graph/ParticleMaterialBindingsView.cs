using Avalonia;
using Avalonia.Controls;
using Avalonia.Layout;
using Avalonia.Media;
using Avalonia.Threading;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;

namespace LiberaFx.Views.Graph;

/// <summary>Shared CPU/GPU renderer inspector. No navigation to a kernel is required.</summary>
public sealed class ParticleMaterialBindingsView : UserControl
{
    private readonly GraphWorkspaceViewModel _graph;
    private readonly Guid _renderer;
    private bool _attached, _refreshQueued;
    private readonly Expander _expander = new() { HorizontalAlignment = HorizontalAlignment.Stretch, IsExpanded = true };
    private readonly StackPanel _rows = new() { Spacing = 8 };
    private string T(string key) => LocalizationService.Shared.Get("Particle.MaterialLinks." + key);
    private sealed record Source(string Attribute, int Slot, int Width, string Label)
    {
        public override string ToString() => Label;
    }

    public ParticleMaterialBindingsView(GraphWorkspaceViewModel graph, Guid renderer)
    {
        _graph = graph; _renderer = renderer;
        _expander.Content = _rows; Content = _expander;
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

    private void OnChanged(object? sender, EventArgs e)
    {
        if (_refreshQueued) return;
        _refreshQueued = true;
        Dispatcher.UIThread.Post(() => { _refreshQueued = false; if (_attached) Refresh(); });
    }

    private void Refresh()
    {
        _expander.Header = T("Title");
        _rows.Children.Clear();
        _rows.IsEnabled = !_graph.IsReadOnly && _graph.Nodes.Any(n => n.Id == _renderer && !n.IsLocked);
        try
        {
            var context = ParticleMaterialBindingAuthoring.Resolve(_graph.CreateSnapshot(), _renderer);
            if (context is null) return;
            var bindings = ParticleMaterialBindings.Read(context.Renderer.Parameters);
            if (context.Material is null || ProceduralResourceSchema.Name(context.Material.Kind) != "ProceduralMaterial")
            {
                _rows.Children.Add(Label(T("ConnectMaterial"))); ClearUnavailable(); return;
            }
            _rows.Children.Add(Label(context.Material.Name));
            if (context.Parameters.Length == 0)
            {
                _rows.Children.Add(Label(T("NoParameters"))); ClearUnavailable(); return;
            }
            var names = ParticleMaterialBindingAuthoring.CustomNames(context);
            var sources = new List<Source> { new("", 0, 1, T("Automatic")) };
            IReadOnlyList<ParticleMaterialCustomSource> attributes = [];
            foreach (var name in new[] { "NormalizedAge", "Age", "Life", "Seed", "Color" })
                sources.Add(new(name, 0, name == "Color" ? 4 : 1, T(name)));
            if (context.IsGpu)
            {
                var program = LiberaFx.Services.Gpu.GpuParticleEditorService.ReadState(context.System!).Program;
                var custom = RibbonRendererSchema.Is(context.Renderer.Kind) ? ParticleMaterialBindings.GpuRibbonSources(program) : ParticleMaterialBindings.GpuSources(program);
                attributes = custom;
                sources.AddRange(custom.Select(s => new Source(s.Attribute, s.Slot, s.Width, s.Label)));
                bindings = bindings.Select(b => custom.FirstOrDefault(s => s.Attribute == b.Attribute) is { } source ? b with { Slot = source.Slot } : b).ToArray();
            }
            else
            {
                foreach (var (slot, name) in names.OrderBy(pair => pair.Key)) sources.Add(new("Custom", slot, 1, name == $"Custom {slot}" ? name : $"{name} · Custom {slot}"));
                var blocks = names.Keys.Select(slot => slot / 4 * 4)
                    .Concat(bindings.Where(b => b.Attribute == "Custom").Select(b => b.Slot)).Distinct().Order();
                foreach (var slot in blocks)
                {
                    var end = Math.Max(names.Keys.DefaultIfEmpty(-1).Max() + 1,
                        bindings.Where(b => b.Attribute == "Custom").Select(b => b.Slot + (b.Components?.Select(c => "XYZW".IndexOf(c) + 1).DefaultIfEmpty(1).Max() ?? 1)).DefaultIfEmpty(0).Max());
                    var width = Math.Min(4, end - slot);
                    if (width <= 1) continue;
                    var labels = names.Where(pair => pair.Key >= slot && pair.Key < slot + width).OrderBy(pair => pair.Key).Select(pair => pair.Value);
                    var suffix = string.Join(", ", labels);
                    sources.Add(new("Custom", slot, width, $"Custom {slot}–{slot + width - 1}" + (suffix.Length == 0 ? "" : " · " + suffix)));
                }
                if (context.Topology is { } topo)
                {
                    var topoLabel = !string.IsNullOrWhiteSpace(topo.TopologyName)
                        ? topo.TopologyName
                        : topo.Topology switch
                        {
                            ParticleTopologyMode.Trail => "Trail",
                            ParticleTopologyMode.Spatial => "Spatial",
                            ParticleTopologyMode.ShortestPath => "Shortest Path",
                            ParticleTopologyMode.NeighborPropagation => "Neighbor Propagation",
                            _ => "Chain"
                        };
                    foreach (var output in TopologyOutputCatalog.ForMode(topo.Topology))
                        sources.Add(new(TopologyOutputCatalog.AttributePrefix + output.Id,
                            TopologyOutputCatalog.VirtualSlotBase + output.SlotOffset, 1,
                            $"{topoLabel} › {output.DisplayName}"));
                }
            }
            foreach (var parameter in context.Parameters)
            {
                var binding = bindings.FirstOrDefault(b => b.ParameterId == parameter.Id);
                var requiredWidth = binding?.Components?.Select(c => "XYZW".IndexOf(c) + 1).DefaultIfEmpty(1).Max() ?? 1;
                var initialSource = sources.FirstOrDefault(s => s.Attribute == binding?.Attribute && s.Slot == binding.Slot && s.Width >= requiredWidth) ?? sources[0];
                var initialChannels = binding?.Components ?? new string('X', parameter.Width);
                if (binding is { Attribute: "Custom", Components: { } customComponents } custom && customComponents.All(c => c == 'X'))
                    initialSource = sources.LastOrDefault(s => s.Attribute == "Custom" && s.Slot == custom.Slot && s.Width == 1) ?? initialSource;
                var duplicate = context.Parameters.Count(p => p.Name == parameter.Name) > 1;
                var ordinal = Array.FindIndex(context.Parameters.Where(p => p.Name == parameter.Name).ToArray(), p => p.Id == parameter.Id) + 1;
                var displayName = parameter.Name + (duplicate ? $" ({ordinal})" : "");
                var row = new Grid { Name = "ParticleMaterialParameterRow", Tag = parameter.Id,
                    ColumnDefinitions = new ColumnDefinitions("100,*"), ColumnSpacing = 6, Margin = new Thickness(0, 3) };
                var label = Label(displayName); label.VerticalAlignment = VerticalAlignment.Center;
                ToolTip.SetTip(label, parameter.Width == 1 ? "Scalar" : "Vector" + parameter.Width);
                row.Children.Add(label);
                var editors = new WrapPanel { Orientation = Orientation.Horizontal, ItemSpacing = 6, LineSpacing = 4 };
                Grid.SetColumn(editors, 1); row.Children.Add(editors); _rows.Children.Add(row);
                var sourceBox = new ComboBox { Name = "ParticleMaterialSource", Tag = parameter.Id,
                    ItemsSource = sources, SelectedItem = initialSource, Width = 148, MaxWidth = 220 };
                Avalonia.Automation.AutomationProperties.SetName(sourceBox, displayName + " · " + T("Source"));
                ToolTip.SetTip(sourceBox, initialSource.Label);
                editors.Children.Add(sourceBox);
                var componentRow = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 3, IsEnabled = binding is not null };
                var componentBoxes = new List<ComboBox>();
                for (var lane = 0; lane < parameter.Width; ++lane)
                {
                    var choices = Enumerable.Range(0, initialSource.Width).Select(c => "XYZW"[c].ToString()).ToArray();
                    var selected = lane < initialChannels.Length ? "XYZW".IndexOf(initialChannels[lane]) : 0;
                    var box = new ComboBox { ItemsSource = choices, SelectedIndex = Math.Clamp(selected, 0, choices.Length - 1),
                        Width = 48, Padding = new Thickness(4, 2), Name = "ParticleMaterialComponent", Tag = lane };
                    Avalonia.Automation.AutomationProperties.SetName(box, displayName + " · " + "XYZW"[lane]);
                    ToolTip.SetTip(box, "XYZW"[lane] + " ← " + initialSource.Label);
                    componentBoxes.Add(box);
                    componentRow.Children.Add(box);
                    box.SelectionChanged += (_, _) => SaveSelection();
                }
                editors.Children.Add(componentRow);
                // #225: without a link a GPU renderer reads the attribute with the parameter's name, and compiling refuses a missing one.
                if (binding is null && context.IsGpu && !RibbonRendererSchema.Is(context.Renderer.Kind) && ParticleMaterialBindings.GpuAttribute(parameter.Name, parameter.Width, attributes) is null)
                    editors.Children.Add(Label(string.Format(T("NoAttribute"), parameter.Name, parameter.Width)));
                if (binding is not null)
                {
                    try
                    {
                        if (!sources.Any(s => s.Attribute == binding.Attribute && s.Slot == binding.Slot && s.Width >= requiredWidth))
                            throw new InvalidDataException("Particle source is unavailable.");
                        ParticleMaterialBindings.Channels(binding, parameter.Width, context.IsGpu);
                    }
                    catch (InvalidDataException) { editors.Children.Add(Label(T("Invalid"))); }
                }
                sourceBox.SelectionChanged += (_, _) =>
                {
                    if (sourceBox.SelectedItem is not Source source) return;
                    var updated = source.Attribute.Length == 0 ? null : new ParticleMaterialBinding(parameter.Id,
                        source.Attribute, source.Slot, new string(Enumerable.Range(0, parameter.Width)
                            .Select(c => "XYZW"[Math.Min(c, source.Width - 1)]).ToArray()));
                    Save(context, bindings.Where(b => b.ParameterId != parameter.Id).Concat(updated is null ? [] : new[] { updated }).ToArray());
                };
                void SaveSelection()
                {
                    if (sourceBox.SelectedItem is not Source { Attribute.Length: > 0 } source) return;
                    var channels = new string(componentBoxes.Select(box => "XYZW"[Math.Max(0, box.SelectedIndex)]).ToArray());
                    if (channels.Length != parameter.Width) return;
                    Save(context, bindings.Where(b => b.ParameterId != parameter.Id).Append(
                        new(parameter.Id, source.Attribute, source.Slot, channels)).ToArray());
                }
            }
            var parameterIds = context.Parameters.Select(p => p.Id).ToHashSet();
            if (bindings.Any(b => !parameterIds.Contains(b.ParameterId)))
            {
                var clear = new Button { Content = T("ClearStale") };
                clear.Click += (_, _) => Save(context, bindings.Where(b => parameterIds.Contains(b.ParameterId)).ToArray());
                _rows.Children.Add(Label(T("Stale"))); _rows.Children.Add(clear);
            }
            _rows.Children.Add(Label(T("Hint")));
            void ClearUnavailable()
            {
                if (bindings.Count == 0) return;
                var clear = new Button { Content = T("ClearStale") };
                clear.Click += (_, _) => Save(context, []);
                _rows.Children.Add(Label(T("Stale"))); _rows.Children.Add(clear);
            }
        }
        catch (Exception error) when (error is InvalidDataException or System.Text.Json.JsonException)
        {
            _rows.Children.Add(Label(T("Invalid")));
        }
    }

    private void Save(ParticleMaterialBindingContext context, IReadOnlyList<ParticleMaterialBinding> bindings)
    {
        if (_graph.IsReadOnly || !_graph.Nodes.Any(n => n.Id == _renderer)) return;
        var target = _graph.GetNode(_renderer);
        _graph.SetParameter(target, ParticleMaterialBindings.ParameterId,
            ParticleMaterialBindings.Write(target.Parameters, bindings));
    }

    private static TextBlock Label(string text) => new() { Text = text, TextWrapping = TextWrapping.Wrap };
}
