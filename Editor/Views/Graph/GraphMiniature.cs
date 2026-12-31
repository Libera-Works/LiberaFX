using Avalonia;
using Avalonia.Controls;
using Avalonia.Markup.Xaml.MarkupExtensions;
using Avalonia.Media;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Project;
using LiberaFx.Services.Settings;

namespace LiberaFx.Views.Graph;

/// <summary>
/// The whole Effect Graph as rectangles and wires (#138, #628), drawn from its data: no picture and no control for each card. CPU particles, GPU particles
/// and Direct Draw have their colour. The shapes are made once for each graph and size.
/// </summary>
public sealed class GraphMiniature : Control
{
    public static readonly StyledProperty<IBrush?> CpuProperty = AvaloniaProperty.Register<GraphMiniature, IBrush?>(nameof(Cpu));
    public static readonly StyledProperty<IBrush?> GpuProperty = AvaloniaProperty.Register<GraphMiniature, IBrush?>(nameof(Gpu));
    public static readonly StyledProperty<IBrush?> DrawProperty = AvaloniaProperty.Register<GraphMiniature, IBrush?>(nameof(Draw));
    public static readonly StyledProperty<IBrush?> OtherProperty = AvaloniaProperty.Register<GraphMiniature, IBrush?>(nameof(Other));
    private static readonly StyledProperty<IBrush?> GroundProperty = AvaloniaProperty.Register<GraphMiniature, IBrush?>("Ground");
    private static readonly StyledProperty<IBrush?> AccentProperty = AvaloniaProperty.Register<GraphMiniature, IBrush?>("Accent");
    private const double Largest = .3, MarginX = 10, MarginY = 8;

    private readonly record struct Card(Rect Place, StyledProperty<IBrush?> Colour);
    private Card[] _cards = [];
    private (Point From, Point To)[] _wires = [];
    private GraphSnapshot? _graph;
    private (Size Size, Geometry Wires, (StyledProperty<IBrush?> Colour, Geometry Cards)[] Cards)? _shapes;

    static GraphMiniature() => AffectsRender<GraphMiniature>(CpuProperty, GpuProperty, DrawProperty, OtherProperty);

    public GraphMiniature()
    {
        IsHitTestVisible = false;
        ClipToBounds = true;
        Cpu = ThemeSettingsService.EditorBrush("GraphParameter");
        this[!DrawProperty] = new DynamicResourceExtension("EffectMutedForegroundBrush");
        this[!GroundProperty] = new DynamicResourceExtension("EffectWindowBackgroundBrush");
        this[!AccentProperty] = new DynamicResourceExtension("DockApplicationAccentBrushIndicator");
    }

    public IBrush? Cpu { get => GetValue(CpuProperty); set => SetValue(CpuProperty, value); }
    public IBrush? Gpu { get => GetValue(GpuProperty); set => SetValue(GpuProperty, value); }
    public IBrush? Draw { get => GetValue(DrawProperty); set => SetValue(DrawProperty, value); }
    public IBrush? Other { get => GetValue(OtherProperty); set => SetValue(OtherProperty, value); }

    /// <summary>Without a card there is nothing to draw; comments do not count.</summary>
    public bool IsEmpty => _cards.Length == 0;
    /// <summary>Tests read them.</summary>
    internal int CardCount => _cards.Length;
    internal int WireCount => _wires.Length;
    internal int Builds { get; private set; }

    public GraphSnapshot? Graph
    {
        get => _graph;
        set
        {
            if (ReferenceEquals(_graph, value)) return;
            _graph = value;
            Read(value);
            _shapes = null;
            InvalidateVisual();
        }
    }

    private void Read(GraphSnapshot? graph)
    {
        Builds++;
        var nodes = (graph?.Nodes ?? []).Where(node => !GraphLayers.IsHidden(node.Kind) && node.Kind != GraphNodeKind.Comment && node.ExpressionOwner is null).ToArray();
        var none = new HashSet<string>();
        var (inputs, outputs) = (new Dictionary<Guid, HashSet<string>>(), new Dictionary<Guid, HashSet<string>>());
        foreach (var wire in graph?.Connections ?? [])
        {
            Of(inputs, wire.TargetNodeId).Add(wire.TargetPortId ?? "");
            Of(outputs, wire.SourceNodeId).Add(wire.SourcePortId ?? "");
        }
        var places = new Dictionary<Guid, Rect>(nodes.Length);
        foreach (var node in nodes)
        {
            var size = node.Kind.Value.Contains("Reroute", StringComparison.Ordinal) ? new Size(24, 24)
                : CardSize.Of(node, inputs.GetValueOrDefault(node.Id, none), outputs.GetValueOrDefault(node.Id, none)) is var card ? new Size(card.Width, card.Height) : default;
            places[node.Id] = new(node.X, node.Y, size.Width, size.Height);
        }
        _cards = [.. nodes.Select(node => new Card(places[node.Id], node.Kind.Value switch
        {
            "CpuParticle" => RunsOnSetting.OnGpu(node.Parameters, node.Name) ? GpuProperty : CpuProperty,
            "GpuParticle" => GpuProperty,
            DirectDrawSchema.KindName => DrawProperty,
            _ => OtherProperty
        }))];
        _wires = [.. (graph?.Connections ?? []).Where(wire => places.ContainsKey(wire.SourceNodeId) && places.ContainsKey(wire.TargetNodeId)).Select(wire =>
            (new Point(places[wire.SourceNodeId].Right, places[wire.SourceNodeId].Center.Y), new Point(places[wire.TargetNodeId].X, places[wire.TargetNodeId].Center.Y))).Distinct()];

        static HashSet<string> Of(Dictionary<Guid, HashSet<string>> all, Guid id) => all.TryGetValue(id, out var found) ? found : all[id] = [];
    }

