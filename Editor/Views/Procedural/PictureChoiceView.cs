using Avalonia;
using Avalonia.Automation;
using Avalonia.Controls;
using Avalonia.Controls.Primitives;
using Avalonia.Controls.Templates;
using Avalonia.Data;
using Avalonia.Input;
using Avalonia.Interactivity;
using Avalonia.Layout;
using Avalonia.Media;
using Avalonia.Threading;
using Avalonia.VisualTree;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Procedural;

namespace LiberaFx.Views.Procedural;

/// <summary>
/// #357: a value chosen from small pictures. The button shows the value now and opens the list. In the list the arrow
/// keys only move; a click, Enter or Space chooses, and Escape closes without an edit.
/// </summary>
public sealed class PictureChoiceView : Button
{
    private const int Columns = 5;
    private readonly PictureChoiceViewModel _model;
    private readonly string _labelKey;
    private readonly Image _picture = new() { Width = 28, Height = 28, Stretch = Stretch.UniformToFill };
    private readonly TextBlock _name = new() { VerticalAlignment = VerticalAlignment.Center, TextTrimming = TextTrimming.CharacterEllipsis };
    private readonly Flyout _flyout;

    /// <param name="labelKey">The translation key of what is chosen, for a screen reader ("Noise kind").</param>
    public PictureChoiceView(PictureChoiceViewModel model, string labelKey = "PictureNodes.NoiseKind")
    {
        (_model, _labelKey) = (model, labelKey);
        HorizontalAlignment = HorizontalAlignment.Stretch;
        HorizontalContentAlignment = HorizontalAlignment.Stretch;
        Padding = new Thickness(5, 4);
        var arrow = new TextBlock { Text = "▾", VerticalAlignment = VerticalAlignment.Center };
        Grid.SetColumn(_name, 1);
        Grid.SetColumn(arrow, 2);
        Content = new Grid { ColumnDefinitions = new ColumnDefinitions("Auto,*,Auto"), ColumnSpacing = 8, Children = { _picture, _name, arrow } };
        List = CreateList();
        _flyout = new Flyout { Content = List, Placement = PlacementMode.BottomEdgeAlignedLeft };
        _flyout.Opened += (_, _) =>
        {
            if (List.FindAncestorOfType<FlyoutPresenter>() is { } presenter) presenter.MaxWidth = 600; // the usual limit would cut the last column
            Reselect();
            Dispatcher.UIThread.Post(() => (List.ContainerFromIndex(Math.Max(0, List.SelectedIndex)) ?? List).Focus(NavigationMethod.Directional));
        };
        Flyout = _flyout;
        PictureNodeText.Follow(this, ShowValue);
        AttachedToVisualTree += (_, _) => _model.PropertyChanged += OnModelChanged;
        DetachedFromVisualTree += (_, _) => { _model.PropertyChanged -= OnModelChanged; _flyout.Hide(); };
    }

    protected override Type StyleKeyOverride => typeof(Button);

    /// <summary>The list in the flyout.</summary>
    internal ListBox List { get; }

    private void OnModelChanged(object? sender, System.ComponentModel.PropertyChangedEventArgs e) => ShowValue();

    private void ShowValue()
    {
        var text = LocalizationService.Shared;
        var name = _model.Selected is { } option ? text.Get(option.NameKey) : _model.SelectedId;
        _name.Text = name;
        if (_model.Selected is { } selected) _picture.Bind(Image.SourceProperty, new Binding(nameof(PictureOption.Picture)) { Source = selected });
        else _picture.Source = null;
        AutomationProperties.SetName(this, $"{text.Get(_labelKey)}: {name}");
        ToolTip.SetTip(this, _model.Selected?.HelpKey is { } help ? text.Get(help) : null);
    }

    private void Reselect() => List.SelectedItem = _model.Selected;

    private ListBox CreateList()
    {
        var list = new ListBox
        {
            Name = "PictureChoices", ItemsSource = _model.Options, SelectionMode = SelectionMode.Single, Width = Columns * 92,
            MaxHeight = 420, Background = Brushes.Transparent, ItemsPanel = new FuncTemplate<Panel?>(() => new UniformGrid { Columns = Columns }),
            ItemTemplate = new FuncDataTemplate<PictureOption>((option, _) => option is null ? null : Tile(option))
        };
        list.ContainerPrepared += (_, e) =>
        {
            if (_model.Options.ElementAtOrDefault(e.Index) is not { } option) return;
            e.Container.SetValue(TemplatedControl.PaddingProperty, new Thickness(4));
            PictureNodeText.Describe(e.Container, LocalizationService.Shared.Get(option.NameKey),
                option.HelpKey is { } help ? LocalizationService.Shared.Get(help) : null);
        };
        list.AddHandler(KeyDownEvent, OnListKey, RoutingStrategies.Tunnel);
        list.AddHandler(PointerReleasedEvent, (_, e) =>
        {
            if (e.InitialPressMouseButton == MouseButton.Left && (e.Source as Visual)?.FindAncestorOfType<ListBoxItem>(true)?.DataContext is PictureOption option)
                Choose(option);
        }, RoutingStrategies.Bubble, handledEventsToo: true);
        return list;
    }

    private static Control Tile(PictureOption option)
    {
        var picture = new Image { Width = 72, Height = 72, Stretch = Stretch.UniformToFill };
        picture.Bind(Image.SourceProperty, new Binding(nameof(PictureOption.Picture)));
        var frame = new Border { Width = 74, Height = 74, BorderThickness = new Thickness(1), Child = picture };
        frame.Bind(Border.BorderBrushProperty, frame.GetResourceObservable("EffectBorderBrush"));
        return new StackPanel
        {
            Spacing = 3, HorizontalAlignment = HorizontalAlignment.Center,
            Children =
            {
                frame,
                new TextBlock
                {
                    Text = LocalizationService.Shared.Get(option.NameKey), FontSize = 11, MaxWidth = 82, TextWrapping = TextWrapping.Wrap,
                    TextAlignment = TextAlignment.Center, HorizontalAlignment = HorizontalAlignment.Center
                }
            }
        };
    }

    private void OnListKey(object? sender, KeyEventArgs e)
    {
        var index = List.SelectedIndex;
        var last = _model.Options.Count - 1;
        int? next = e.Key switch
        {
            Key.Left => index - 1,
            Key.Right => index + 1,
            Key.Up => index - Columns,
            Key.Down => index + Columns,
            Key.Home => 0,
            Key.End => last,
            _ => null
        };
        if (next is { } to)
        {
            // Nothing is selected when the value is not in the list: the first key goes to the first picture.
            if (index < 0) to = 0;
            if (to >= 0 && to <= last)
            {
                List.SelectedIndex = to;
                List.ScrollIntoView(to);
                List.ContainerFromIndex(to)?.Focus(NavigationMethod.Directional);
            }
        }
        else if (e.Key is Key.Enter or Key.Space) { if (List.SelectedItem is PictureOption option) Choose(option); }
        else if (e.Key == Key.Escape) _flyout.Hide();
        else return;
        e.Handled = true;
    }

    private void Choose(PictureOption option)
    {
        _flyout.Hide();
        _model.Choose(option);
        Focus();
    }
}
