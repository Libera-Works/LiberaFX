using Avalonia;
using Avalonia.Controls;
using Avalonia.Layout;
using Avalonia.Markup.Xaml.MarkupExtensions;
using Avalonia.Media;
using Avalonia.VisualTree;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;

namespace LiberaFx.Views.Gpu;

/// <summary>#413: on a GPU renderer's card and in its Inspector: how far the preview drew outside the box, and the button that makes the
/// box fit. It is empty until the preview has drawn something. The numbers change while the effect plays, so it follows them by itself.</summary>
public sealed class RendererBoxNote : StackPanel
{
    public static readonly StyledProperty<RendererBoxPlace?> PlaceProperty = AvaloniaProperty.Register<RendererBoxNote, RendererBoxPlace?>(nameof(Place));
    public RendererBoxPlace? Place { get => GetValue(PlaceProperty); set => SetValue(PlaceProperty, value); }

    private GraphWorkspaceViewModel? _followed;
    private readonly TextBlock _warning = new() { Name = "BoundsWarning", TextWrapping = TextWrapping.Wrap };
    private readonly Button _fit = new() { Name = "FitBounds", HorizontalAlignment = HorizontalAlignment.Left };

    public RendererBoxNote()
    {
        Spacing = 6;
        _warning.Bind(TextBlock.ForegroundProperty, new DynamicResourceExtension("EffectErrorBrush"));
        _fit.Content = LocalizationService.Shared.Get("Bounds.Fit");
        ToolTip.SetTip(_fit, LocalizationService.Shared.Get("Bounds.FitHelp"));
        _fit.Click += (_, _) =>
        {
            if (Place is not { } place) return;
            try { place.Document.FitBoundsToPreview(place.Particle, place.Renderer); }
            catch (Exception error) when (error is InvalidOperationException or InvalidDataException) { place.Document.ReportStatus(error.Message); }
            Show();
        };
        Children.Add(_warning);
        Children.Add(_fit);
        Show();
    }

    private void Show()
    {
        var measured = Place is { } place ? place.Document.Measured(place.Particle, place.Renderer) : null;
        IsVisible = measured is not null;
        _warning.Text = measured is null ? string.Empty : RendererBoxCheck.Describe(measured);
        _warning.IsVisible = _warning.Text.Length > 0;
    }

    private void OnChanged(object? sender, EventArgs e) => Show();

    private void Follow(GraphWorkspaceViewModel? document)
    {
        if (_followed is { } before)
        {
            before.DrawnBoxesChanged -= OnChanged;
            before.History.StateChanged -= OnChanged;
        }
        _followed = document;
        if (document is not null)
        {
            document.DrawnBoxesChanged += OnChanged;
            document.History.StateChanged += OnChanged;
        }
        Show();
    }

    protected override void OnPropertyChanged(AvaloniaPropertyChangedEventArgs change)
    {
        base.OnPropertyChanged(change);
        if (change.Property == PlaceProperty && this.IsAttachedToVisualTree()) Follow(Place?.Document);
    }

    protected override void OnAttachedToVisualTree(VisualTreeAttachmentEventArgs e)
    {
        base.OnAttachedToVisualTree(e);
        Follow(Place?.Document);
    }

    protected override void OnDetachedFromVisualTree(VisualTreeAttachmentEventArgs e)
    {
        Follow(null);
        base.OnDetachedFromVisualTree(e);
    }
}
