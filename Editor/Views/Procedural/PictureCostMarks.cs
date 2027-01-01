using System.Globalization;
using Avalonia;
using Avalonia.Automation;
using Avalonia.Controls;
using Avalonia.Layout;
using Avalonia.Media;
using LiberaFx.Converter.Cpu;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;
using LiberaFx.ViewModels.Procedural;

namespace LiberaFx.Views.Procedural;

/// <summary>What the cost of a picture says, in the language of the editor or, for an assistant, in English.</summary>
internal static class PictureCostText
{
    private const int NamesShown = 4;
    private static string Say(bool english, string key, params object?[] args) => english
        ? string.Format(CultureInfo.InvariantCulture, LocalizationService.Shared.GetEnglishOrDefault("PictureNodes.Cost." + key, key), args) : PictureNodeText.Get("Cost." + key, args);

    /// <summary>How many times a simple material it is, or that a texture is not calculated while the effect plays.</summary>
    public static string Headline(PictureCost cost, bool english = false) => cost.Calculated switch
    {
        PictureCalculated.Once => Say(english, "Once"),
        PictureCalculated.WhenAValueChanges => Say(english, "WhenChanged"),
        _ => Times(cost, english)
    };

    // Whole numbers: nobody chooses between 17.3 and 17.6 times.
    private static string Times(PictureCost cost, bool english) => cost.TimesSimple switch
    {
        < .75 => Say(english, "Fewer"),
        < 1.5 => Say(english, "Same"),
        var times => Say(english, "Times", Math.Round(times, MidpointRounding.AwayFromZero))
    };

    /// <summary>What is true of every such picture on every machine, and what would take calculations away.</summary>
    public static IReadOnlyList<string> Facts(PictureCost cost, bool english = false)
    {
        var facts = new List<string>();
        void Add(string key, params object?[] args) => facts.Add(Say(english, key, args));
        switch (cost.Calculated)
        {
            case PictureCalculated.ForEachPixel: Add("FactMaterial"); break;
            case PictureCalculated.EveryFrame: Add("FactMoving", cost.Resolution); break;
            case PictureCalculated.Once: Add("FactOnce"); break;
            default: Add("FactChanged"); break;
        }
        if (cost.GainsAsTexture) Add(cost.Moves ? "FactTextureMoving" : "FactTextureStill");
        if (cost.NormalMap is { } normal) Add("NormalMapHelp", normal);
        if (cost.ComputesMuchAgain)
        {
            Add("AgainHelp", Percent(cost.ComputedAgain));
            if (cost.Texture is { } texture) Add("AgainHelpNode", texture.Node, Percent(texture.Saves));
            else if (!cost.CanBecomeTexture) Add("AgainHelpParts");
            else Add("AgainHelpWhole");
        }
        return facts;
    }

    public static string? TooManyTextures(PictureCost cost, bool english = false) => cost.Textures is { TooMany.Count: > 0 } textures
        ? Say(english, "TexturesTooMany", string.Join("; ", textures.TooMany.Select(extra => $"{extra.Place}: {extra.Nodes}"))) : null;

    public static int Percent(double part) => (int)Math.Round(part * 100);

    public static string Runs(long runs) => PictureNodeText.Get("Cost.Runs", runs);

    public static string RunsHelp(CardCost cost)
    {
        var names = string.Join(", ", cost.AskedBy.Take(NamesShown));
        if (cost.AskedBy.Count > NamesShown) names = PictureNodeText.Get("Cost.More", names, cost.AskedBy.Count - NamesShown);
        return names.Length > 0 ? PictureNodeText.Get("Cost.RunsHelp", names) : PictureNodeText.Get("Cost.RunsHelpUnnamed");
    }
}

/// <summary>
/// What the whole picture costs (#356): how many times a simple material, what would make it less, and the nodes with the largest parts. No word says that it is much, and nothing is stopped.
/// </summary>
public sealed class PictureCostView : StackPanel
{
    private readonly PictureCostViewModel _model;
    private bool _detailsOpen;

    public PictureCostView(PictureCostViewModel model)
    {
        _model = model;
        Spacing = 4;
        PictureNodeText.Follow(this, Refresh);
        AttachedToVisualTree += (_, _) => _model.PropertyChanged += OnModelChanged;
        DetachedFromVisualTree += (_, _) => _model.PropertyChanged -= OnModelChanged;
    }

    /// <summary>The first line.</summary>
    internal string? Headline { get; private set; }

    private void OnModelChanged(object? sender, System.ComponentModel.PropertyChangedEventArgs e) => Refresh();

    private TextBlock Line(string name, string text, string brush = "EffectMutedForegroundBrush")
    {
        var line = new TextBlock { Name = name, Text = text, TextWrapping = TextWrapping.Wrap, FontSize = 12 };
        line.Bind(TextBlock.ForegroundProperty, line.GetResourceObservable(brush));
        Children.Add(line);
        return line;
    }

    private void Refresh()
    {
        Children.Clear();
        IsVisible = _model.Cost is not null || _model.Refusal is not null;
        Headline = null;
        if (_model.Refusal is { } refusal)
        {
            Headline = PictureNodeText.Get(refusal.TooLarge ? "Cost.TooLarge" : "Cost.Broken");
            Line("CostHeadline", Headline, "EffectErrorBrush").FontWeight = FontWeight.SemiBold;
            Line("CostRefusal", refusal.Message);
            if (_model.OffersTexture) Line("CostFact", PictureNodeText.Get("Cost.TooLargeHelpTexture"));
        }
        else if (_model.Cost is { } cost) Show(cost);
        AutomationProperties.SetName(this, Headline);
        if (!_model.OffersTexture) return;
        var texture = new Button { Name = "MakeTexture", Content = PictureNodeText.Get("Cost.MakeTexture"), FontSize = 12 };
        texture.Click += (_, _) => _model.RequestTexture();
        // Before the details, which are last.
        Children.Insert(Children is [.., Expander] ? Children.Count - 1 : Children.Count, texture);
    }

