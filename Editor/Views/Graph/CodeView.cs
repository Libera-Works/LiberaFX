using Avalonia;
using Avalonia.Automation;
using Avalonia.Controls;
using Avalonia.Controls.Primitives;
using Avalonia.Input;
using Avalonia.Interactivity;
using Avalonia.Layout;
using Avalonia.Markup.Xaml.MarkupExtensions;
using Avalonia.Media;
using Avalonia.Threading;
using LiberaFx.Converter.Language;
using LiberaFx.Services.Language;
using LiberaFx.Services.Preview;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;
using LiberaFx.Views.Controls;

namespace LiberaFx.Views.Graph;

/// <summary>
/// #612: the text of a Code node in the place of its graph: the lines with their numbers and their colours, the value of each one now, what is wrong, and how much it calculates.
/// Its inputs and outputs are in the Inspector (<see cref="CodeInspectorView"/>).
/// </summary>
public sealed class CodeView : UserControl
{
    private const double LineHeight = 22, LetterSize = 14;
    // As soon as the field of a formula, and a step of its own when somebody thinks.
    private static readonly TimeSpan Pause = TimeSpan.FromMilliseconds(120), Step = TimeSpan.FromSeconds(1);

    private readonly TextBox _box = new()
    {
        Name = "CodeBox", AcceptsReturn = true, NewLine = "\n", IsUndoEnabled = false, TextWrapping = TextWrapping.NoWrap, LineHeight = LineHeight, FontSize = LetterSize, FontFamily = FormulaInk.Code,
        Padding = new Thickness(4, 8), VerticalContentAlignment = VerticalAlignment.Top, MinWidth = 0
    };
    private readonly CodeInk _ink;
    private readonly TextBlock _numbers = Column("CodeNumbers", "EffectMutedForegroundBrush");
    private readonly TextBlock _values = Column("CodeValues", "FormulaFunctionBrush");
    private readonly Border _line = new() { Name = "CodeCurrentLine", Height = LineHeight, VerticalAlignment = VerticalAlignment.Top, IsHitTestVisible = false };
    private readonly StackPanel _mistakes = new() { Name = "CodeMistakes", Spacing = 2, Margin = new Thickness(14, 8) };
    private readonly Border _mistakeFrame;
    private readonly TextBlock _count = new() { Name = "CodeCount", FontWeight = FontWeight.SemiBold, VerticalAlignment = VerticalAlignment.Center };
    private readonly TextBlock _sides = new() { Name = "CodeSides", VerticalAlignment = VerticalAlignment.Center };
    private readonly DispatcherTimer _pause = new() { Interval = Pause }, _step = new() { Interval = Step };
    private readonly ScrollViewer _page;
    private GraphWorkspaceViewModel? _graph;
    private CodeValues? _seen;
    private Guid[]? _path;
    private bool _attached, _showing, _sending, _queued;

    internal CompletionPopup Completion { get; }

    public CodeView()
    {
        _box.Classes.Add("code");
        _ink = new CodeInk(_box, LineHeight, LetterSize);
        (_values.TextAlignment, _values.MinWidth, _values.MaxWidth, _numbers.TextAlignment, _numbers.MinWidth) = (TextAlignment.Right, 90, 260, TextAlignment.Right, 30);
        _line.Bind(Border.BackgroundProperty, new DynamicResourceExtension("FormulaFieldBrush"));
        Completion = new CompletionPopup(_box, () => _graph is { } graph && _path is { } path ? new CodeCompletion(graph, () => graph.CodeAt(path)) : null);

        var divider = new Border { BorderThickness = new Thickness(1, 0, 0, 0), Padding = new Thickness(10, 0, 14, 0), Child = _values };
        divider.Bind(Border.BorderBrushProperty, new DynamicResourceExtension("EditorChromeDividerBrush"));
        var text = new Panel { Children = { _line, new Border { ClipToBounds = true, IsHitTestVisible = false, Child = _ink }, _box, Completion } };
        var lines = new Grid { ColumnDefinitions = new ColumnDefinitions("Auto,*,Auto"), Children = { _numbers, text, divider } };
        Grid.SetColumn(text, 1);
        Grid.SetColumn(divider, 2);
        _numbers.Margin = new Thickness(8, 8, 8, 8);
        _page = new ScrollViewer { HorizontalScrollBarVisibility = ScrollBarVisibility.Disabled, Content = lines };
        _page.SizeChanged += (_, e) => lines.MinHeight = e.NewSize.Height;

        _mistakeFrame = new Border { BorderThickness = new Thickness(0, 1, 0, 0), Child = _mistakes, IsVisible = false };
        _mistakeFrame.Bind(Border.BorderBrushProperty, new DynamicResourceExtension("FormulaMistakeBrush"));
        _mistakeFrame.Bind(Border.BackgroundProperty, new DynamicResourceExtension("EffectWindowBackgroundBrush"));
        _sides.Bind(TextBlock.ForegroundProperty, new DynamicResourceExtension("EffectMutedForegroundBrush"));
        var bar = new Border { Name = "CodeBar", BorderThickness = new Thickness(0, 1, 0, 0), Padding = new Thickness(14, 4), MinHeight = 28, Child = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 16, Children = { _count, _sides } } };
        bar.Classes.Add("editor-bar");
        var page = new Grid { RowDefinitions = new RowDefinitions("*,Auto,Auto"), Children = { _page, _mistakeFrame, bar } };
        Grid.SetRow(_mistakeFrame, 1);
        Grid.SetRow(bar, 2);
        Content = page;

