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
using LiberaFx.Models.Appearance;
using LiberaFx.Models.Graph;
using LiberaFx.Converter.Language;
using LiberaFx.Services.Language;
using LiberaFx.Services.Preview;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;
using LiberaFx.Views.Controls;

namespace LiberaFx.Views.Graph;

/// <summary>
/// #612: the inputs and outputs of a Code node in the Inspector, when its card is selected and while its text is open. Each edit changes the lines of the text (<see cref="CodePins"/>), and an edit in the text
/// changes what stands here.
/// </summary>
public sealed class CodeInspectorView : UserControl
{
    private readonly GraphWorkspaceViewModel _graph;
    private readonly Guid[] _path;
    private readonly PinList _inputs, _outputs;
    private readonly TextBlock _mistake = new() { Name = "CodePinsMistake", TextWrapping = TextWrapping.Wrap };
    private readonly TextBlock _note = new() { Name = "CodePinsNote", TextWrapping = TextWrapping.Wrap };
    private readonly Button _toCards = new() { Name = "CodeToCards", HorizontalAlignment = HorizontalAlignment.Left };
    private CodeValues? _seen;
    private GraphSnapshot? _followed;
    private bool _queued;

    public CodeInspectorView(GraphWorkspaceViewModel graph, Guid[] path)
    {
        (_graph, _path) = (graph, path);
        (_inputs, _outputs) = (new(this, true), new(this, false));
        _mistake.Bind(TextBlock.ForegroundProperty, new DynamicResourceExtension("FormulaMistakeBrush"));
        _note.Bind(TextBlock.ForegroundProperty, new DynamicResourceExtension("EffectMutedForegroundBrush"));
        _note.Bind(TextBlock.FontSizeProperty, new DynamicResourceExtension("EditorSmallFontSize"));
        Content = new StackPanel { Spacing = 6, Children = { _inputs, _outputs, _mistake, _note, _toCards } };
        _toCards.Click += (_, _) => _graph.RunAuthoringAction(() => _graph.TurnIntoCards(_path));
        Refresh();
    }

    public bool Shows(GraphWorkspaceViewModel graph, IReadOnlyList<Guid> path) => ReferenceEquals(graph, _graph) && _path.SequenceEqual(path);

    protected override void OnAttachedToVisualTree(VisualTreeAttachmentEventArgs e)
    {
        base.OnAttachedToVisualTree(e);
        _graph.History.StateChanged += OnChanged;
        LocalizationService.Shared.LanguageChanged += OnChanged;
        _seen = new CodeValues(ShowValues);
        _followed = null;
        Refresh();
    }

    protected override void OnDetachedFromVisualTree(VisualTreeAttachmentEventArgs e)
    {
        _graph.History.StateChanged -= OnChanged;
        LocalizationService.Shared.LanguageChanged -= OnChanged;
        _seen?.Dispose();
        _seen = null;
        base.OnDetachedFromVisualTree(e);
    }

    private void OnChanged(object? sender, EventArgs e)
    {
        if (_queued) return;
        _queued = true;
        Dispatcher.UIThread.Post(() => { _queued = false; Refresh(); });
    }

    private void Refresh()
    {
        if (_graph.CodeAt(_path) is not { Code: { } text } code) return;
        var pins = CodePins.Of(text);
        var locked = _graph.IsCodeLocked(_path);
        _inputs.Show([.. pins.Where(pin => pin.IsInput)], code, !locked);
        _outputs.Show([.. pins.Where(pin => !pin.IsInput)], code, !locked);
        var read = _graph.ReadCode(_path);
        _mistake.Text = read is null ? null : GraphWorkspaceViewModel.CodeProblem([.. read.Problems, .. _graph.CodeProblemsOnGpu(_path)]);
        _mistake.IsVisible = _mistake.Text is not null;
        _note.Text = LocalizationService.Shared.Get(CodePictures.IsPlace(_graph.CodePlaceOf(_path)) ? "Code.ValuesHelp.Picture" : "Code.ValuesHelp");
        _toCards.Content = LocalizationService.Shared.Get("Code.ToCards");
        ToolTip.SetTip(_toCards, LocalizationService.Shared.Get("Code.ToCardsHelp"));
        _toCards.IsEnabled = !locked && read is not { HasMistakes: true };
        if (_seen is { } seen && !ReferenceEquals(_followed, code))
        {
            _followed = code;
            seen.Follow(code);
        }
        ShowValues();
    }

    private void ShowValues()
    {
        if (!Dispatcher.UIThread.CheckAccess()) Dispatcher.UIThread.Post(ShowValues);
        else _outputs.ShowValues(_seen);
    }

