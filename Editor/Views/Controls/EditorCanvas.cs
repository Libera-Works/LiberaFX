using System.Globalization;
using Avalonia;
using Avalonia.Controls;
using Avalonia.Media;
using Avalonia.Media.Immutable;
using LiberaFx.Services.Settings;

namespace LiberaFx.Views.Controls;

/// <summary>
/// An area that draws time or a curve itself: the colours of the scheme, the font and the sizes of the editor, and drawn again when one of them changes.
/// It has no frame of its own: it stands in a Border of the class editor-canvas (EditorChrome), which clips it at the corners.
/// </summary>
public abstract class EditorCanvas : Control
{
    private Typeface _font = Typeface.Default;
    private double _body = 13, _caption = 11;

    protected EditorCanvas() => ClipToBounds = true;

    protected override void OnAttachedToVisualTree(VisualTreeAttachmentEventArgs e)
    {
        base.OnAttachedToVisualTree(e);
        ThemeSettingsService.EditorColorsChanged += OnLookChanged;
        ResourcesChanged += OnResourcesChanged;
        ReadFont();
    }

    protected override void OnDetachedFromVisualTree(VisualTreeAttachmentEventArgs e)
    {
        ThemeSettingsService.EditorColorsChanged -= OnLookChanged;
        ResourcesChanged -= OnResourcesChanged;
        base.OnDetachedFromVisualTree(e);
    }

    private void OnResourcesChanged(object? sender, ResourcesChangedEventArgs e) => OnLookChanged(sender, EventArgs.Empty);

    private void OnLookChanged(object? sender, EventArgs e)
    {
        ReadFont();
        InvalidateVisual();
    }

    private void ReadFont()
    {
        if (Resource("EditorFontFamily") is FontFamily family) _font = new Typeface(family);
        if (Resource("EditorBodyFontSize") is double body) _body = body;
        if (Resource("EditorCaptionFontSize") is double caption) _caption = caption;
    }

    private object? Resource(string key) => this.TryFindResource(key, ActualThemeVariant, out var value) ? value : null;

    /// <summary>A colour of the scheme for curves and time, such as CurveGrid.</summary>
    protected static ImmutableSolidColorBrush Ink(string key) => (ImmutableSolidColorBrush)ThemeSettingsService.EditorRenderBrush(key);

    protected static Pen InkPen(string key, double thickness = 1) => new(Ink(key), thickness);

    /// <summary>A ground of the editor, such as EffectSurfaceBrush, as it is now.</summary>
    protected IBrush Ground(string key) => Resource(key) switch
    {
        ISolidColorBrush solid => new ImmutableSolidColorBrush(solid.Color, solid.Opacity),
        IBrush brush => brush,
        _ => Brushes.Transparent
    };

    /// <summary>A name in the size of the editor's text, or a number of a scale in the size of its captions.</summary>
    protected FormattedText Text(string value, IBrush brush, bool caption = false) =>
        new(value, CultureInfo.CurrentCulture, FlowDirection.LeftToRight, _font, caption ? _caption : _body, brush);

    /// <summary>The number of a scale.</summary>
    protected void DrawCaption(DrawingContext context, string value, Point point) => context.DrawText(Text(value, Ink("CurveLabel"), caption: true), point);
}
