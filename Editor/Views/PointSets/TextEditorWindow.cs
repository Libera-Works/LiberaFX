using Avalonia;
using Avalonia.Automation;
using Avalonia.Controls;
using Avalonia.Controls.ApplicationLifetimes;
using Avalonia.Layout;
using Avalonia.Media;
using LiberaFx.Converter.Cpu;
using LiberaFx.Services.PointSets;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;

namespace LiberaFx.Views.PointSets;

/// <summary>The dialog of a Text card (#116, docs/design/text-points.md §2): the text, its font, and what the font says about its licence.</summary>
internal sealed class TextEditorWindow : Window
{
    private readonly LocalizationService _text = LocalizationService.Shared;
    private readonly string? _projectFile;
    private readonly TextCurves? _stored;
    private readonly TextBox _words = new() { AcceptsReturn = true, TextWrapping = TextWrapping.NoWrap, VerticalContentAlignment = VerticalAlignment.Top, MinHeight = 84, MaxHeight = 140 };
    private readonly TextFontPicker _font, _second;
    private readonly ComboBox _weight = new() { HorizontalAlignment = HorizontalAlignment.Stretch };
    private readonly CheckBox _pairs = new(), _vertical = new();
    private readonly TextPreview _preview = new() { MinHeight = 160 };
    private readonly TextBlock _problem = new() { TextWrapping = TextWrapping.Wrap };
    private readonly TextBlock _about = new() { TextWrapping = TextWrapping.Wrap };
    private readonly Button _ok = new() { IsDefault = true };
    private TextCurves? _letters;
    private int _wanted;
    private bool _filling;

    /// <summary>What OK would give.</summary>
    internal TextChoice Choice => new(TextCurves.OneText(_words.Text ?? ""), _font.Chosen, _second.Chosen, _weight.SelectedItem is int weight ? weight : _wanted,
        _vertical.IsChecked == true, _pairs.IsChecked == true);
    internal CheckBox Pairs => _pairs;
    internal CheckBox Vertical => _vertical;
    internal TextCurves? Letters => _letters;
    internal TextBox Words => _words;
    internal TextFontPicker Font => _font;
    internal TextFontPicker SecondFont => _second;
    internal string Problem => _problem.Text ?? "";
    internal string About => _about.Text ?? "";
    internal bool CanAccept => _ok.IsEnabled;

    /// <param name="stored">The letters that the card holds: they stay when the font is not on this PC.</param>
    public TextEditorWindow(TextChoice choice, TextCurves? stored, string? projectFile)
    {
        (_stored, _projectFile, _wanted) = (stored, projectFile, choice.Weight);
        Title = _text.Get("Text.Dialog.Title");
        (Width, Height, MinWidth, MinHeight) = (860, 620, 640, 480);
        WindowStartupLocation = WindowStartupLocation.CenterOwner;
        _font = new(_text.Get("Text.Font"), choice.Font, _text.Get("Text.Dialog.EditorFont"), projectFile);
        _second = new(_text.Get("Text.SecondFont"), choice.SecondFont, _text.Get("Text.Dialog.NoSecond"), projectFile) { Height = 200 };
        _words.Text = choice.Text;
        foreach (var (box, name, on) in new[] { (_pairs, "Text.Pairs", choice.Pairs), (_vertical, "Text.Vertical", choice.Vertical) })
        {
            (box.Content, box.IsChecked) = (_text.Get(name), on);
            ToolTip.SetTip(box, _text.Get(name + ".Help"));
            box.IsCheckedChanged += (_, _) => Refresh();
        }
        AutomationProperties.SetName(_words, _text.Get("Text.Text"));
        AutomationProperties.SetName(_weight, _text.Get("Text.Weight"));
        _problem.Bind(TextBlock.ForegroundProperty, this.GetResourceObservable("EffectErrorBrush"));
        _about.Bind(TextBlock.ForegroundProperty, this.GetResourceObservable("EffectMutedForegroundBrush"));

        var fold = new Expander
        {
            Header = _text.Get("Text.SecondFont"), Content = _second, IsExpanded = choice.SecondFont.Length > 0,
            HorizontalAlignment = HorizontalAlignment.Stretch
        };
        var weight = new Grid { ColumnDefinitions = new ColumnDefinitions("Auto,*"), ColumnSpacing = 8 };
        weight.Children.Add(new TextBlock { Text = _text.Get("Text.Weight"), VerticalAlignment = VerticalAlignment.Center });
        Grid.SetColumn(_weight, 1);
        weight.Children.Add(_weight);
        var left = Rows("*,Auto,Auto,Auto", _font, weight, new StackPanel { Orientation = Orientation.Horizontal, Spacing = 16, Children = { _pairs, _vertical } }, fold);
        var right = Rows("Auto,Auto,*,Auto,Auto", new TextBlock { Text = _text.Get("Text.Text") }, _words, new Border { Classes = { "editor-canvas" }, Child = _preview }, _problem,
            new ScrollViewer { Content = _about, MaxHeight = 130 });

        _ok.Content = _text.Get("Panels.Ok");
        _ok.Click += (_, _) => Close(Choice);
        var cancel = new Button { Content = _text.Get("Panels.Cancel"), IsCancel = true };
        cancel.Click += (_, _) => Close(null);
        var buttons = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 8, HorizontalAlignment = HorizontalAlignment.Right, Children = { _ok, cancel } };

        var root = new Grid
        {
            Margin = new Thickness(12), ColumnDefinitions = new ColumnDefinitions("280,*"), RowDefinitions = new RowDefinitions("*,Auto"),
            ColumnSpacing = 14, RowSpacing = 10
        };
        Grid.SetColumn(right, 1);
        Grid.SetRow(buttons, 1);
        Grid.SetColumnSpan(buttons, 2);
        root.Children.AddRange([left, right, buttons]);
        Content = root;

