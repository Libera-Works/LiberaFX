using Avalonia;
using Avalonia.Automation;
using Avalonia.Controls;
using Avalonia.Layout;
using Avalonia.Media;
using LiberaFx.ViewModels.Graph;
using LiberaFx.ViewModels.Procedural;

namespace LiberaFx.Views.Procedural;

/// <summary>How the marks look and what they say.</summary>
internal static class PictureCostLook
{
    // Filled marks with their own text colour, so they read the same on a light and on a dark theme.
    private static readonly IBrush Yellow = new SolidColorBrush(Color.Parse("#F2C037")).ToImmutable();
    private static readonly IBrush Red = new SolidColorBrush(Color.Parse("#C93A3A")).ToImmutable();
    private static readonly IBrush OnYellow = new SolidColorBrush(Color.Parse("#201A06")).ToImmutable();
    private const int NamesShown = 4;

    public static (IBrush Fill, IBrush Text)? Colors(PictureCostLevel level) => level switch
    {
        PictureCostLevel.Heavy => (Yellow, OnYellow),
        PictureCostLevel.VeryHeavy => (Red, Brushes.White),
        _ => null
    };

    public static string? LevelName(PictureCostLevel level) =>
        level == PictureCostLevel.Normal ? null : PictureNodeText.Get("Cost." + level);

    public static string Total(PictureCost cost, PictureCostLevel level)
    {
        string Count(string what, long number) => PictureNodeText.Get($"Cost.{what}{(number == 1 ? "One" : "")}", number);
        var total = PictureNodeText.Get("Cost.Total", Count("Steps", cost.Steps), Count("Noises", cost.Noises));
        if (LevelName(level) is { } name) total = $"{total} · {name}";
        if (cost.Textures is { } textures) total = $"{total} · {PictureNodeText.Get("Cost.Textures", textures.Count, textures.Maximum)}";
        return cost.ComputesMuchAgain ? $"{total} · {PictureNodeText.Get("Cost.Again", Percent(cost.ComputedAgain))}" : total;
    }

    public static int Percent(double part) => (int)Math.Round(part * 100);

    public static string RunsHelp(CardCost cost, PictureCostLevel level)
    {
        var names = string.Join(", ", cost.AskedBy.Take(NamesShown));
        if (cost.AskedBy.Count > NamesShown) names = PictureNodeText.Get("Cost.More", names, cost.AskedBy.Count - NamesShown);
        var help = names.Length > 0 ? PictureNodeText.Get("Cost.RunsHelp", names) : PictureNodeText.Get("Cost.RunsHelpUnnamed");
        return LevelName(level) is { } name ? $"{help} ({name})" : help;
    }
}

/// <summary>
/// What the whole picture costs, on its owner, or that it does not fit. A click explains it and, for a heavy picture
/// without particle values, offers to make it a texture. It only tells: nothing is stopped.
/// </summary>
public sealed class PictureCostView : Button
{
    private readonly PictureCostViewModel _model;
    private readonly TextBlock _help = new() { TextWrapping = TextWrapping.Wrap, MaxWidth = 300 };
    private readonly Button _texture = new() { Name = "MakeTexture" };

    public PictureCostView(PictureCostViewModel model)
    {
        _model = model;
        FontSize = 11;
        Padding = new Thickness(7, 2);
        MinHeight = 22;
        CornerRadius = new CornerRadius(4);
        HorizontalAlignment = HorizontalAlignment.Left;
        var flyout = new Flyout { Content = Explanation, Placement = PlacementMode.BottomEdgeAlignedLeft };
        Explanation.Children.AddRange([_help, _texture]);
        Flyout = flyout;
        _texture.Click += (_, _) => { flyout.Hide(); _model.RequestTexture(); };
        PictureNodeText.Follow(this, Refresh);
        AttachedToVisualTree += (_, _) => _model.PropertyChanged += OnModelChanged;
        DetachedFromVisualTree += (_, _) => _model.PropertyChanged -= OnModelChanged;
    }

    protected override Type StyleKeyOverride => typeof(Button);
    internal StackPanel Explanation { get; } = new() { Spacing = 8 };

    private void OnModelChanged(object? sender, System.ComponentModel.PropertyChangedEventArgs e) => Refresh();

    private void Refresh()
    {
        IsVisible = _model.Cost is not null || _model.Refusal is not null;
        if (_model.Refusal is { } refusal)
            Tell(PictureNodeText.Get(refusal.TooLarge ? "Cost.TooLarge" : "Cost.Broken"),
                _model.OffersTexture ? refusal.Message + "\n" + PictureNodeText.Get("Cost.TooLargeHelpTexture") : refusal.Message, PictureCostLevel.VeryHeavy);
        else if (_model.Cost is { } cost) Tell(PictureCostLook.Total(cost, _model.Level), Help(cost), _model.MarkLevel);
    }

