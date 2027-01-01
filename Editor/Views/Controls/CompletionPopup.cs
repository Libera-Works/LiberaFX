using Avalonia;
using Avalonia.Automation;
using Avalonia.Controls;
using Avalonia.Controls.Documents;
using Avalonia.Controls.Presenters;
using Avalonia.Controls.Primitives;
using Avalonia.Controls.Primitives.PopupPositioning;
using Avalonia.Controls.Templates;
using Avalonia.Input;
using Avalonia.Interactivity;
using Avalonia.Layout;
using Avalonia.Markup.Xaml.MarkupExtensions;
using Avalonia.Media;
using Avalonia.Threading;
using Avalonia.VisualTree;
using LiberaFx.Services.Language;
using LiberaFx.Services.Settings;

namespace LiberaFx.Views.Controls;

/// <summary>
/// #621: the list of words under a text box while somebody types, for every text that is code. Tab or Enter takes the chosen one, Esc closes, Ctrl+Space opens. In the brackets of
/// a call it says what the arguments are, and which one is being typed. The words come from an <see cref="ICompletionSource"/>.
/// </summary>
internal sealed class CompletionPopup : Popup
{
    private readonly TextBox _box;
    private readonly Func<ICompletionSource?> _find;
    private readonly ListBox _list = new() { Name = "CompletionList", MaxHeight = 200, Focusable = false, Background = Brushes.Transparent, SelectionMode = SelectionMode.Single };
    private readonly TextBlock _call = new() { Name = "CompletionCall", TextWrapping = TextWrapping.Wrap, FontFamily = FormulaInk.Code, Margin = new Thickness(8, 4) };
    private readonly TextBlock _help = new() { Name = "CompletionHelp", TextWrapping = TextWrapping.Wrap, Margin = new Thickness(8, 4), MaxLines = 4, TextTrimming = TextTrimming.WordEllipsis };
    private ICompletionSource? _source;
    private CompletionOffer? _offer;
    private bool _typed, _closed, _taking, _queued;

    /// <summary>Somebody chose a word: the text of the box has it.</summary>
    public event Action? Taken;
    public CompletionOffer? Offer => IsOpen ? _offer : null;

    public CompletionPopup(TextBox box, Func<ICompletionSource?> find)
    {
        (_box, _find) = (box, find);
        PlacementTarget = box;
        Placement = PlacementMode.BottomEdgeAlignedLeft;
        VerticalOffset = 2;
        IsLightDismissEnabled = false;
        ShouldUseOverlayLayer = true;
        AutomationProperties.SetName(_list, LocalizationService.Shared.Get("Formula.Completion.List"));
        foreach (var text in new[] { _call, _help }) text.Bind(TextBlock.FontSizeProperty, new DynamicResourceExtension("EditorSmallFontSize"));
        _call.Bind(TextBlock.ForegroundProperty, new DynamicResourceExtension("EffectForegroundBrush"));
        _help.Bind(TextBlock.ForegroundProperty, new DynamicResourceExtension("EffectMutedForegroundBrush"));
        _list.ItemTemplate = new FuncDataTemplate<CompletionEntry>((entry, _) => Row(entry), supportsRecycling: false);
        _list.SelectionChanged += (_, _) => ShowHelp();
        _list.AddHandler(PointerReleasedEvent, (_, e) =>
        {
            if ((e.Source as Control)?.DataContext is not CompletionEntry entry) return;
            Take(entry);
            e.Handled = true;
        }, RoutingStrategies.Bubble, handledEventsToo: true);
        var frame = new Border
        {
            Name = "CompletionFrame", CornerRadius = new CornerRadius(3), BorderThickness = new Thickness(1), MinWidth = 220, MaxWidth = 380, BoxShadow = BoxShadows.Parse("0 6 18 0 #60000000"),
            Child = new StackPanel { Children = { _call, _list, _help } }
        };
        frame.Bind(Border.BackgroundProperty, new DynamicResourceExtension("EffectWindowBackgroundBrush"));
        frame.Bind(Border.BorderBrushProperty, new DynamicResourceExtension("FormulaBorderBrush"));
        // A press in the list leaves the keyboard in the box.
        frame.AddHandler(PointerPressedEvent, (_, e) => e.Handled = true, RoutingStrategies.Tunnel);
        Child = frame;
        if (box.AcceptsReturn)
        {
            // In a text with many lines the list stands under the word.
            Placement = PlacementMode.AnchorAndGravity;
            PlacementAnchor = PopupAnchor.BottomLeft;
            PlacementGravity = PopupGravity.BottomRight;
        }
        box.AddHandler(KeyDownEvent, OnKey, RoutingStrategies.Tunnel);
        box.AddHandler(TextInputEvent, (_, _) => (_typed, _closed) = (true, false), RoutingStrategies.Tunnel);
        box.PropertyChanged += (_, e) =>
        {
            if (e.Property != TextBox.TextProperty && e.Property != TextBox.CaretIndexProperty || _taking) return;
            Queue();
        };
        box.LostFocus += (_, _) => { Close(); _source = null; };
    }

    private void Queue()
    {
        if (_queued || !_box.IsFocused) return;
        _queued = true;
        Dispatcher.UIThread.Post(() =>
        {
            _queued = false;
            Update(asked: false);
        }, DispatcherPriority.Input);
    }