    private void Edit(Func<string, string?> edit, string? removed = null)
    {
        _graph.RunAuthoringAction(() => _graph.EditCodePins(_path, edit, removed));
        Refresh(); // also when nothing changed: the box shows what the text says
    }

    private sealed class PinList : Border
    {
        private readonly CodeInspectorView _owner;
        private readonly bool _isInput;
        private readonly StackPanel _rows = new() { Spacing = 4 };
        private readonly TextBlock _title = new() { VerticalAlignment = VerticalAlignment.Center };
        private readonly IconButton _add = new() { Icon = EditorIcon.Add };
        private readonly List<PinRow> _pins = [];

        public PinList(CodeInspectorView owner, bool isInput)
        {
            (_owner, _isInput, Name) = (owner, isInput, isInput ? "CodeInputs" : "CodeOutputs");
            Classes.Add("editor-card");
            _title.Classes.Add("editor-heading");
            _add.Classes.Add("editor-tool");
            _add.Name = isInput ? "AddCodeInput" : "AddCodeOutput";
            _add.Click += (_, _) =>
            {
                _owner.Edit(text => CodePins.Add(text, _isInput));
                // The name is what somebody types next.
                Dispatcher.UIThread.Post(() => _pins.LastOrDefault()?.FocusName(), DispatcherPriority.Loaded);
            };
            Grid.SetColumn(_add, 1);
            Child = new StackPanel { Spacing = 6, Children = { new Grid { ColumnDefinitions = new ColumnDefinitions("*,Auto"), Children = { _title, _add } }, _rows } };
        }

        public void Show(IReadOnlyList<CodePin> pins, GraphSnapshot code, bool canEdit)
        {
            var text = LocalizationService.Shared;
            _title.Text = text.Get(_isInput ? "Code.Inputs" : "Code.Outputs");
            var add = text.Get(_isInput ? "Code.AddInput" : "Code.AddOutput");
            ToolTip.SetTip(_add, add);
            AutomationProperties.SetName(_add, add);
            _add.IsEnabled = canEdit;
            // The rows stay, so that the keyboard does.
            while (_pins.Count > pins.Count)
            {
                _pins.RemoveAt(_pins.Count - 1);
                _rows.Children.RemoveAt(_rows.Children.Count - 1);
            }
            while (_pins.Count < pins.Count)
            {
                _pins.Add(new PinRow(_owner, _isInput));
                _rows.Children.Add(_pins[^1]);
            }
            for (var index = 0; index < pins.Count; index++)
                _pins[index].Show(pins[index], pins[index].IsInput ? pins[index].Type
                    : code.Nodes.FirstOrDefault(node => node.Name == pins[index].Name && GroupBoundarySchema.IsOutput(node.Kind)) is { } node ? CodePins.TypeWord(node.PortType) : "", index, pins.Count, canEdit);
            _rows.IsVisible = pins.Count > 0;
        }

        public void ShowValues(CodeValues? seen)
        {
            foreach (var row in _pins) row.ShowValue(seen);
        }
    }

    private sealed class PinRow : Grid
    {
        private readonly CodeInspectorView _owner;
        private readonly TextBox _name = new() { Name = "CodePinName", MinWidth = 0 };
        private readonly ComboBox _type = new() { Name = "CodePinType", ItemsSource = CodePins.Types, HorizontalAlignment = HorizontalAlignment.Stretch, MinWidth = 0 };
        private readonly TextBlock _typeText = new() { Name = "CodePinTypeText", VerticalAlignment = VerticalAlignment.Center };
        private readonly TextBox _value = new() { Name = "CodePinValue", MinWidth = 0, FontFamily = FormulaInk.Code };
        private readonly TextBlock _now = new() { Name = "CodePinNow", FontFamily = FormulaInk.Code, VerticalAlignment = VerticalAlignment.Center, TextTrimming = TextTrimming.CharacterEllipsis };
        private readonly Button _more = new() { Name = "CodePinMore", Content = "⋯", Padding = new Thickness(6, 0), VerticalAlignment = VerticalAlignment.Center };
        private CodePin _pin = new(0, true, "", "", "");
        private bool _showing;

