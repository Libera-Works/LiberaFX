using Avalonia;
using Avalonia.Controls;
using Avalonia.Input;
using Avalonia.Threading;
using Avalonia.VisualTree;

/// <summary>
/// Pointer and text input raised as Avalonia events inside the process. Nothing here touches the OS cursor, the OS
/// focus or a window message, so another window, a moved mouse or a different desktop DPI cannot fail a UI suite.
/// </summary>
internal static class InProcessInput
{
    private static ulong _time;
    private static InputElement? _lastFocusable;
    private static InputElement? _lostToDeactivation;
    private static bool _holding;

    /// <summary>
    /// Keeps keyboard focus independent of OS window activation for the whole test process. Windows takes the
    /// activation from a test window whenever another window is activated (a parallel suite, an engine, the user), and
    /// Avalonia then clears keyboard focus; without this a suite that clicks a text box and checks or types into it
    /// fails or passes depending on what else runs on the desktop. When an element loses focus to nothing while its
    /// window is not the active one, the element gets the focus back, as the window itself would on reactivation.
    /// Focus that moves to another element, or that an active window clears, is left alone. Call once per process.
    /// </summary>
    public static void HoldFocusAcrossActivation()
    {
        if (_holding) return;
        _holding = true;
        InputElement.LostFocusEvent.AddClassHandler<InputElement>((element, e) =>
        {
            // Without an old element the event is raised by hand, to set a typed value (NumberDrag): no focus was lost.
            if (!ReferenceEquals(element, e.Source) || e.OldFocusedElement is null) return;
            _lostToDeactivation = element;
            // The focus manager is still mid-change here; restore once it has settled.
            Dispatcher.UIThread.Post(RestoreFocusLostToDeactivation, DispatcherPriority.Send);
        }, handledEventsToo: true);
    }

    /// <summary>
    /// Gives the focus back to the element that lost it because its window lost the activation (see
    /// <see cref="HoldFocusAcrossActivation"/>). The helpers here call it after every pump, so a check right after a
    /// click or before typing never sees focus that the OS took away in the last moment of a pump.
    /// </summary>
    public static void RestoreFocusLostToDeactivation()
    {
        if (_lostToDeactivation is not { } element) return;
        _lostToDeactivation = null;
        if (TopLevel.GetTopLevel(element) is not Window { IsVisible: true, IsActive: false } window) return;
        if (window.FocusManager?.GetFocusedElement() is not null) return;
        if (!element.Focusable || !element.IsEffectivelyEnabled || !element.IsEffectivelyVisible) return;
        element.Focus();
    }

    /// <summary>
    /// The element that takes key and text input: the one with keyboard focus, or when focus was lost to a window
    /// activation change, the element the last click focused (the one the real window would still hold).
    /// </summary>
    public static InputElement FocusedTarget(Window window)
    {
        RestoreFocusLostToDeactivation();
        var focused = window.FocusManager?.GetFocusedElement() as InputElement;
        if (focused is null && _lastFocusable is { } last && TopLevel.GetTopLevel(last) == window)
        {
            last.Focus();
            focused = window.FocusManager?.GetFocusedElement() as InputElement ?? last;
        }
        return focused ?? throw new InvalidOperationException("No element has keyboard focus to type into.");
    }

    /// <summary>Presses and releases a key on the element that has keyboard focus.</summary>
    public static void PressKey(Window window, Key key)
    {
        var focused = FocusedTarget(window);
        focused.RaiseEvent(new KeyEventArgs { RoutedEvent = InputElement.KeyDownEvent, Key = key, Source = focused });
        focused.RaiseEvent(new KeyEventArgs { RoutedEvent = InputElement.KeyUpEvent, Key = key, Source = focused });
    }

