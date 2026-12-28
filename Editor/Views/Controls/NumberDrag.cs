using System.Globalization;
using Avalonia;
using Avalonia.Automation;
using Avalonia.Controls;
using Avalonia.Data;
using Avalonia.Input;
using Avalonia.Interactivity;
using Avalonia.Markup.Xaml.MarkupExtensions;
using Avalonia.Threading;
using Avalonia.VisualTree;
using LiberaFx.ViewModels.Graph;

namespace LiberaFx.Views.Controls;

public enum NumberKind { None, Real, Whole }

/// <summary>
/// #436: dragging left or right on a number box changes its value. A press without a move edits the text as before, and a
/// box that has the keyboard selects text. Shift is 10 times as fast, Ctrl a tenth; Esc gives the old value back. The value
/// is set once, at the end, the way leaving the box sets a typed one, so one drag is one undo.
/// A TextBox takes part with <c>NumberDrag.Kind</c>; every NumericUpDown does by the style in EditorChrome.
/// </summary>
public sealed class NumberDrag
{
    /// <summary>A press that moves less than this is a click.</summary>
    internal const double Threshold = 3;
    private static readonly TimeSpan LiveInterval = TimeSpan.FromMilliseconds(100);

    public static readonly AttachedProperty<NumberKind> KindProperty =
        AvaloniaProperty.RegisterAttached<NumberDrag, Control, NumberKind>("Kind");
    public static readonly AttachedProperty<double> MinimumProperty =
        AvaloniaProperty.RegisterAttached<NumberDrag, Control, double>("Minimum", double.NegativeInfinity);
    public static readonly AttachedProperty<double> MaximumProperty =
        AvaloniaProperty.RegisterAttached<NumberDrag, Control, double>("Maximum", double.PositiveInfinity);
    /// <summary>The steps the value goes in, at most one per pixel; 0 takes one that fits the size of the value.</summary>
    public static readonly AttachedProperty<double> StepProperty =
        AvaloniaProperty.RegisterAttached<NumberDrag, Control, double>("Step");
    /// <summary>The box shows and reads numbers with a point in every language.</summary>
    public static readonly AttachedProperty<bool> InvariantProperty =
        AvaloniaProperty.RegisterAttached<NumberDrag, Control, bool>("Invariant");

    private static readonly AttachedProperty<Action<string?>?> LiveProperty =
        AvaloniaProperty.RegisterAttached<NumberDrag, Control, Action<string?>?>("Live");
    private static readonly AttachedProperty<Action?> DoneProperty =
        AvaloniaProperty.RegisterAttached<NumberDrag, Control, Action?>("Done");
    private static readonly AttachedProperty<bool> AttachedProperty =
        AvaloniaProperty.RegisterAttached<NumberDrag, Control, bool>("Attached");

    private static NumberDrag? _current;

    static NumberDrag() => KindProperty.Changed.AddClassHandler<Control>((control, _) => Attach(control));

    public static NumberKind GetKind(Control control) => control.GetValue(KindProperty);
    public static void SetKind(Control control, NumberKind value) => control.SetValue(KindProperty, value);
    public static double GetMinimum(Control control) => control.GetValue(MinimumProperty);
    public static void SetMinimum(Control control, double value) => control.SetValue(MinimumProperty, value);
    public static double GetMaximum(Control control) => control.GetValue(MaximumProperty);
    public static void SetMaximum(Control control, double value) => control.SetValue(MaximumProperty, value);
    public static double GetStep(Control control) => control.GetValue(StepProperty);
    public static void SetStep(Control control, double value) => control.SetValue(StepProperty, value);
    public static bool GetInvariant(Control control) => control.GetValue(InvariantProperty);
    public static void SetInvariant(Control control, bool value) => control.SetValue(InvariantProperty, value);

    /// <summary>A box made in code whose numbers have a point in every language.</summary>
    internal static TextBox Enable(TextBox box, bool whole = false, double minimum = double.NegativeInfinity,
        double maximum = double.PositiveInfinity, double step = 0)
    {
        SetInvariant(box, true);
        SetMinimum(box, minimum);
        SetMaximum(box, maximum);
        SetStep(box, step);
        SetKind(box, whole ? NumberKind.Whole : NumberKind.Real);
        return box;
    }

    /// <summary>What shows the value while it is dragged, at most ten times a second; null when the drag is over.</summary>
    internal static void SetLive(TextBox box, Action<string?> show) => box.SetValue(LiveProperty, show);

    /// <summary>Runs <paramref name="changed"/> when the value changes, but only once for a drag: at its end.</summary>
    internal static void OnChanged(NumericUpDown box, Action changed)
    {
        box.SetValue(DoneProperty, changed);
        box.ValueChanged += (_, _) => { if (!IsDragging(box)) changed(); };
    }