    private string Help(PictureCost cost)
    {
        var help = PictureNodeText.Get("Cost.TotalHelp");
        if (_model.Level != PictureCostLevel.Normal)
        {
            help += "\n" + PictureNodeText.Get(_model.OffersTexture ? "Cost.HeavyHelpTexture" : "Cost.HeavyHelp");
            if (cost.NormalMap is { } normal) help += "\n" + PictureNodeText.Get("Cost.NormalMapHelp", normal);
        }
        if (cost.Textures is { } textures)
        {
            help += "\n" + PictureNodeText.Get("Cost.TexturesHelp", textures.Maximum);
            if (textures.TooMany.Count > 0)
                help += "\n" + PictureNodeText.Get("Cost.TexturesTooMany", string.Join("; ", textures.TooMany.Select(extra => $"{extra.Place}: {extra.Nodes}")));
        }
        if (cost.ComputesMuchAgain)
        {
            help += "\n" + PictureNodeText.Get("Cost.AgainHelp", PictureCostLook.Percent(cost.ComputedAgain));
            if (cost.Texture is { } texture) help += " " + PictureNodeText.Get("Cost.AgainHelpNode", texture.Node, PictureCostLook.Percent(texture.Saves));
            else if (!_model.OffersTexture) help += " " + PictureNodeText.Get("Cost.AgainHelpParts");
            else if (_model.Level == PictureCostLevel.Normal) help += " " + PictureNodeText.Get("Cost.AgainHelpWhole");
        }
        return help;
    }

    private void Tell(string text, string help, PictureCostLevel level)
    {
        Content = text;
        _help.Text = help;
        _texture.Content = PictureNodeText.Get("Cost.MakeTexture");
        _texture.IsVisible = _model.OffersTexture;
        PictureNodeText.Describe(this, text, help);
        if (PictureCostLook.Colors(level) is var (fill, foreground)) (Background, Foreground, BorderBrush) = (fill, foreground, fill);
        else
        {
            ClearValue(BackgroundProperty);
            ClearValue(ForegroundProperty);
            ClearValue(BorderBrushProperty);
        }
    }
}

/// <summary>
/// "runs 4 times" on a card that runs more than once. Its tooltip names the nodes that ask. A chip of several cards shows
/// the one that runs most.
/// </summary>
public sealed class CardRunsMark : Border
{
    private readonly PictureCostViewModel _model;
    private readonly Guid[] _cards;
    private readonly TextBlock _text = new() { FontSize = 10.5 };

    public CardRunsMark(PictureCostViewModel model, params Guid[] cards)
    {
        (_model, _cards) = (model, cards);
        CornerRadius = new CornerRadius(4);
        Padding = new Thickness(5, 0);
        BorderThickness = new Thickness(1);
        VerticalAlignment = VerticalAlignment.Center;
        HorizontalAlignment = HorizontalAlignment.Left;
        Child = _text;
        PictureNodeText.Follow(this, Refresh);
        AttachedToVisualTree += (_, _) => _model.PropertyChanged += OnModelChanged;
        DetachedFromVisualTree += (_, _) => _model.PropertyChanged -= OnModelChanged;
    }

    internal string? Text => IsVisible ? _text.Text : null;

    private void OnModelChanged(object? sender, System.ComponentModel.PropertyChangedEventArgs e) => Refresh();

    private void Refresh()
    {
        var most = _cards.Select(_model.CardMark).Where(mark => mark is not null).MaxBy(mark => mark!.Value.Cost.Runs);
        IsVisible = most is not null;
        if (most is not var (cost, level)) return;
        _text.Text = PictureNodeText.Get("Cost.Runs", cost.Runs);
        PictureNodeText.Describe(this, _text.Text, PictureCostLook.RunsHelp(cost, level));
        if (PictureCostLook.Colors(level) is var (fill, foreground)) (Background, BorderBrush, _text.Foreground) = (fill, fill, foreground);
        else
        {
            ClearValue(BackgroundProperty);
            _text.ClearValue(TextBlock.ForegroundProperty);
            Bind(BorderBrushProperty, this.GetResourceObservable("EffectBorderBrush"));
        }
    }
}

/// <summary>The <see cref="CardRunsMark"/> of a node on the canvas.</summary>
public sealed class NodeRunsMark : Decorator
{
    private GraphNodeViewModel? _node;

    protected override void OnDataContextChanged(EventArgs e)
    {
        base.OnDataContextChanged(e);
        Observe(VisualRoot is null ? null : DataContext as GraphNodeViewModel);
    }

    protected override void OnAttachedToVisualTree(VisualTreeAttachmentEventArgs e)
    {
        base.OnAttachedToVisualTree(e);
        Observe(DataContext as GraphNodeViewModel);
    }

    protected override void OnDetachedFromVisualTree(VisualTreeAttachmentEventArgs e)
    {
        base.OnDetachedFromVisualTree(e);
        Observe(null);
    }

    private void Observe(GraphNodeViewModel? node)
    {
        if (ReferenceEquals(_node, node)) return;
        if (_node is not null) _node.PropertyChanged -= OnNodeChanged;
        _node = node;
        if (_node is not null) _node.PropertyChanged += OnNodeChanged;
        Show();
    }

    private void OnNodeChanged(object? sender, System.ComponentModel.PropertyChangedEventArgs e)
    {
        if (e.PropertyName == nameof(GraphNodeViewModel.PictureCosts)) Show();
    }

    private void Show() => Child = _node?.PictureCosts is { } costs ? new CardRunsMark(costs, _node.Id) : null;
}