    private void Show(PictureCost cost)
    {
        Headline = PictureCostText.Headline(cost);
        Line("CostHeadline", Headline, "EffectForegroundBrush").FontWeight = FontWeight.SemiBold;
        if (PictureCostText.TooManyTextures(cost) is { } tooMany) Line("CostError", tooMany, "EffectErrorBrush");
        foreach (var fact in PictureCostText.Facts(cost)) Line("CostFact", fact);

        if (cost.Cards.Count > 1)
        {
            Line("CostSharesTitle", PictureNodeText.Get("Cost.Shares"), "EffectForegroundBrush").Margin = new Thickness(0, 4, 0, 0);
            if (cost.Shares.Count == 0) Line("CostSpread", PictureNodeText.Get("Cost.Spread", cost.Cards.Count));
            foreach (var share in cost.Shares)
            {
                var name = new TextBlock { Text = share.Name, TextTrimming = TextTrimming.CharacterEllipsis };
                var part = new TextBlock { Text = PictureNodeText.Get("Cost.Percent", PictureCostText.Percent(share.Part)), HorizontalAlignment = HorizontalAlignment.Right };
                var runs = new TextBlock { Text = share.Runs > 1 ? PictureCostText.Runs(share.Runs) : "" };
                runs.Bind(TextBlock.ForegroundProperty, runs.GetResourceObservable("EffectMutedForegroundBrush"));
                var row = new Grid { ColumnDefinitions = new ColumnDefinitions("*,Auto,48"), ColumnSpacing = 8, Children = { name, runs, part } };
                Grid.SetColumn(runs, 1);
                Grid.SetColumn(part, 2);
                var button = new Button { Name = "CostShare", Content = row, FontSize = 12, Padding = new Thickness(8, 3), HorizontalAlignment = HorizontalAlignment.Stretch, HorizontalContentAlignment = HorizontalAlignment.Stretch };
                PictureNodeText.Describe(button, $"{share.Name} {part.Text}", PictureNodeText.Get("Cost.ShareHelp"));
                button.Click += (_, _) => _model.RequestNode(share.Node);
                Children.Add(button);
            }
        }

        var numbers = new Grid { ColumnDefinitions = new ColumnDefinitions("*,Auto"), RowSpacing = 2, ColumnSpacing = 8 };
        void Number(string key, string value)
        {
            var (at, label, number) = (numbers.RowDefinitions.Count, new TextBlock { Text = PictureNodeText.Get("Cost." + key), FontSize = 12, TextWrapping = TextWrapping.Wrap }, new TextBlock { Name = "Cost" + key, Text = value, FontSize = 12 });
            numbers.RowDefinitions.Add(new(GridLength.Auto));
            label.Bind(TextBlock.ForegroundProperty, label.GetResourceObservable("EffectMutedForegroundBrush"));
            Grid.SetRow(label, at);
            Grid.SetRow(number, at);
            Grid.SetColumn(number, 1);
            numbers.Children.AddRange([label, number]);
        }
        static string Count(double number) => Math.Round(number).ToString("N0", CultureInfo.CurrentCulture);
        Number("Calculations", Count(cost.Calculations));
        Number("Simple", Count(SimpleMaterial.Calculations));
        Number("Noises", Count(cost.Noises));
        Number("TextureReads", Count(cost.TextureReads));
        if (cost.Textures is { } textures) Number("Textures", $"{textures.Count} / {textures.Maximum}");
        Number("Again", PictureNodeText.Get("Cost.Percent", PictureCostText.Percent(cost.ComputedAgain)));
        var details = new Expander { Name = "CostDetails", Header = PictureNodeText.Get("Cost.Details"), Content = numbers, IsExpanded = _detailsOpen, FontSize = 12, HorizontalAlignment = HorizontalAlignment.Stretch };
        // As tall as the rows above it.
        details.Resources["ExpanderMinHeight"] = 30d;
        details.Resources["ExpanderContentPadding"] = new Thickness(10, 6);
        details.PropertyChanged += (_, e) => { if (e.Property == Expander.IsExpandedProperty) _detailsOpen = details.IsExpanded; };
        ToolTip.SetTip(details, PictureNodeText.Get("Cost.DetailsHelp"));
        Children.Add(details);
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
        Bind(BorderBrushProperty, this.GetResourceObservable("EffectBorderBrush"));
        PictureNodeText.Follow(this, Refresh);
        AttachedToVisualTree += (_, _) => _model.PropertyChanged += OnModelChanged;
        DetachedFromVisualTree += (_, _) => _model.PropertyChanged -= OnModelChanged;
    }

    internal string? Text => IsVisible ? _text.Text : null;

    private void OnModelChanged(object? sender, System.ComponentModel.PropertyChangedEventArgs e) => Refresh();

    private void Refresh()
    {
        var most = _cards.Select(_model.CardMark).Where(mark => mark is not null).MaxBy(mark => mark!.Runs);
        IsVisible = most is not null;
        if (most is null) return;
        _text.Text = PictureCostText.Runs(most.Runs);
        PictureNodeText.Describe(this, _text.Text, PictureCostText.RunsHelp(most));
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
