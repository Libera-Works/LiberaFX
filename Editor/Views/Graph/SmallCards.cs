using System.Globalization;
using Avalonia;
using Avalonia.Controls;
using Avalonia.Controls.Documents;
using Avalonia.Input;
using Avalonia.Markup.Xaml.MarkupExtensions;
using Avalonia.Media;
using Avalonia.Rendering;
using LiberaFx.Models.Appearance;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;

namespace LiberaFx.Views.Graph;

/// <summary>
/// The cards of a large graph that have no controls (#364): all of them while the graph is seen from far away, and otherwise each one until its
/// turn comes. Frame, header, name and pins are drawn where the whole card has them; fields and pictures are plain. One can select, open and
/// move such a card, but not edit its values or pull a wire out of it.
/// </summary>
internal sealed class SmallCards : Control, ICustomHitTest
{
    private static readonly StyledProperty<IBrush?> SurfaceProperty = AvaloniaProperty.Register<SmallCards, IBrush?>("Surface");
    private static readonly StyledProperty<IBrush?> HeaderProperty = AvaloniaProperty.Register<SmallCards, IBrush?>("Header");
    private static readonly StyledProperty<IBrush?> GreyProperty = AvaloniaProperty.Register<SmallCards, IBrush?>("Grey");
    private static readonly StyledProperty<IBrush?> TextProperty = AvaloniaProperty.Register<SmallCards, IBrush?>("Text");
    private static readonly StyledProperty<double> FadedProperty = AvaloniaProperty.Register<SmallCards, double>("Faded", 1);
    private const double HeaderHeight = 40, PinRadius = 5, LabelGap = 16, PictureSize = 96, LeastDetail = 1.5, LeastText = 2, MarkedLine = 1.5; // the last three in pixels

    private static readonly IBrush PictureGround = new Avalonia.Media.Immutable.ImmutableSolidColorBrush(Color.FromRgb(0xAA, 0xAA, 0xAA)); // the squares of a whole card, from far away
    private readonly GraphCardPress _drag;
    private readonly Dictionary<(string, bool, bool), FormattedText> _names = [];

    static SmallCards() => AffectsRender<SmallCards>(SurfaceProperty, HeaderProperty, GreyProperty, TextProperty, FadedProperty);

    public SmallCards()
    {
        _drag = new(this);
        this[!SurfaceProperty] = new DynamicResourceExtension("EffectSurfaceBrush");
        this[!HeaderProperty] = new DynamicResourceExtension("EffectBorderBrush");
        this[!GreyProperty] = new DynamicResourceExtension("EffectNodeNotDrawnBrush");
        this[!FadedProperty] = new DynamicResourceExtension("EffectFadedOpacity");
        this[!TextProperty] = new DynamicResourceExtension("EffectForegroundBrush");
    }

    /// <summary>In the order in which they lie on each other.</summary>
    internal IReadOnlyList<GraphNodeViewModel> Cards { get; private set; } = [];
    private Vector _origin;
    private double _zoom = 1;
    private Rect _drawn;

    /// <summary>Whether all that is in the window was drawn, for this zoom.</summary>
    internal bool Covers(Rect window, double zoom) => _zoom == zoom && _drawn.Contains(window.Translate(_origin));

    internal void Show(IReadOnlyList<GraphNodeViewModel> cards, Vector origin, double zoom, Rect window)
    {
        _drawn = window.Inflate(new Thickness(window.Width / 4, window.Height / 4)).Translate(origin); // a little further, for a view that is moved
        if (cards.Count == 0 && Cards.Count == 0) return;
        (Cards, _origin, _zoom) = (cards, origin, zoom);
        InvalidateVisual();
    }

    internal GraphNodeViewModel? At(Point place) => Cards.LastOrDefault(node => node.CardArea.Contains(place - _origin));

    public bool HitTest(Point point) => At(point) is not null;

