using Avalonia.Automation;
using Avalonia.Controls;
using Avalonia.Input;
using Avalonia.Layout;
using Avalonia.Media;
using Avalonia.Threading;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;
using LiberaFx.Views.Controls;

namespace LiberaFx.Views.Graph;

/// <summary>#359: the Custom Attributes list of a CPU particle, as the GPU particle has one: a name and a type each, and + Add.</summary>
public sealed class ParticleAttributesView : UserControl
{
    private readonly GraphWorkspaceViewModel _graph;
    private readonly Guid _node;
    private readonly StackPanel _rows = new() { Spacing = 4 };
    private bool _attached, _queued;

    public ParticleAttributesView(GraphWorkspaceViewModel graph, Guid node)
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

    private static string T(string key, params object[] values) => LocalizationService.Shared.Get("ParticleAttribute." + key, values);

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
        if (Node is not { } node || _graph.AttributeParticle(node) is not { } particle) return;
        var attributes = ParticleAttributeSchema.Read(particle.Parameters);
        var error = new TextBlock { Name = "ParticleAttributeError", TextWrapping = TextWrapping.Wrap, Foreground = Brushes.IndianRed, IsVisible = false };
        void Edit(IReadOnlyList<ParticleAttribute> next, (string, string)? renamed = null)
        {
            if (ParticleAttributeSchema.Problem(next) is { } problem) { error.Text = problem; error.IsVisible = true; return; }
            if (Node is { } current) _graph.EditParticleAttributes(current, next, renamed);
        }
        _rows.IsEnabled = !_graph.IsReadOnly && !node.IsLocked;
        _rows.Children.Add(new TextBlock { Text = T("Title"), FontWeight = FontWeight.SemiBold }.Explained(T("Hint")));
        for (var row = 0; row < attributes.Count; ++row)
        {
            var (index, attribute) = (row, attributes[row]);
            var name = new TextBox { Name = "ParticleAttributeName", Text = attribute.Name, MaxLength = ParticleAttributeSchema.MaxNameLength };
            void Rename()
            {
                var text = name.Text?.Trim() ?? "";
                if (text.Length == 0) name.Text = attribute.Name;
                else if (text != attribute.Name) Edit([.. attributes.Select((item, at) => at == index ? item with { Name = text } : item)], (attribute.Name, text));
            }
            name.LostFocus += (_, _) => Rename();
            name.KeyDown += (_, e) => { if (e.Key == Key.Enter) { Rename(); e.Handled = true; } };
            var type = new ComboBox { Name = "ParticleAttributeType", ItemsSource = VariableSchema.Types.Select(VariableSchema.TypeName).ToArray(),
                SelectedIndex = Array.IndexOf(VariableSchema.Types, attribute.Type), MinWidth = 96 };
            type.SelectionChanged += (_, _) =>
            {
                if (type.SelectedIndex >= 0 && VariableSchema.Types[type.SelectedIndex] is var next && next != attribute.Type)
                    Edit([.. attributes.Select((item, at) => at == index ? item with { Type = next } : item)]);
            };
            var remove = new Button { Name = "ParticleAttributeRemove", Content = "×", VerticalAlignment = VerticalAlignment.Center };
            remove.Click += (_, _) => Edit([.. attributes.Where((_, at) => at != index)]);
            AutomationProperties.SetName(name, T("Name"));
            AutomationProperties.SetName(type, attribute.Name + " · " + T("Type"));
            AutomationProperties.SetName(remove, T("Remove") + " · " + attribute.Name);
            ToolTip.SetTip(remove, T("Remove"));
            var grid = new Grid { ColumnDefinitions = new ColumnDefinitions("*,Auto,Auto"), ColumnSpacing = 6 };
            Grid.SetColumn(type, 1);
            Grid.SetColumn(remove, 2);
            grid.Children.AddRange([name, type, remove]);
            _rows.Children.Add(grid);
            if (!ParticleAttributeSchema.IsWritten(particle, attribute.Name)) _rows.Children.Add(Note(T("Unwritten")));
        }
        var add = new Button { Name = "ParticleAttributeAdd", Content = T("Add"), HorizontalAlignment = HorizontalAlignment.Left };
        add.Click += (_, _) => Edit([.. attributes, new(Enumerable.Range(1, attributes.Count + 1).Select(number => $"Attribute {number}")
            .First(name => attributes.All(item => item.Name != name)), "Float")]);
        _rows.Children.Add(add);
        _rows.Children.Add(error);
        if (attributes.Count > 0) _rows.Children.Add(Note(T("Memory", ParticleAttributeSchema.Layout(attributes).Count * sizeof(float))));
    }

    private static TextBlock Note(string text) => new() { Text = text, TextWrapping = TextWrapping.Wrap, Opacity = 0.7 };
}