        _box.PropertyChanged += (_, e) =>
        {
            if (e.Property == TextBox.TextProperty && !_showing) Typed();
            if (e.Property == TextBox.CaretIndexProperty) Here();
        };
        _pause.Tick += (_, _) => Send();
        _step.Tick += (_, _) => { _step.Stop(); _graph?.EndCodeTyping(leaves: false); };
        Completion.Taken += Send;
        _box.AddHandler(KeyDownEvent, OnKey, RoutingStrategies.Tunnel);
        _box.LostFocus += (_, _) =>
        {
            Send();
            _step.Stop();
            _graph?.EndCodeTyping(leaves: true);
        };
        PropertyChanged += (_, e) => { if (e.Property == IsVisibleProperty) Follow(); };
    }

    internal static TextBlock Column(string name, string brush)
    {
        var text = new TextBlock { Name = name, LineHeight = LineHeight, FontSize = LetterSize, FontFamily = FormulaInk.Code, Margin = new Thickness(0, 8), VerticalAlignment = VerticalAlignment.Top };
        text.Bind(TextBlock.ForegroundProperty, new DynamicResourceExtension(brush));
        return text;
    }

    protected override void OnDataContextChanged(EventArgs e)
    {
        base.OnDataContextChanged(e);
        Follow();
    }

    protected override void OnAttachedToVisualTree(VisualTreeAttachmentEventArgs e)
    {
        base.OnAttachedToVisualTree(e);
        _attached = true;
        LocalizationService.Shared.LanguageChanged += OnChanged;
        Follow();
    }

    protected override void OnDetachedFromVisualTree(VisualTreeAttachmentEventArgs e)
    {
        Send();
        _attached = false;
        LocalizationService.Shared.LanguageChanged -= OnChanged;
        Follow();
        base.OnDetachedFromVisualTree(e);
    }

    private void OnChanged(object? sender, EventArgs e) => Queue();
    private void OnGraph(object? sender, System.ComponentModel.PropertyChangedEventArgs e)
    {
        if (e.PropertyName is nameof(GraphWorkspaceViewModel.IsCodeGraph) or nameof(GraphWorkspaceViewModel.IsReadOnly)) Queue();
        if (e.PropertyName == nameof(GraphWorkspaceViewModel.SelectedNode) && _graph?.SelectedNode is { } node) GoTo(node.Id);
    }

    private void Queue()
    {
        if (_queued) return;
        _queued = true;
        Dispatcher.UIThread.Post(() =>
        {
            _queued = false;
            if (_attached) Refresh();
        });
    }

    private void Follow()
    {
        var graph = _attached && IsVisible ? DataContext as GraphWorkspaceViewModel : null;
        if (!ReferenceEquals(graph, _graph))
        {
            if (_graph is not null)
            {
                Send();
                _graph.EndCodeTyping(leaves: true);
                _graph.PropertyChanged -= OnGraph;
                _graph.History.StateChanged -= OnChanged;
            }
            _graph = graph;
            _path = null;
            if (_graph is not null)
            {
                _graph.PropertyChanged += OnGraph;
                _graph.History.StateChanged += OnChanged;
            }
            _seen?.Dispose();
            _seen = graph is null ? null : new CodeValues(ShowValues);
        }
        Refresh();
    }

    // ---- From the text to the document

    private void Typed()
    {
        if (_box.Text is { } text && text.Contains('\r'))
        {
            var caret = _box.CaretIndex - text.AsSpan(0, Math.Min(_box.CaretIndex, text.Length)).Count('\r');
            _box.SetCurrentValue(TextBox.TextProperty, text.Replace("\r\n", "\n", StringComparison.Ordinal).Replace('\r', '\n'));
            _box.CaretIndex = caret;
            return;
        }
        ShowNumbers();
        _step.Stop();
        _pause.Stop();
        _pause.Start();
    }

    /// <summary>What was typed goes into the document.</summary>
    internal void Send()
    {
        _pause.Stop();
        if (_graph is not { } graph || _path is not { } path || graph.CodeAt(path) is not { } code || _box.Text is not { } text || text == code.Code) return;
        _sending = true;
        try { graph.RunAuthoringAction(() => graph.SetCode(path, text, typing: true)); }
        finally { _sending = false; }
        _step.Start();
        Refresh();
    }

    private void OnKey(object? sender, KeyEventArgs e)
    {
        var control = e.KeyModifiers.HasFlag(KeyModifiers.Control) || e.KeyModifiers.HasFlag(KeyModifiers.Meta);
        var back = control && e.Key == Key.Z && !e.KeyModifiers.HasFlag(KeyModifiers.Shift);
        if (!back && !(control && (e.Key == Key.Y || e.Key == Key.Z))) return;
        e.Handled = true;
        if (_graph is not { } graph) return;
        // One Undo for the text, the Inspector and the graph.
        Send();
        graph.EndCodeTyping(leaves: true);
        if (back) graph.History.Undo();
        else graph.History.Redo();
        Refresh();
    }

    // ---- From the document to the text

    private void Refresh()
    {
        if (_sending) return;
        if (_graph is not { IsCodeGraph: true } graph)
        {
            _path = null;
            return;
        }
        var path = graph.GraphPath.ToArray();
        var opened = _path is null || !_path.SequenceEqual(path);
        _path = path;
        if (graph.CodeAt(path) is not { Code: { } text } code) return;
        // Letters that are not sent yet are newer than the document.
        if (_box.Text != text && (opened || !_pause.IsEnabled))
        {
            var old = _box.Text ?? "";
            var caret = opened ? 0 : Changed(old, text, _box.CaretIndex);
            _showing = true;
            _box.SetCurrentValue(TextBox.TextProperty, text);
            _box.CaretIndex = _box.SelectionStart = _box.SelectionEnd = caret;
            _showing = false;
        }
        _box.IsReadOnly = graph.IsCodeLocked(path);
        AutomationProperties.SetName(_box, LocalizationService.Shared.Get("Code.Name"));
        ShowNumbers();
        var onGpu = graph.CodeProblemsOnGpu(path);
        ShowMistakes([.. graph.ReadCode(path)!.Problems, .. onGpu]);
        var (calculations, cpu, gpu) = GraphWorkspaceViewModel.CodeCost(code);
        gpu &= onGpu.Count == 0;
        _count.Text = LocalizationService.Shared.Get("Code.Calculations", calculations);
        // What only the GPU refuses is said above, and "on the CPU only" beside "on the GPU" reads as the opposite.
        _sides.Text = onGpu.Count > 0 ? "" : LocalizationService.Shared.Get(graph.IsPictureGraph ? "Code.Runs.Picture" : cpu && gpu ? "Code.Runs.Both" : cpu ? "Code.Runs.Cpu" : gpu ? "Code.Runs.Gpu" : "Code.Runs.Here");
        _seen?.Follow(code, graph.ReadCode(path)!.Places);
        Here();
    }

    // After an undo the caret stands where the text changed.
    private static int Changed(string old, string text, int caret)
    {
        var first = 0;
        while (first < old.Length && first < text.Length && old[first] == text[first]) first++;
        var last = 0;
        while (last < old.Length - first && last < text.Length - first && old[^(last + 1)] == text[^(last + 1)]) last++;
        return caret <= first ? caret : text.Length - last;
    }

    private void ShowNumbers()
    {
        var lines = CodeText.Lines(_box.Text ?? "").Length;
        _numbers.Text = string.Join('\n', Enumerable.Range(1, lines));
        _box.MinHeight = lines * LineHeight + 24;
    }

    private void ShowMistakes(IReadOnlyList<EffectProblem> problems)
    {
        var text = _box.Text ?? "";
        var lines = CodeText.Lines(text);
        var starts = new int[lines.Length];
        for (var index = 1; index < lines.Length; index++) starts[index] = starts[index - 1] + lines[index - 1].Length + 1;
        var found = problems.Where(problem => problem.Kind != EffectProblemKind.Note && problem.Line >= 1 && problem.Line <= lines.Length).ToArray();
        _ink.Mistakes = [.. found.Select(problem => Word(lines[problem.Line - 1], problem.Column - 1) is var (at, length) ? (starts[problem.Line - 1] + at, length) : default)];
        _mistakes.Children.Clear();
        _mistakeFrame.IsVisible = found.Length > 0;
        if (found.Length == 0) return;
        foreach (var problem in found.Take(4))
        {
            var row = new TextBlock { Name = "CodeMistake", Text = LocalizationService.Shared.Get("Code.Mistake", problem.Line, FormulaMessages.InCode(problem.Message)), TextWrapping = TextWrapping.Wrap, Cursor = new Cursor(StandardCursorType.Hand), Background = Brushes.Transparent };
            row.Bind(TextBlock.ForegroundProperty, new DynamicResourceExtension("FormulaMistakeBrush"));
            var place = starts[problem.Line - 1] + Math.Clamp(problem.Column - 1, 0, lines[problem.Line - 1].Length);
            row.PointerPressed += (_, e) => { Caret(place); e.Handled = true; };
            _mistakes.Children.Add(row);
        }
        if (found.Length > 4) Say(LocalizationService.Shared.Get("Code.MoreMistakes", found.Length - 4));
        Say(LocalizationService.Shared.Get("Code.UntilRight"));

        void Say(string words)
        {
            var row = new TextBlock { Text = words, TextWrapping = TextWrapping.Wrap };
            row.Bind(TextBlock.ForegroundProperty, new DynamicResourceExtension("EffectMutedForegroundBrush"));
            _mistakes.Children.Add(row);
        }
    }

    // The word at the place of a mistake, or the sign there; the last one where the line ends too early.
    private static (int At, int Length) Word(string line, int at)
    {
        if (line.Length == 0) return (0, 0);
        if (at >= line.Length || char.IsWhiteSpace(line[at])) at = Math.Max(0, Math.Min(at, line.TrimEnd().Length - 1));
        var end = at;
        while (end < line.Length && Words.IsPart(line[end])) end++;
        if (end == at) return (at, 1);
        while (at > 0 && Words.IsPart(line[at - 1])) at--;
        return (at, end - at);
    }

    private void ShowValues()
    {
        if (!Dispatcher.UIThread.CheckAccess()) { Dispatcher.UIThread.Post(ShowValues); return; }
        if (_seen is not { } seen || _graph is not { } graph || _path is not { } path || graph.CodeAt(path) is not { Code: { } text }) return;
        // Beside the first line of turns stands what comes out, beside the lines between its brackets the first turn.
        _values.Text = string.Join('\n', CodeTurns.Join(CodeText.Lines(text)).SelectMany(line => Enumerable.Range(0, line.Count).Select(below => below > 0 ? seen.FirstTurn(line.Number + below) ?? ""
            : line.Text.TrimStart().StartsWith("//", StringComparison.Ordinal) || EffectReader.Guess(line.Text) is not { } name ? "" : seen.Now(name) ?? "")));
        ToolTip.SetTip(_values, LocalizationService.Shared.Get(graph.IsPictureGraph ? "Code.ValuesHelp.Picture" : "Code.ValuesHelp"));
    }

    private void Here() => _line.Margin = new Thickness(0, 8 + LineHeight * (_box.Text ?? "").AsSpan(0, Math.Min(_box.CaretIndex, (_box.Text ?? "").Length)).Count('\n'), 0, 0);

    private void Caret(int at)
    {
        _box.Focus();
        _box.CaretIndex = _box.SelectionStart = _box.SelectionEnd = at;
    }

    /// <summary>The line of a node: what a message about it opens.</summary>
    private void GoTo(Guid node)
    {
        if (_graph is not { } graph || _path is not { } path || graph.ReadCode(path)?.Places.TryGetValue(node, out var place) != true) return;
        var lines = CodeText.Lines(_box.Text ?? "");
        Caret(lines.Take(place.Line - 1).Sum(line => line.Length + 1) + Math.Max(0, place.Column - 1));
    }
}