        // Not TextChanged: that comes a moment later, and OK right after a key would use the letters before it.
        _words.PropertyChanged += (_, change) => { if (change.Property == TextBox.TextProperty) Refresh(); };
        _font.Changed += () => { FillWeights(); Refresh(); };
        _second.Changed += Refresh;
        _font.Failed += text => _problem.Text = text;
        _second.Failed += text => _problem.Text = text;
        _weight.SelectionChanged += (_, _) =>
        {
            if (_filling || _weight.SelectedItem is not int chosen) return;
            _wanted = chosen;
            Refresh();
        };
        Opened += (_, _) => { _words.Focus(); _words.SelectAll(); };
        FillWeights();
        Refresh();
    }

    private static Grid Rows(string rows, params Control[] children)
    {
        var grid = new Grid { RowDefinitions = new RowDefinitions(rows), RowSpacing = 6 };
        for (var i = 0; i < children.Length; i++)
        {
            Grid.SetRow(children[i], i);
            grid.Children.Add(children[i]);
        }
        return grid;
    }

    // The weight that the author wanted stays wanted when a font does not have it.
    private void FillWeights()
    {
        _filling = true;
        IReadOnlyList<int> weights = _stored is { } stored && stored.Font == _font.Chosen && !TextFonts.IsHere(stored.Font, _projectFile)
            ? [stored.Weight] : TextFonts.Weights(_font.Chosen, _projectFile);
        if (weights.Count == 0) weights = [_wanted];
        _weight.ItemsSource = weights;
        _weight.SelectedItem = weights.MinBy(weight => Math.Abs(weight - _wanted));
        _filling = false;
    }

    private void Refresh()
    {
        var choice = Choice;
        try
        {
            // The letters of the card need no font, also one that was deleted a moment ago and is typed again.
            var known = _stored is not null && Same(_stored, choice) ? _stored : _letters;
            _letters = TextFonts.Read(choice.Text, choice.Font, choice.SecondFont, choice.Weight, known, _projectFile, choice.Vertical, choice.Pairs);
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or ArgumentException)
        {
            _letters = null;
            _problem.Text = ex.Message;
        }
        _preview.Letters = _letters;
        if (_letters is null) { _ok.IsEnabled = false; return; }

        var lines = new List<string>();
        foreach (var group in _letters.Letters.Where(letter => letter.State != TextLetterState.Drawn).GroupBy(letter => letter.State))
            lines.Add(_text.Get($"Text.Problem.{group.Key}", string.Join(" ", group.Select(letter => letter.Name))));
        var count = _letters.Lines.Sum(line => line.Count(index => !string.IsNullOrWhiteSpace(_letters.Letters[index].Name)));
        if (count > TextPointSource.MaximumLetters) lines.Add(_text.Get("Text.Problem.TooMany", count, TextPointSource.MaximumLetters));
        _problem.Text = string.Join("\n", lines);
        _ok.IsEnabled = lines.Count == 0 && count > 0;

        var about = new List<string>();
        if (!TextFonts.IsHere(choice.Font, _projectFile) || choice.SecondFont.Length > 0 && !TextFonts.IsHere(choice.SecondFont, _projectFile))
            about.Add(_text.Get("Text.Dialog.NotHere"));
        foreach (var font in _letters.Fonts)
            about.Add(string.Join("\n", new[] { string.Join(" · ", new[] { font.Name, font.Maker }.Where(part => part.Length > 0)), font.Licence, font.Link }
                .Where(part => part.Length > 0)));
        about.Add(_text.Get("Text.Dialog.Licence"));
        _about.Text = string.Join("\n", about);
    }

    private static bool Same(TextCurves letters, TextChoice choice) =>
        letters.HasLook(choice.Font, choice.SecondFont, choice.Weight, choice.Vertical, choice.Pairs);

    /// <summary>Asks for a text and adds its card; Cancel adds nothing.</summary>
    public static async void Add(Visual? view, GraphWorkspaceViewModel graph, double x, double y)
    {
        try
        {
            if (OwnerOf(view) is not { } owner) return;
            var start = new TextChoice("LIBERA", "", "", 700, Pairs: true);
            if (await new TextEditorWindow(start, null, graph.ProjectFilePath).ShowDialog<TextChoice?>(owner) is not { } choice) return;
            graph.RunAuthoringAction(() => graph.SelectNode(graph.AddText(choice, x, y)));
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or InvalidOperationException or ArgumentException)
        {
            graph.ReportStatus(ex.Message);
        }
    }

    /// <summary>Opens the same dialog for a card.</summary>
    public static async void Edit(Visual? view, GraphWorkspaceViewModel graph, GraphNodeViewModel node)
    {
        try
        {
            if (OwnerOf(view) is not { } owner) return;
            var dialog = new TextEditorWindow(GraphWorkspaceViewModel.TextOf(node), GraphWorkspaceViewModel.LettersOf(node), graph.ProjectFilePath);
            if (await dialog.ShowDialog<TextChoice?>(owner) is { } choice) graph.RunAuthoringAction(() => graph.SetText(node, choice));
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or InvalidOperationException or ArgumentException)
        {
            graph.ReportStatus(ex.Message);
        }
    }

    private static Window? OwnerOf(Visual? view) => (view is null ? null : TopLevel.GetTopLevel(view) as Window) ??
        (Application.Current?.ApplicationLifetime as IClassicDesktopStyleApplicationLifetime)?.MainWindow;
}
