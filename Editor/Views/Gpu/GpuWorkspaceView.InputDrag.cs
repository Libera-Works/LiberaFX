using Avalonia;
using Avalonia.Input;
using Avalonia.Controls;
using Avalonia.Interactivity;
using LiberaFx.Views.Graph;

namespace LiberaFx.Views.Gpu;

// Kernel wires can also start at an input: drag from an input pin and drop on a node's output. A press
// that does not move still clicks the pin (selecting the node, or finishing a click-started wire).
public partial class GpuWorkspaceView
{
    private sealed class InputConnectionDrag(NodeVisual target, int input, IPointer pointer, GpuConnectionCurve preview, Point start)
    {
        public readonly NodeVisual Target = target;
        public readonly int Input = input;
        public readonly IPointer Pointer = pointer;
        public readonly GpuConnectionCurve Preview = preview;
        public readonly Point Start = start;
        public Point Latest = start;
        public IReadOnlySet<string> Sources = new HashSet<string>();
    }

    private InputConnectionDrag? _inputConnectionDrag;

    private void AddInputDragHandlers(NodeVisual visual, int input)
    {
        var pin = visual.Inputs[input];
        pin.AddHandler(InputElement.PointerPressedEvent, (_, e) =>
        {
            // A wire started by clicking an output finishes with an ordinary click here.
            if (_wireSource is not null || !e.GetCurrentPoint(pin).Properties.IsLeftButtonPressed || Workspace is not { } workspace)
                return;
            FinishDrag(commit: false);
            CancelConnectionDrag();
            CancelInputConnectionDrag();
            var preview = new GpuConnectionCurve
            {
                Width = NodeCanvas.Width, Height = NodeCanvas.Height,
                Stroke = pin.Foreground, StrokeThickness = 2, StrokeDashArray = new Avalonia.Collections.AvaloniaList<double> { 4, 4 },
                IsHitTestVisible = false, IsVisible = false
            };
            _inputConnectionDrag = new(visual, input, e.Pointer, preview, e.GetPosition(NodeCanvas))
            { Sources = workspace.CompatibleSources(visual.Model.Id, input) };
            NodeCanvas.Children.Insert(1, preview);
            e.Pointer.Capture(pin);
            e.Handled = true;
        }, RoutingStrategies.Tunnel);
        pin.AddHandler(InputElement.PointerMovedEvent, (_, e) =>
        {
            if (_inputConnectionDrag is not { } drag || drag.Target != visual || drag.Input != input || drag.Pointer != e.Pointer) return;
            drag.Latest = e.GetPosition(NodeCanvas);
            if (!Clicked(drag, drag.Latest)) drag.Preview.IsVisible = true;
            ScheduleFrame();
            e.Handled = true;
        }, RoutingStrategies.Tunnel);
        pin.AddHandler(InputElement.PointerReleasedEvent, (_, e) =>
        {
            if (_inputConnectionDrag is not { } drag || drag.Target != visual || drag.Input != input || drag.Pointer != e.Pointer) return;
            var point = e.GetPosition(NodeCanvas);
            var source = FindOutputConnectionSource(drag, point);
            var clicked = Clicked(drag, point);
            CancelInputConnectionDrag();
            if (source is not null && Workspace?.KernelId is { } kernel)
                Run(() => Workspace.Edit(new() { Action = "connect", KernelId = kernel,
                    NodeId = visual.Model.Id, SourceId = source.Model.Id, Input = input }));
            else if (clicked)
                SelectVisualNode(visual.Model.Id);
            e.Handled = true;
        }, RoutingStrategies.Tunnel);
        pin.PointerCaptureLost += (_, _) =>
        {
            if (_inputConnectionDrag is { } drag && drag.Target == visual && drag.Input == input) CancelInputConnectionDrag();
        };
    }

    private static bool Clicked(InputConnectionDrag drag, Point point) =>
        Math.Abs(point.X - drag.Start.X) < 4 && Math.Abs(point.Y - drag.Start.Y) < 4;

    private void CancelInputConnectionDrag()
    {
        if (_inputConnectionDrag is not { } drag) return;
        _inputConnectionDrag = null;
        _connectionFeedback.Dispose();
        NodeCanvas.Children.Remove(drag.Preview);
        drag.Pointer.Capture(null);
    }

    private void UpdateInputConnectionDragFrame()
    {
        if (_inputConnectionDrag is not { } drag) return;
        var source = FindOutputConnectionSource(drag, drag.Latest);
        _connectionFeedback.Show(source?.Output);
        var start = source is not null ? source.CanvasPosition + (Vector)source.OutputAnchor : drag.Latest;
        drag.Preview.SetEndpoints(start, drag.Target.CanvasPosition + (Vector)drag.Target.InputAnchors[drag.Input]);
    }

    private NodeVisual? FindOutputConnectionSource(InputConnectionDrag drag, Point point)
    {
        var root = TopLevel.GetTopLevel(this);
        if (root is null || NodeCanvas.TranslatePoint(point, root) is not { } pointer) return null;
        NodeVisual? best = null;
        var distance = PortSnapFeedback.AcquireRadius;
        foreach (var id in drag.Sources)
        {
            if (!_nodeVisuals.TryGetValue(id, out var visual)) continue;
            var pin = visual.Output;
            if (!pin.IsEffectivelyVisible || pin.TranslatePoint(new Point(pin.Bounds.Width / 2, pin.Bounds.Height / 2), root) is not { } center) continue;
            var next = ((Vector)(center - pointer)).Length;
            if (next <= distance || best is null && ReferenceEquals(pin, _connectionFeedback.Pin) && next <= PortSnapFeedback.ReleaseRadius)
            { best = visual; distance = next; }
        }
        return best;
    }
}