    /// <summary>The value on show is that of a drag which is not over.</summary>
    internal static bool IsDragging(Control box) => _current is { _active: true } drag && ReferenceEquals(drag._host, box);

    /// <summary>The name beside a box drags the value of the box.</summary>
    internal static void AttachLabel(Control label, TextBox box, bool ownTip = false)
    {
        label.Cursor = new Cursor(StandardCursorType.SizeWestEast);
        if (!ownTip) label.Bind(ToolTip.TipProperty, Help());
        Listen(label, () => (box, box));
    }

    private static DynamicResourceExtension Help() => new("Text.Panels.ScrubValueHelp");

    private static void Attach(Control control)
    {
        if (GetKind(control) == NumberKind.None || control.GetValue(AttachedProperty)) return;
        control.SetValue(AttachedProperty, true);
        if (!control.IsSet(ToolTip.TipProperty)) control.Bind(ToolTip.TipProperty, Help());
        if (!control.IsSet(AutomationProperties.HelpTextProperty)) control.Bind(AutomationProperties.HelpTextProperty, Help());
        Listen(control, () => BoxOf(control) is { } box ? (control, box) : null);
        control.PointerEntered += (_, _) => ShowCursor(control);
        string? shown = null;
        control.GotFocus += (_, _) =>
        {
            ShowCursor(control);
            shown = (control as TextBox)?.Text;
        };
        control.LostFocus += (_, _) =>
        {
            ShowCursor(control);
            if (control is TextBox box && shown is { } before && before.Contains(CultureOf(box).NumberFormat.NumberDecimalSeparator, StringComparison.Ordinal))
                Dispatcher.UIThread.Post(() => ShowPoint(box));
        };
    }

    // The value was already 1 and somebody typed "1": the binding sees no change, and the box would keep the text without its point (#598).
    // Only where the box had one: frames and seeds have none.
    private static void ShowPoint(TextBox box)
    {
        if (!box.IsKeyboardFocusWithin && BindingOperations.GetBindingExpressionBase(box, TextBox.TextProperty) is not null && box.Text is { } text && NumberText.WithPoint(text, CultureOf(box)) != text)
            box.SetCurrentValue(TextBox.TextProperty, NumberText.WithPoint(text, CultureOf(box)));
    }

    private static TextBox? BoxOf(Control control) =>
        control as TextBox ?? control.GetVisualDescendants().OfType<TextBox>().FirstOrDefault();

    private static void ShowCursor(Control control)
    {
        if (BoxOf(control) is not { } box) return;
        if (CanDrag(control, box, out _)) box.Cursor = new Cursor(StandardCursorType.SizeWestEast);
        else box.ClearValue(InputElement.CursorProperty);
    }

    private static bool CanDrag(Control host, TextBox box, out decimal value)
    {
        value = 0;
        return GetKind(host) != NumberKind.None && host.IsEffectivelyEnabled && box.IsEffectivelyEnabled && !box.IsReadOnly &&
            !box.IsKeyboardFocusWithin && (host is not NumericUpDown number || !number.IsReadOnly) && TryRead(host, box, out value);
    }

    private static bool TryRead(Control host, TextBox box, out decimal value)
    {
        value = 0;
        if (host is not NumericUpDown number)
            return decimal.TryParse(box.Text?.Trim(), NumberStyles.Float, CultureOf(host), out value);
        value = number.Value ?? 0;
        return number.Value is not null;
    }

    private static CultureInfo CultureOf(Control host) => GetInvariant(host) ? CultureInfo.InvariantCulture : CultureInfo.CurrentCulture;

    private static void Listen(Control surface, Func<(Control Host, TextBox Box)?> find)
    {
        // Before the box itself: it would take the keyboard, and with it the drag, at the press.
        surface.AddHandler(InputElement.PointerPressedEvent, (_, e) =>
        {
            if (_current is not null || e.Pointer.Type == PointerType.Touch || !e.GetCurrentPoint(surface).Properties.IsLeftButtonPressed ||
                find() is not { } target || TopLevel.GetTopLevel(surface) is not { } top) return;
            if (ReferenceEquals(surface, target.Host) && (e.Source is not Visual source || !IsText(source, target.Box))) return;
            if (!CanDrag(target.Host, target.Box, out var value)) return;
            _current = new NumberDrag(surface, target.Host, target.Box, top, e, value);
            e.Handled = true;
        }, RoutingStrategies.Tunnel);
        surface.AddHandler(InputElement.PointerMovedEvent, (_, e) =>
        {
            if (Of(surface, e.Pointer) is not { } drag) return;
            drag.Move(e.GetPosition(drag._top).X, e.KeyModifiers);
            e.Handled = true;
        }, RoutingStrategies.Tunnel);
        surface.AddHandler(InputElement.PointerReleasedEvent, (_, e) =>
        {
            if (e.InitialPressMouseButton != MouseButton.Left || Of(surface, e.Pointer) is not { } drag) return;
            e.Handled = true;
            if (drag._active) drag.End(keep: true);
            else drag.Click(e);
        }, RoutingStrategies.Tunnel);
        surface.PointerCaptureLost += (_, e) => Of(surface, e.Pointer)?.End(keep: false);
        surface.DetachedFromVisualTree += (_, _) => { if (_current is { } drag && ReferenceEquals(drag._surface, surface)) drag.End(keep: false); };
    }