        public PinRow(CodeInspectorView owner, bool isInput)
        {
            _owner = owner;
            Name = "CodePinRow";
            (ColumnDefinitions, ColumnSpacing) = (new ColumnDefinitions("3*,2.4*,2.6*,Auto"), 4);
            Control type = isInput ? _type : _typeText, value = isInput ? _value : _now;
            SetColumn(type, 1);
            SetColumn(value, 2);
            SetColumn(_more, 3);
            Children.AddRange([_name, type, value, _more]);
            _more.Classes.Add("editor-tool");
            _typeText.Bind(TextBlock.ForegroundProperty, new DynamicResourceExtension("EffectMutedForegroundBrush"));
            _now.Bind(TextBlock.ForegroundProperty, new DynamicResourceExtension("FormulaFunctionBrush"));
            _type.Bind(HeightProperty, new DynamicResourceExtension("EditorInputHeight"));
            Finish(_name, () =>
            {
                var name = _name.Text ?? "";
                if (name.Trim() == _pin.Name) return;
                var isTaken = false;
                _owner.Edit(text => CodePins.Rename(text, _pin, name) is { } next ? next : (isTaken = true, text).text);
                if (isTaken) _owner._graph.ReportStatus(LocalizationService.Shared.Get("Code.NameTaken", name.Trim()));
            });
            Finish(_value, () =>
            {
                var said = _value.Text ?? "";
                if (said.Trim() != _pin.Value) _owner.Edit(text => CodePins.WithValue(text, _pin, said));
            });
            _type.SelectionChanged += (_, _) =>
            {
                if (!_showing && _type.SelectedItem is string chosen && chosen != _pin.Type) _owner.Edit(text => CodePins.WithType(text, _pin, chosen));
            };
            _more.Click += (_, _) => ShowMenu();
            ContextRequested += (_, e) => { ShowMenu(); e.Handled = true; };
        }

        private void ShowMenu()
        {
            FlyoutBase.SetAttachedFlyout(_more, Menu());
            FlyoutBase.ShowAttachedFlyout(_more);
        }

        // Enter and the keyboard going elsewhere take what was typed; Esc gives the old text back.
        private void Finish(TextBox box, Action take)
        {
            box.LostFocus += (_, _) => { if (!_showing) take(); };
            box.KeyDown += (_, e) =>
            {
                if (e.Key == Key.Enter) take();
                else if (e.Key == Key.Escape) Fill();
                else return;
                e.Handled = true;
            };
        }

        private int _index, _count;

        public void Show(CodePin pin, string type, int index, int count, bool canEdit)
        {
            (_index, _count) = (index, count);
            var same = pin.Name == _pin.Name && pin.Value == _pin.Value;
            _pin = pin;
            // Somebody who types in the row goes on with it, as long as it is the same.
            if (!same || !_name.IsFocused && !_value.IsFocused) Fill();
            _showing = true;
            _type.SelectedItem = CodePins.Types.Contains(type) ? type : null;
            _typeText.Text = type;
            _showing = false;
            (_name.IsReadOnly, _value.IsReadOnly) = (!canEdit, !canEdit);
            (_type.IsEnabled, _more.IsEnabled) = (canEdit, canEdit);
            var text = LocalizationService.Shared;
            AutomationProperties.SetName(_name, text.Get("Code.Pin.Name", pin.Name));
            AutomationProperties.SetName(_type, text.Get("Code.Pin.Type", pin.Name));
            AutomationProperties.SetName(_value, text.Get("Code.Pin.Value", pin.Name));
            AutomationProperties.SetName(_more, text.Get("Code.Pin.More", pin.Name));
            ToolTip.SetTip(_value, text.Get("Code.Pin.ValueHelp"));
            ToolTip.SetTip(_typeText, text.Get("Code.Pin.TypeFollows"));
            ToolTip.SetTip(_more, text.Get("Code.Pin.More", pin.Name));
        }

        private void Fill()
        {
            _showing = true;
            (_name.Text, _value.Text) = (_pin.Name, _pin.Value);
            _showing = false;
        }

        public void ShowValue(CodeValues? seen)
        {
            _now.Text = seen?.Now(_pin.Name) ?? "–";
            ToolTip.SetTip(_now, _pin.Value);
        }

        public void FocusName()
        {
            _name.Focus();
            _name.SelectAll();
        }

        private MenuFlyout Menu()
        {
            var text = LocalizationService.Shared;
            MenuItem Item(string name, string key, bool can, Action<CodePin> act)
            {
                var item = new MenuItem { Name = name, Header = text.Get(key), IsEnabled = can };
                item.Click += (_, _) => act(_pin);
                return item;
            }
            return new MenuFlyout
            {
                Items =
                {
                    Item("CodePinUp", "Code.Pin.Up", _index > 0, pin => _owner.Edit(said => CodePins.Move(said, pin, -1))),
                    Item("CodePinDown", "Code.Pin.Down", _index < _count - 1, pin => _owner.Edit(said => CodePins.Move(said, pin, 1))),
                    new Separator(),
                    Item("CodePinRemove", "Code.Pin.Remove", true, pin => _owner.Edit(said => CodePins.Remove(said, pin), pin.Name))
                }
            };
        }
    }
}
