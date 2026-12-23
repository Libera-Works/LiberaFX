using Avalonia;
using Avalonia.Automation;
using Avalonia.Controls;
using Avalonia.Controls.Primitives;
using Avalonia.Layout;
using Avalonia.Media;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;

namespace LiberaFx.Views.Controls;

/// <summary>
/// #391: "Quality: All" in the Outliner's row of buttons: a drop-down with one check per quality level. It looks pressed while a level is left
/// out, and the list stays open while levels are checked.
/// </summary>
public sealed class QualityViewButton : ToggleButton
{
    public static readonly StyledProperty<QualityViewState?> StateProperty = AvaloniaProperty.Register<QualityViewButton, QualityViewState?>(nameof(State));

    private readonly TextBlock _text = new() { TextTrimming = TextTrimming.CharacterEllipsis, MaxWidth = 150, VerticalAlignment = VerticalAlignment.Center };
    private readonly StackPanel _list = new() { Spacing = 2, MinWidth = 180 };
    private QualityViewState? _observed;
    private bool _writing;

    public QualityViewState? State { get => GetValue(StateProperty); set => SetValue(StateProperty, value); }

    protected override Type StyleKeyOverride => typeof(ToggleButton);

    public QualityViewButton()
    {
        Content = new StackPanel
        {
            Orientation = Orientation.Horizontal,
            Spacing = 4,
            Children = { _text, new TextBlock { Text = "▾", VerticalAlignment = VerticalAlignment.Center } }
        };
        var flyout = new Flyout { Content = _list, Placement = PlacementMode.BottomEdgeAlignedLeft };
        flyout.Opened += (_, _) => _list.Children.OfType<CheckBox>().FirstOrDefault()?.Focus();
        Flyout = flyout;
    }

    // Pressed means that a level is left out, not that the list is open.
    protected override void Toggle() { }

    protected override void OnAttachedToVisualTree(VisualTreeAttachmentEventArgs e)
    {
        base.OnAttachedToVisualTree(e);
        LocalizationService.Shared.LanguageChanged += OnLanguageChanged;
        Observe(State);
    }

    protected override void OnDetachedFromVisualTree(VisualTreeAttachmentEventArgs e)
    {
        LocalizationService.Shared.LanguageChanged -= OnLanguageChanged;
        Observe(null);
        base.OnDetachedFromVisualTree(e);
    }

    protected override void OnPropertyChanged(AvaloniaPropertyChangedEventArgs change)
    {
        base.OnPropertyChanged(change);
        if (change.Property == StateProperty && VisualRoot is not null) Observe(State);
    }

    private void Observe(QualityViewState? state)
    {
        if (_observed is not null) _observed.Changed -= OnChanged;
        _observed = state;
        if (state is null) return;
        state.Changed += OnChanged;
        Build();
    }

    private void OnLanguageChanged(object? sender, EventArgs e) => Build();

    private void OnChanged(object? sender, EventArgs e)
    {
        // The rows stay the same controls, so the keyboard focus stays on the check that was clicked.
        if (_list.Children.Count - 1 == State!.Levels.Count && _list.Children.Skip(1).Select(row => row.Tag).SequenceEqual(Tags(State))) Show();
        else Build();
    }

    private static IEnumerable<object?> Tags(QualityViewState state) => state.Levels.Select(level => (object?)(level, QualityLevels.Tiers[level].Name));

    private void Build()
    {
        if (State is not { } state) return;
        var text = LocalizationService.Shared;
        _list.Children.Clear();
        _list.Children.Add(Check("QualityViewAll", text.Get("QualityView.All"), _ => state.SetAll(state.AllChecked != true)));
        foreach (var level in state.Levels)
        {
            var name = QualityLevels.Tiers[level].Name;
            var only = new Button { Name = "QualityViewOnly" + level, Content = text.Get("QualityView.Only"), Padding = new Thickness(6, 1), VerticalAlignment = VerticalAlignment.Center };
            only.Click += (_, _) => state.ShowOnly(level);
            AutomationProperties.SetName(only, text.Get("QualityView.OnlyName", name));
            ToolTip.SetTip(only, text.Get("QualityView.OnlyName", name));
            Grid.SetColumn(only, 1);
            _list.Children.Add(new Grid
            {
                Tag = (level, name),
                ColumnDefinitions = new ColumnDefinitions("*,Auto"),
                ColumnSpacing = 12,
                Children = { Check("QualityViewLevel" + level, name, value => state.SetChecked(level, value)), only }
            });
        }
        Show();
    }

    private CheckBox Check(string name, string label, Action<bool> set)
    {
        var check = new CheckBox { Name = name, Content = new TextBlock { Text = label, TextTrimming = TextTrimming.CharacterEllipsis, MaxWidth = 220 } };
        AutomationProperties.SetName(check, label);
        check.IsCheckedChanged += (_, _) => { if (!_writing) set(check.IsChecked == true); };
        return check;
    }

    private void Show()
    {
        if (State is not { } state) return;
        var text = LocalizationService.Shared;
        _writing = true;
        try
        {
            ((CheckBox)_list.Children[0]).IsChecked = state.AllChecked;
            foreach (var row in _list.Children.OfType<Grid>())
                ((CheckBox)row.Children[0]).IsChecked = state.IsChecked(((ValueTuple<int, string>)row.Tag!).Item1);
        }
        finally { _writing = false; }
        // One level only: there is nothing to choose.
        IsVisible = state.Levels.Count > 1;
        IsChecked = state.IsActive;
        var label = text.Get("QualityView.Label", state.IsActive ? string.Join(text.Get("NotDrawn.Separator"), state.Names) : text.Get("QualityView.All"));
        _text.Text = label;
        ToolTip.SetTip(this, label + Environment.NewLine + text.Get("QualityView.Tip"));
        AutomationProperties.SetName(this, label);
        AutomationProperties.SetHelpText(this, text.Get("QualityView.Tip"));
    }
}