    private static NumberDrag? Of(Control surface, IPointer pointer) =>
        _current is { } drag && ReferenceEquals(drag._surface, surface) && ReferenceEquals(drag._pointer, pointer) ? drag : null;

    // The buttons of a number box, and one inside a text box, stay buttons.
    private static bool IsText(Visual source, TextBox box) =>
        source.GetSelfAndVisualAncestors().TakeWhile(visual => !ReferenceEquals(visual, box)).All(visual => visual is not Button) &&
        (ReferenceEquals(source, box) || box.IsVisualAncestorOf(source));

    private readonly Control _surface, _host;
    private readonly TextBox _box;
    private readonly TopLevel _top;
    private readonly IPointer _pointer;
    private readonly string? _oldText;
    private readonly decimal _old, _given, _step, _minimum, _maximum;
    private readonly bool _whole;
    private readonly double _start;
    private bool _active;
    private double _anchor;
    private decimal _from, _value, _speed = 1;
    private DispatcherTimer? _live;
    private bool _liveDue;

    private NumberDrag(Control surface, Control host, TextBox box, TopLevel top, PointerPressedEventArgs e, decimal value)
    {
        (_surface, _host, _box, _top, _pointer) = (surface, host, box, top, e.Pointer);
        _start = e.GetPosition(top).X;
        _oldText = box.Text;
        _old = _from = _value = value;
        if (host is NumericUpDown number)
        {
            (_minimum, _maximum) = (number.Minimum, number.Maximum);
            _whole = GetKind(host) == NumberKind.Whole || number.Increment == decimal.Truncate(number.Increment) && !(number.FormatString ?? "").Contains('.');
        }
        else
        {
            (_minimum, _maximum) = (Limit(GetMinimum(host), decimal.MinValue), Limit(GetMaximum(host), decimal.MaxValue));
            _whole = GetKind(host) == NumberKind.Whole;
        }
        _given = Limit(GetStep(host), 0);
        _step = StepFor(value, _whole, GetStep(host), _minimum, _maximum);
        _pointer.Capture(surface);
    }

    private static decimal Limit(double limit, decimal open) => Math.Abs(limit) < 1e28 ? (decimal)limit : open;

    /// <summary>The change per pixel: the given step, else about a hundredth of the value as 1, 2 or 5 times a power of ten.
    /// A small whole number changes by one every few pixels.</summary>
    internal static decimal StepFor(decimal value, bool whole, double given = 0, decimal minimum = decimal.MinValue, decimal maximum = decimal.MaxValue)
    {
        var limited = minimum > decimal.MinValue && maximum < decimal.MaxValue;
        var range = limited ? (double)maximum - (double)minimum : 0;
        // A few large steps would be over within some pixels: the whole range takes at least 200 of them.
        if (given > 0 && given < 1e28) return (decimal)(range > 0 ? Math.Min(given, range / 200) : given);
        var size = Math.Abs((double)value) / 100;
        // From 0 there is no size to go by; a narrow range asks for small steps.
        if (size == 0) size = range > 0 ? Math.Min(.01, range / 200) : .01;
        if (size < 1e-20) size = 1e-20;
        var power = Math.Floor(Math.Log10(size) + 1e-9);
        var lead = size / Math.Pow(10, power);
        var round = lead >= 5 - 1e-6 ? 5m : lead >= 2 - 1e-6 ? 2m : 1m;
        var unit = 1m;
        for (var i = 0; i < Math.Abs(power); i++) unit = power < 0 ? unit / 10 : unit * 10;
        return whole ? Math.Max(.1m, round * unit) : round * unit;
    }