    /// <summary>What fits at the caret now.</summary>
    public void Update(bool asked)
    {
        if (!_box.IsFocused || _closed && !asked) return;
        _source ??= _find();
        var text = _box.Text ?? "";
        var caret = _box.CaretIndex;
        // A caret that only goes through the text opens no list.
        var offer = asked || _typed ? _source?.Offer(text, caret, asked) : null;
        var call = _source?.Hint(text, caret);
        _offer = offer;
        if (offer is null && call is null) { Close(); return; }
        _list.ItemsSource = offer?.Entries;
        _list.SelectedIndex = offer is null ? -1 : 0;
        _list.IsVisible = offer is not null;
        if (offer is not null) _list.ScrollIntoView(0);
        ShowCall(call);
        ShowHelp(call);
        if (_box.AcceptsReturn && _box.GetVisualDescendants().OfType<TextPresenter>().FirstOrDefault() is { } letters && letters.TranslatePoint(default, _box) is { } at)
            PlacementRect = letters.TextLayout.HitTestTextPosition(offer?.Start ?? caret).Translate(at);
        IsOpen = true;
    }

    private void ShowCall(CallHint? call)
    {
        _call.IsVisible = call is not null;
        _call.Inlines?.Clear();
        if (call is null) return;
        _call.Inlines ??= [];
        _call.Inlines.Add(new Run(call.Name + "("));
        for (var index = 0; index < call.Arguments.Count; index++)
        {
            var argument = call.Arguments[index];
            var run = new Run(argument.Name + (argument.Type.Length > 0 ? ": " + argument.Type : "") + (argument.Default is { } value ? " = " + value : ""));
            if (index == call.Current)
            {
                run.FontWeight = FontWeight.Bold;
                run.Bind(TextElement.ForegroundProperty, new DynamicResourceExtension("FormulaFunctionBrush"));
            }
            _call.Inlines.Add(run);
            if (index < call.Arguments.Count - 1) _call.Inlines.Add(new Run(", "));
        }
        _call.Inlines.Add(new Run(")"));
    }

    private CallHint? _shownCall;
    private void ShowHelp(CallHint? call)
    {
        _shownCall = call;
        ShowHelp();
    }

    private void ShowHelp()
    {
        // Only what the row does not say already.
        _help.Text = _list.SelectedItem is not CompletionEntry entry ? _shownCall?.Help : entry.Help.TrimEnd('.', '。') == entry.About ? null : entry.Help;
        _help.IsVisible = !string.IsNullOrEmpty(_help.Text);
    }

    private static Control Row(CompletionEntry? entry)
    {
        if (entry is null) return new Panel();
        var word = new TextBlock { Text = entry.Label, FontFamily = FormulaInk.Code, VerticalAlignment = VerticalAlignment.Center };
        word.Bind(TextBlock.ForegroundProperty, new DynamicResourceExtension(entry.CaretBack > 0 ? "FormulaFunctionBrush" : "FormulaValueBrush"));
        var about = new TextBlock { Text = entry.About, TextTrimming = TextTrimming.CharacterEllipsis, VerticalAlignment = VerticalAlignment.Center };
        var type = new TextBlock { Text = entry.Type, VerticalAlignment = VerticalAlignment.Center };
        foreach (var text in new[] { about, type })
        {
            text.Bind(TextBlock.FontSizeProperty, new DynamicResourceExtension("EditorSmallFontSize"));
            text.Bind(TextBlock.ForegroundProperty, new DynamicResourceExtension(text == about ? "EffectForegroundBrush" : "EffectMutedForegroundBrush"));
        }
        Grid.SetColumn(about, 1);
        Grid.SetColumn(type, 2);
        var row = new Grid { ColumnDefinitions = new ColumnDefinitions("Auto,*,Auto"), ColumnSpacing = 12, Opacity = entry.Fits ? 1 : .7, Children = { word, about, type } };
        AutomationProperties.SetName(row, $"{entry.Label} {entry.About} {entry.Type}");
        return row;
    }

    private void OnKey(object? sender, KeyEventArgs e)
    {
        // A word that the input method is still putting together is its own: Enter takes that word, not one of the list.
        if (FormulaInk.IsComposing(_box)) return;
        if (e.Key == Key.Space && e.KeyModifiers.HasFlag(KeyModifiers.Control))
        {
            _closed = false;
            Update(asked: true);
            e.Handled = true;
            return;
        }
        if (e.Key is Key.Back or Key.Delete) (_typed, _closed) = (true, false);
        if (!IsOpen) return;
        var count = _offer?.Entries.Count ?? 0;
        switch (e.Key)
        {
            case Key.Escape:
                _closed = true;
                Close();
                break;
            case Key.Down or Key.Up when count > 0:
                _list.SelectedIndex = (_list.SelectedIndex + (e.Key == Key.Down ? 1 : count - 1)) % count;
                _list.ScrollIntoView(_list.SelectedIndex);
                break;
            case Key.Tab or Key.Enter when count > 0 && _list.SelectedItem is CompletionEntry entry:
                Take(entry);
                break;
            default: return;
        }
        e.Handled = true;
    }

    private void Take(CompletionEntry entry)
    {
        if (_offer is not { } offer) return;
        var text = _box.Text ?? "";
        if (offer.Start + offer.Length > text.Length) return;
        _taking = true;
        _box.SetCurrentValue(TextBox.TextProperty, text[..offer.Start] + entry.Insert + text[(offer.Start + offer.Length)..]);
        _box.CaretIndex = _box.SelectionStart = _box.SelectionEnd = offer.Start + entry.Insert.Length - entry.CaretBack;
        _taking = _typed = false;
        Taken?.Invoke();
        Update(asked: false); // the arguments of the call that was taken
        if (_offer is null && !_call.IsVisible) Close();
    }
}
