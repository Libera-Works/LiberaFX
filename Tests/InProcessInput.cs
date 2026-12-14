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

    /// <summary>
    /// The element that takes key and text input. Windows takes keyboard focus away from a window another window
    /// has just activated (a parallel suite, an engine, the user), which clears Avalonia's focus; the element the
    /// last click focused is the one the real window would still hold, so it is focused again here.
    /// </summary>
    public static InputElement FocusedTarget(Window window)
    {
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
    public static void Click(Control control, Window window, Point? positionInControl = null, Action? pump = null)
    {
        var point = control.TranslatePoint(positionInControl ?? new Point(control.Bounds.Width / 2, control.Bounds.Height / 2), window)
            ?? throw new InvalidOperationException("The control is not in the window.");
        // Hit testing reads the rendered scene, which trails layout until the next frame: when it does not (yet) land on the
        // requested control, the click goes to the control itself, which is what the click is meant for.
        var source = window.InputHitTest(point) is InputElement hit && (hit == control || control.IsVisualAncestorOf(hit)) ? hit : control;
        var pointer = new Pointer(Pointer.GetNextFreeId(), PointerType.Mouse, true);
        source.RaiseEvent(new PointerEventArgs(InputElement.PointerMovedEvent, source, pointer, window, point, ++_time,
            new(RawInputModifiers.None, PointerUpdateKind.Other), KeyModifiers.None));
        source.RaiseEvent(new PointerPressedEventArgs(source, pointer, window, point, ++_time,
            new(RawInputModifiers.LeftMouseButton, PointerUpdateKind.LeftButtonPressed), KeyModifiers.None, 1));
        (pump ?? (() => Pump(window)))();
        _lastFocusable = window.FocusManager?.GetFocusedElement() as InputElement ??
            source.GetSelfAndVisualAncestors().OfType<InputElement>().FirstOrDefault(element => element.Focusable);
        var release = pointer.Captured as InputElement ?? source;
        release.RaiseEvent(new PointerReleasedEventArgs(release, pointer, window, point, ++_time,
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
    }
}