    private void Move(double x, KeyModifiers keys)
    {
        var speed = keys.HasFlag(KeyModifiers.Shift) ? 10m : keys.HasFlag(KeyModifiers.Control) ? .1m : 1m;
        if (!_active)
        {
            if (Math.Abs(x - _start) < Threshold) return;
            // What is still typed in another box is set first, as a click here would.
            if (_top.FocusManager?.GetFocusedElement() is TextBox) _top.FocusManager.Focus(null);
            if (!ReferenceEquals(_current, this)) return; // setting it built this box anew
            _active = true;
            _anchor = _start + Math.Sign(x - _start) * Threshold;
            _speed = speed;
            _top.AddHandler(InputElement.KeyDownEvent, OnKey, RoutingStrategies.Tunnel);
        }
        if (speed != _speed) (_from, _anchor, _speed) = (_value, x, speed);
        decimal next;
        try { next = _from + (decimal)Math.Round(x - _anchor) * _step * _speed; }
        catch (OverflowException) { return; }
        // At a limit the way back starts at once, however far the mouse went on.
        var kept = Math.Clamp(next, Math.Min(_minimum, _old), Math.Max(_maximum, _old));
        if (kept != next) (_from, _anchor) = (kept, x);
        if (kept == _value) return;
        _value = kept;
        Show(Rounded);
        ShowLive();
    }

    // On the steps of the box, counted from the old value; Ctrl goes between them. A whole number stays whole.
    private decimal Rounded
    {
        get
        {
            var grid = _given <= 0 ? 0 : _speed < 1 ? _given / 10 : _given;
            if (_whole) grid = Math.Max(1, Math.Round(grid));
            return grid == 0 ? _value : Math.Clamp(_old + Math.Round((_value - _old) / grid) * grid, Math.Min(_minimum, _old), Math.Max(_maximum, _old));
        }
    }

    // With a point where the box has one: 2.0 for a number with a fraction, 2 for a whole one (#598).
    private string TextOf(decimal value) => value == _old && _oldText is { } old ? old
        : value.ToString(_whole || decimal.Truncate(_old) == _old && _oldText?.Contains(CultureOf(_host).NumberFormat.NumberDecimalSeparator, StringComparison.Ordinal) != true
            ? "0.############################" : "0.0###########################", CultureOf(_host));

    private void Show(decimal value)
    {
        if (_host is NumericUpDown number) number.SetCurrentValue(NumericUpDown.ValueProperty, value);
        else _box.SetCurrentValue(TextBox.TextProperty, TextOf(value));
    }

    private void OnKey(object? sender, KeyEventArgs e)
    {
        if (e.Key != Key.Escape) return;
        e.Handled = true;
        End(keep: false);
    }

    private void ShowLive()
    {
        if (_box.GetValue(LiveProperty) is not { } show) return;
        _liveDue = true;
        if (_live is not null) return;
        _live = new DispatcherTimer(LiveInterval, DispatcherPriority.Input, (_, _) => Tell());
        _live.Start();
        Tell();
        void Tell()
        {
            if (!_liveDue || !ReferenceEquals(_current, this)) return;
            _liveDue = false;
            show(_box.Text);
        }
    }

    private void End(bool keep)
    {
        // Still during the drag, so that the way back is no change either.
        if (_active && !keep && _host is NumericUpDown back) back.SetCurrentValue(NumericUpDown.ValueProperty, _old);
        _current = null;
        _live?.Stop();
        _top.RemoveHandler(InputElement.KeyDownEvent, OnKey);
        if (ReferenceEquals(_pointer.Captured, _surface)) _pointer.Capture(null);
        if (!_active) return;
        if (_host is NumericUpDown number)
        {
            if (keep && number.Value != _old) _host.GetValue(DoneProperty)?.Invoke();
        }
        else if (!keep) _box.SetCurrentValue(TextBox.TextProperty, _oldText);
        else if (TextOf(Rounded) is var text && text != _oldText)
        {
            _box.SetCurrentValue(TextBox.TextProperty, text); // the box may have shown its old value again meanwhile
            // Every box sets its value when the keyboard leaves it, by its binding or by its own handler.
            _box.RaiseEvent(new FocusChangedEventArgs(InputElement.GotFocusEvent));
            _box.RaiseEvent(new FocusChangedEventArgs(InputElement.LostFocusEvent));
        }
        if (_live is not null) _box.GetValue(LiveProperty)?.Invoke(null);
    }

    // A press without a move: the keyboard goes to the box, and the caret to where the press was.
    private void Click(PointerReleasedEventArgs e)
    {
        End(keep: false);
        if (!ReferenceEquals(_surface, _host)) return;
        _box.Focus(NavigationMethod.Pointer, e.KeyModifiers);
        if (_box.GetVisualDescendants().OfType<Avalonia.Controls.Presenters.TextPresenter>().FirstOrDefault() is not { } presenter) return;
        presenter.MoveCaretToPoint(e.GetPosition(presenter));
        _box.CaretIndex = _box.SelectionStart = _box.SelectionEnd = presenter.CaretIndex;
    }
}
