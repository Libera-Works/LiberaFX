using Avalonia;
using Avalonia.Automation;
using Avalonia.Controls;
using Avalonia.Interactivity;
using Avalonia.Layout;
using Avalonia.Media;
using LiberaFx.Models.Appearance;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;

namespace LiberaFx.Views.Controls;

/// <summary>
/// #391: a screen with a line through it, at the title of a card or tile that a checked renderer does not draw. When such nodes are inside,
/// it shows their number and is a button that goes to the next one (<see cref="Open"/>).
/// </summary>
public sealed class NotDrawnMark : ContentControl
{
    public static readonly StyledProperty<NotDrawnState?> StateProperty = AvaloniaProperty.Register<NotDrawnMark, NotDrawnState?>(nameof(State));

    public NotDrawnState? State { get => GetValue(StateProperty); set => SetValue(StateProperty, value); }

    public event EventHandler<RoutedEventArgs>? Open;

    static NotDrawnMark() => IsVisibleProperty.OverrideDefaultValue<NotDrawnMark>(false);

    public NotDrawnMark()
    {
        VerticalAlignment = VerticalAlignment.Center;
        Focusable = false;
    }

    protected override Type StyleKeyOverride => typeof(ContentControl);

    protected override void OnAttachedToVisualTree(VisualTreeAttachmentEventArgs e)
    {
        base.OnAttachedToVisualTree(e);
        LocalizationService.Shared.LanguageChanged += OnLanguageChanged;
        SetTexts();
    }

    protected override void OnDetachedFromVisualTree(VisualTreeAttachmentEventArgs e)
    {
        LocalizationService.Shared.LanguageChanged -= OnLanguageChanged;
        base.OnDetachedFromVisualTree(e);
    }

    private void OnLanguageChanged(object? sender, EventArgs e) => SetTexts();

    protected override void OnPropertyChanged(AvaloniaPropertyChangedEventArgs change)
    {
        base.OnPropertyChanged(change);
        if (change.Property == StateProperty) Build();
    }

    private void Build()
    {
        IsVisible = State is { IsNotDrawn: true };
        if (!IsVisible) { Content = null; return; }
        var icon = new EditorIconView { Icon = EditorIcon.NotDrawn, Width = 16, Height = 16, Stretch = Stretch.Uniform, VerticalAlignment = VerticalAlignment.Center };
        if (State!.Inside.Count == 0) Content = new Border { Background = Brushes.Transparent, Margin = new Thickness(0, 0, 6, 0), Child = icon };
        else
        {
            var row = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 4 };
            row.Children.Add(icon);
            row.Children.Add(new TextBlock { Text = State.Inside.Count.ToString(System.Globalization.CultureInfo.InvariantCulture), FontSize = 12,
                FontWeight = FontWeight.SemiBold, VerticalAlignment = VerticalAlignment.Center });
            var button = new Button { Content = row, Padding = new Thickness(4, 0), Margin = new Thickness(0, 0, 6, 0), MinHeight = 20, Height = 20, MinWidth = 0 };
            button.Click += (_, e) => { Open?.Invoke(this, e); e.Handled = true; };
            Content = button;
        }
        SetTexts();
    }

    private void SetTexts()
    {
        if (State is not { IsNotDrawn: true } state || Content is not Control shown) return;
        ToolTip.SetTip(shown, state.MarkTip);
        AutomationProperties.SetName(shown, state.MarkTip);
    }
}