    /// <summary>Moves onto, presses and releases the left button at a point of the control, routed from the control the hit test finds there.</summary>
    public static void Click(Control control, Window window, Point? positionInControl = null, Action? pump = null, int clickCount = 1)
    {
        var point = control.TranslatePoint(positionInControl ?? new Point(control.Bounds.Width / 2, control.Bounds.Height / 2), window)
            ?? throw new InvalidOperationException("The control is not in the window.");
        // Hit testing reads the rendered scene, which trails layout until the next frame, and a busy machine (suites run in
        // parallel) can leave it several frames behind. A Button only clicks when its release hit-tests onto itself, so wait
        // (bounded) until the rendered scene has the control under the point. If it never does, the click goes to the
        // control itself, which is what the click is meant for.
        bool Lands() => window.InputHitTest(point) is InputElement found && (found == control || control.IsVisualAncestorOf(found));
        // A command's CanExecute can also reach the control a frame late; a person waits for an enabled button too.
        for (var attempt = 0; attempt < 20 && (!Lands() || !control.IsEffectivelyEnabled); ++attempt) (pump ?? (() => Pump(window)))();
        var source = window.InputHitTest(point) is InputElement hit && (hit == control || control.IsVisualAncestorOf(hit)) ? hit : control;
        var pointer = new Pointer(Pointer.GetNextFreeId(), PointerType.Mouse, true);
        source.RaiseEvent(new PointerEventArgs(InputElement.PointerMovedEvent, source, pointer, window, point, ++_time,
            new(RawInputModifiers.None, PointerUpdateKind.Other), KeyModifiers.None));
        source.RaiseEvent(new PointerPressedEventArgs(source, pointer, window, point, ++_time,
            new(RawInputModifiers.LeftMouseButton, PointerUpdateKind.LeftButtonPressed), KeyModifiers.None, clickCount));
        // Read the focus the press gave before pumping: Windows can deactivate the window during the pump (another
        // suite's window or an engine takes the activation), which clears Avalonia's focus.
        var pressedFocus = window.FocusManager?.GetFocusedElement() as InputElement;
        // Likewise a Button's pressed state: losing the activation cancels it (capture lost) before the release.
        var button = (source as Visual)?.GetSelfAndVisualAncestors().OfType<Button>().FirstOrDefault();
        var pressedButton = button is { IsPressed: true, ClickMode: ClickMode.Release };
        (pump ?? (() => Pump(window)))();
        _lastFocusable = window.FocusManager?.GetFocusedElement() as InputElement ?? pressedFocus ??
            source.GetSelfAndVisualAncestors().OfType<InputElement>().FirstOrDefault(element => element.Focusable);
        var release = pointer.Captured as InputElement ?? source;
        // A Button clicks on release only while still pressed and when its own hit test (the rendered scene) finds it
        // under the point. When the scene lags or the activation moved, the Button stays silent although the press went
        // to it; click it as the release would have.
        var clicked = false;
        void Clicked(object? sender, Avalonia.Interactivity.RoutedEventArgs e) => clicked = true;
        if (pressedButton) button!.Click += Clicked;
        release.RaiseEvent(new PointerReleasedEventArgs(release, pointer, window, point, ++_time,
            new(RawInputModifiers.None, PointerUpdateKind.LeftButtonReleased), KeyModifiers.None, MouseButton.Left));
        if (pressedButton) button!.Click -= Clicked;
        if (pressedButton && !clicked && button!.IsEffectivelyEnabled && TopLevel.GetTopLevel(button) == window)
        {
            button.RaiseEvent(new Avalonia.Interactivity.RoutedEventArgs(Button.ClickEvent));
            if (button.Command?.CanExecute(button.CommandParameter) == true) button.Command.Execute(button.CommandParameter);
        }
        (pump ?? (() => Pump(window)))();
        RestoreFocusLostToDeactivation();
    }

    /// <summary>Presses the left button at one point of the control, moves through <paramref name="steps"/> places to
    /// another and releases there (a drag inside the control, e.g. a pad or a slider).</summary>
    public static void Drag(Control control, Window window, Point from, Point to, int steps = 4, Action? pump = null)
    {
        Point InWindow(Point local) => control.TranslatePoint(local, window)
            ?? throw new InvalidOperationException("The control is not in the window.");
        var pointer = new Pointer(Pointer.GetNextFreeId(), PointerType.Mouse, true);
        var start = InWindow(from);
        control.RaiseEvent(new PointerPressedEventArgs(control, pointer, window, start, ++_time,
            new(RawInputModifiers.LeftMouseButton, PointerUpdateKind.LeftButtonPressed), KeyModifiers.None, 1));
        for (var step = 1; step <= steps; step++)
        {
            var local = new Point(from.X + (to.X - from.X) * step / steps, from.Y + (to.Y - from.Y) * step / steps);
            var target = pointer.Captured as InputElement ?? control;
            target.RaiseEvent(new PointerEventArgs(InputElement.PointerMovedEvent, target, pointer, window, InWindow(local), ++_time,
                new(RawInputModifiers.LeftMouseButton, PointerUpdateKind.Other), KeyModifiers.None));
        }
        (pump ?? (() => Pump(window)))();
        var release = pointer.Captured as InputElement ?? control;
        release.RaiseEvent(new PointerReleasedEventArgs(release, pointer, window, InWindow(to), ++_time,
            new(RawInputModifiers.None, PointerUpdateKind.LeftButtonReleased), KeyModifiers.None, MouseButton.Left));
        (pump ?? (() => Pump(window)))();
    }

    /// <summary>Types text into the element that has keyboard focus, as the platform text input would.</summary>
    public static void TypeText(Window window, string text)
    {
        var focused = FocusedTarget(window);
        focused.RaiseEvent(new TextInputEventArgs { RoutedEvent = InputElement.TextInputEvent, Text = text, Source = focused });
    }

    private static void Pump(Window window)
    {
        var frame = new DispatcherFrame();
        var timer = new DispatcherTimer { Interval = TimeSpan.FromMilliseconds(100) };
        timer.Tick += (_, _) => { timer.Stop(); frame.Continue = false; };
        timer.Start();
        Dispatcher.UIThread.PushFrame(frame);
        window.UpdateLayout();
        RestoreFocusLostToDeactivation();
    }
}