    /// <summary>Where the cards are in a view of this size: all of them, in the middle.</summary>
    internal Rect[] Places(Size size)
    {
        var to = Fit(size);
        return [.. _cards.Select(card => Small(card.Place, to))];
    }

    private Matrix Fit(Size size)
    {
        if (IsEmpty) return Matrix.Identity;
        var all = _cards.Select(card => card.Place).Aggregate((left, right) => left.Union(right));
        var scale = Math.Min(Largest, Math.Min((size.Width - 2 * MarginX) / Math.Max(1, all.Width), (size.Height - 2 * MarginY) / Math.Max(1, all.Height)));
        return Matrix.CreateTranslation(-all.Center.X, -all.Center.Y) * Matrix.CreateScale(scale, scale) * Matrix.CreateTranslation(size.Width / 2, size.Height / 2);
    }

    // A card stays visible in the largest graph.
    private static Rect Small(Rect place, Matrix to)
    {
        var small = place.TransformToAABB(to);
        return small.WithWidth(Math.Max(2, small.Width)).WithHeight(Math.Max(2, small.Height));
    }

    public override void Render(DrawingContext context)
    {
        if (IsEmpty || Bounds.Width <= 2 * MarginX || Bounds.Height <= 2 * MarginY) return;
        if (_shapes is not { } shapes || shapes.Size != Bounds.Size) _shapes = shapes = Shapes(Bounds.Size);
        context.DrawGeometry(null, new Pen(Between(.55), 1), shapes.Wires);
        foreach (var (colour, cards) in shapes.Cards) context.DrawGeometry(GetValue(colour), null, cards);
    }

    private (Size, Geometry, (StyledProperty<IBrush?>, Geometry)[]) Shapes(Size size)
    {
        var to = Fit(size);
        var wires = new StreamGeometry();
        using (var draw = wires.Open())
            foreach (var (from, end) in _wires)
            {
                var (a, b) = (from.Transform(to), end.Transform(to));
                var bend = new Vector((b.X - a.X) * .45, 0);
                draw.BeginFigure(a, false);
                draw.CubicBezierTo(a + bend, b - bend, b);
                draw.EndFigure(false);
            }
        return (size, wires, [.. _cards.GroupBy(card => card.Colour).OrderBy(group => group.Key != OtherProperty).Select(group =>
        {
            var cards = new GeometryGroup { FillRule = FillRule.NonZero };
            foreach (var card in group) cards.Children.Add(new RectangleGeometry(Small(card.Place, to), 1.5, 1.5));
            return (group.Key, (Geometry)cards);
        })]);
    }

    protected override void OnPropertyChanged(AvaloniaPropertyChangedEventArgs change)
    {
        base.OnPropertyChanged(change);
        if (change.Property == DrawProperty || change.Property == GroundProperty || change.Property == AccentProperty) Colour();
    }

    // A theme changes the colour inside its brushes, which no property tells.
    protected override void OnAttachedToVisualTree(VisualTreeAttachmentEventArgs e)
    {
        base.OnAttachedToVisualTree(e);
        ThemeSettingsService.EditorColorsChanged += OnThemeChanged;
        Colour();
    }

    protected override void OnDetachedFromVisualTree(VisualTreeAttachmentEventArgs e)
    {
        ThemeSettingsService.EditorColorsChanged -= OnThemeChanged;
        base.OnDetachedFromVisualTree(e);
    }

    private void OnThemeChanged(object? sender, EventArgs e) => Colour();

    private void Colour()
    {
        Other = Between(.4);
        Gpu = Apart(GetValue(AccentProperty) as ISolidColorBrush, Cpu as ISolidColorBrush);
        InvalidateVisual();
    }

    // A quiet colour between the ground and the text of the theme.
    private IBrush? Between(double part)
    {
        if (Draw is not ISolidColorBrush { Color: var text } || GetValue(GroundProperty) is not ISolidColorBrush { Color: var ground }) return Draw;
        byte Mix(byte from, byte to) => (byte)Math.Round(from + (to - from) * part);
        return new SolidColorBrush(Color.FromRgb(Mix(ground.R, text.R), Mix(ground.G, text.G), Mix(ground.B, text.B)));
    }

    // The colour of GPU particles is the accent of the theme. Where that is nearly the colour of CPU particles, it is turned away from it.
    private static IBrush? Apart(ISolidColorBrush? accent, ISolidColorBrush? cpu)
    {
        if (accent is null || cpu is null) return accent;
        var (one, other) = (accent.Color.ToHsl(), cpu.Color.ToHsl());
        var apart = Math.Abs(one.H - other.H) % 360;
        return Math.Min(apart, 360 - apart) >= 35 ? accent : new SolidColorBrush(new HslColor(1, (other.H + 60) % 360, Math.Max(.5, other.S), other.L).ToRgb());
    }
}