    public override void Render(DrawingContext context)
    {
        var (surface, header, grey) = (GetValue(SurfaceProperty), GetValue(HeaderProperty), GetValue(GreyProperty));
        var line = CardFrame.Border.Left;
        // From far away the frame of a card is thinner than a pixel. One that is selected or has a problem must still be found.
        var marked = Math.Max(line, Math.Min(.5 + (GraphCardLayer.SmallBelow - _zoom) * 8, MarkedLine) / _zoom);
        // Names and pins that nobody can see are left out.
        var font = TextElement.GetFontSize(this) * _zoom;
        var (details, title, names) = (font >= LeastDetail, font >= LeastText, _zoom >= GraphCardLayer.SmallBelow * .8);
        var (signal, value) = (ThemeSettingsService.EditorBrush("GraphSignal"), ThemeSettingsService.EditorBrush("GraphParameter"));
        foreach (var node in Cards)
        {
            var area = node.CardArea.Translate(_origin);
            if (!_drawn.Intersects(area)) continue;
            using var faded = node.IsFaded ? context.PushOpacity(GetValue(FadedProperty)) : default(DrawingContext.PushedState?);
            if (node.IsReroute)
            {
                if (node.IsSelected) context.DrawEllipse(null, new Pen(node.BorderBrush, 2), area.Center, 9, 9);
                context.DrawEllipse(node.PortBrush, null, area.Center, 5, 5);
                continue;
            }
            var frame = new Pen(node.BorderBrush, node.IsSelected || node.HasDiagnostics ? marked : line);
            context.DrawRectangle(node.IsNotDrawn ? grey : surface, null, new RoundedRect(area.Deflate(line / 2), CardFrame.Radius));
            var inner = area.Deflate(line);
            context.DrawRectangle(node.IsNotDrawn ? grey : header, null, new RoundedRect(inner.WithHeight(Math.Min(HeaderHeight, inner.Height)), CardFrame.HeaderRadius));
            context.DrawRectangle(null, frame, new RoundedRect(area.Deflate(line / 2), CardFrame.Radius));
            if (!details) continue;
            if (title)
            {
                var name = Name(node.DisplayName, name: true, grey: node.IsNotDrawn);
                using var clip = context.PushClip(inner.Deflate(new Thickness(8, 0)));
                context.DrawText(name, inner.TopLeft + new Vector(8, (HeaderHeight - name.Height) / 2));
            }
            var corner = area.TopLeft;
            foreach (var pin in node.Pins)
            {
                Pin(pin.Category, corner + pin.Place);
                if (!names) continue;
                var label = Name(pin.Name, name: false, grey: node.IsNotDrawn);
                context.DrawText(label, corner + pin.Place + new Vector(pin.IsInput ? LabelGap : -LabelGap - label.Width, -label.Height / 2));
            }
            if (!node.HasPicture) continue;
            var picture = new Rect(area.Center.X - PictureSize / 2, area.Bottom - line - 8 - PictureSize, PictureSize, PictureSize);
            context.DrawRectangle(PictureGround, null, picture);
            if (node.Picture is { Size: { Width: > 0, Height: > 0 } size } image)
            {
                var fitted = size * Math.Min(PictureSize / size.Width, PictureSize / size.Height);
                context.DrawImage(image, new Rect(picture.Center - new Point(fitted.Width / 2, fitted.Height / 2), fitted));
            }
        }

        void Pin(Models.Graph.GraphPortCategory? category, Point place) =>
            context.DrawEllipse(category == Models.Graph.GraphPortCategory.Signal ? signal : value, null, place, PinRadius, PinRadius);
    }

    private FormattedText Name(string words, bool name, bool grey)
    {
        if (!_names.TryGetValue((words, name, grey), out var text))
            _names.Add((words, name, grey), text = new FormattedText(words, CultureInfo.CurrentCulture, FlowDirection.LeftToRight,
                new Typeface(TextElement.GetFontFamily(this), weight: name ? FontWeight.SemiBold : FontWeight.Normal), TextElement.GetFontSize(this),
                grey ? ThemeSettingsService.NotDrawnText : GetValue(TextProperty)));
        return text;
    }

    protected override void OnPropertyChanged(AvaloniaPropertyChangedEventArgs change)
    {
        base.OnPropertyChanged(change);
        if (change.Property != TextProperty && change.Property != TextElement.FontFamilyProperty && change.Property != TextElement.FontSizeProperty) return;
        _names.Clear();
        InvalidateVisual();
    }

    protected override void OnAttachedToVisualTree(VisualTreeAttachmentEventArgs e)
    {
        base.OnAttachedToVisualTree(e);
        ThemeSettingsService.EditorColorsChanged += OnColorsChanged;
    }

    protected override void OnDetachedFromVisualTree(VisualTreeAttachmentEventArgs e)
    {
        ThemeSettingsService.EditorColorsChanged -= OnColorsChanged;
        base.OnDetachedFromVisualTree(e);
    }

    private void OnColorsChanged(object? sender, EventArgs e)
    {
        _names.Clear();
        InvalidateVisual();
    }

    protected override void OnPointerPressed(PointerPressedEventArgs e)
    {
        base.OnPointerPressed(e);
        if (e.Handled || At(e.GetPosition(this)) is not { } node) return;
        var buttons = e.GetCurrentPoint(this).Properties;
        if (buttons.IsLeftButtonPressed) _drag.Press(node, this, e);
        else if (buttons.IsRightButtonPressed && !node.IsSelected) node.Workspace.SelectNode(node); // the menu of the graph comes next
    }

    protected override void OnPointerMoved(PointerEventArgs e)
    {
        base.OnPointerMoved(e);
        _drag.Move(e);
        var tip = _drag.Node is null && At(e.GetPosition(this)) is { IsReroute: false } node
            ? node.DisplayName + (node.DiagnosticToolTip is { } problem ? Environment.NewLine + problem : "") : null;
        if (!Equals(ToolTip.GetTip(this), tip)) ToolTip.SetTip(this, tip);
    }

    protected override void OnPointerReleased(PointerReleasedEventArgs e)
    {
        base.OnPointerReleased(e);
        _drag.Release(e);
    }

    protected override void OnPointerCaptureLost(PointerCaptureLostEventArgs e)
    {
        base.OnPointerCaptureLost(e);
        _drag.Cancel();
    }
}
