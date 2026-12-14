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

    /// <summary>Moves onto, presses and releases the left button at a point of the control, routed from the control the hit test finds there.</summary>
    public static void Click(Control control, Window window, Point? positionInControl = null, Action? pump = null)
    {
        var point = control.TranslatePoint(positionInControl ?? new Point(control.Bounds.Width / 2, control.Bounds.Height / 2), window)
            ?? throw new InvalidOperationException("The control is not in the window.");
        var source = window.InputHitTest(point) as InputElement ?? control;
        var pointer = new Pointer(Pointer.GetNextFreeId(), PointerType.Mouse, true);
        source.RaiseEvent(new PointerEventArgs(InputElement.PointerMovedEvent, source, pointer, window, point, ++_time,
            new(RawInputModifiers.None, PointerUpdateKind.Other), KeyModifiers.None));
        source.RaiseEvent(new PointerPressedEventArgs(source, pointer, window, point, ++_time,
            new(RawInputModifiers.LeftMouseButton, PointerUpdateKind.LeftButtonPressed), KeyModifiers.None, 1));
        (pump ?? (() => Pump(window)))();
        var release = pointer.Captured as InputElement ?? source;
        release.RaiseEvent(new PointerReleasedEventArgs(release, pointer, window, point, ++_time,
            new(RawInputModifiers.None, PointerUpdateKind.LeftButtonReleased), KeyModifiers.None, MouseButton.Left));
        (pump ?? (() => Pump(window)))();
    }

    /// <summary>Types text into the element that has keyboard focus, as the platform text input would.</summary>
    public static void TypeText(Window window, string text)
    {
        var focused = window.FocusManager?.GetFocusedElement() as InputElement
            ?? throw new InvalidOperationException("No element has keyboard focus to type into.");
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
