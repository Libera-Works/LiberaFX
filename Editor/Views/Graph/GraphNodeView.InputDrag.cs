using Avalonia;
using Avalonia.Controls;
using Avalonia.Input;
using Avalonia.Interactivity;
using Avalonia.VisualTree;
using LiberaFx.Models.Graph;
using LiberaFx.ViewModels.Graph;

namespace LiberaFx.Views.Graph;

// Wires can also start at an input: drag from an input pin and drop on an output. Connecting nodes with
// many ports then alternates left and right instead of always travelling from outputs. A press that
// does not move still clicks the pin (finishing a click-started connection).
public partial class GraphNodeView
{
    private sealed class InputDrag
    {
        public required Button Pin;
        public required GraphNodeViewModel Node;
        public required string? PortId;
        public required Grid Canvas;
        public required IPointer Pointer;
        public Point Start;
        public bool Moved;
        public int Cards;
        public (Control Pin, GraphNodeViewModel Node, string? PortId)[] Targets = [];
    }

    private InputDrag? _inputDrag;

    private void RegisterInputDrag()
    {
        AddHandler(PointerPressedEvent, OnInputPinPressed, RoutingStrategies.Tunnel);
        AddHandler(PointerMovedEvent, OnInputPinMoved, RoutingStrategies.Tunnel);
        AddHandler(PointerReleasedEvent, OnInputPinReleased, RoutingStrategies.Tunnel);
    }

    private Button? InputPinAt(object? source)
    {
        if (source is not Visual visual) return null;
        foreach (var ancestor in visual.GetSelfAndVisualAncestors())
        {
            if (ancestor is GraphNodeView view) return null;
            if (ancestor is Button { Tag: GraphInputPortDefinition or "InputPort" } pin &&
                ReferenceEquals(pin.FindAncestorOfType<GraphNodeView>(), this))
                return pin;
        }
        return null;
    }

    private void OnInputPinPressed(object? sender, PointerPressedEventArgs e)
    {
        if (DataContext is not GraphNodeViewModel node || InputPinAt(e.Source) is not { } pin ||
            !e.GetCurrentPoint(pin).Properties.IsLeftButtonPressed || node.Workspace.IsReadOnly ||
            this.FindAncestorOfType<GraphEditorView>()?.FindControl<Grid>("GraphCanvas") is not { } canvas)
            return;
        var portId = (pin.Tag as GraphInputPortDefinition)?.Id;
        if (e.KeyModifiers.HasFlag(KeyModifiers.Alt))
        {
            // Alt+click an input removes its wires, like Alt+click on an output.
            var matches = node.Workspace.Connections
                .Where(c => c.Target == node && (portId is null || c.TargetPortId == portId)).ToArray();
            if (matches.Length > 0)
                node.Workspace.RunAuthoringAction(() =>
                {
                    foreach (var connection in matches) node.Workspace.DisconnectConnection(connection);
                });
            e.Handled = true;
            return;
        }
        // A connection started by clicking an output finishes with an ordinary click here.
        if (node.Workspace.PendingOutputNode is not null) return;
        UpdatePortAnchors();
        _inputDrag = new InputDrag
        {
            Pin = pin, Node = node, PortId = portId, Canvas = canvas, Pointer = e.Pointer, Start = e.GetPosition(canvas)
        };
        pin.PointerCaptureLost += OnInputPinCaptureLost;
        e.Pointer.Capture(pin);
        e.Handled = true;
    }

    // #358: a reroute is one dot for both of its pins. While nothing goes into it, a pull to the left is a wire to its input.
    private bool PullFromRerouteInput(GraphNodeViewModel node, Grid canvas, PointerEventArgs e)
    {
        if (!node.IsReroute || node.Workspace.IsReadOnly || node.Workspace.Connections.Any(wire => wire.Target == node) ||
            this.GetVisualDescendants().OfType<Button>().FirstOrDefault(button => button.Tag is GraphInputPortDefinition) is not { } pin) return false;
        var start = _connectionStart;
        e.Pointer.Capture(pin); // the pull from the output ends here (OnOutputPointerCaptureLost)
        _inputDrag = new InputDrag { Pin = pin, Node = node, PortId = (pin.Tag as GraphInputPortDefinition)?.Id, Canvas = canvas, Pointer = e.Pointer, Start = start };
        pin.PointerCaptureLost += OnInputPinCaptureLost;
        OnInputPinMoved(this, e);
        return true;
    }

    private void OnInputPinMoved(object? sender, PointerEventArgs e)
    {
        if (_inputDrag is not { } drag || drag.Pointer != e.Pointer) return;
        var position = e.GetPosition(drag.Canvas);
        var editor = this.FindAncestorOfType<GraphEditorView>();
        if (!drag.Moved && (Math.Abs(position.X - drag.Start.X) >= 5 || Math.Abs(position.Y - drag.Start.Y) >= 5))
        {
            drag.Moved = true;
            drag.Targets = FindOutputTargets(drag);
            drag.Node.Workspace.BeginReverseConnection(drag.Node, drag.PortId);
        }
        else if (drag.Moved && drag.Cards != CardsOf(drag.Canvas)) drag.Targets = FindOutputTargets(drag);
        if (drag.Moved)
        {
            var target = FindOutputAt(drag, position);
            _connectionFeedback.Show(target?.Pin);
            if (target is { } snap &&
                snap.Pin.TranslatePoint(new Point(snap.Pin.Bounds.Width / 2, snap.Pin.Bounds.Height / 2), drag.Canvas) is { } anchor)
                position = anchor;
            drag.Node.Workspace.PreviewConnection(editor?.ToGraphPoint(position) ?? position);
            editor?.ShowInteractionWires(drag.Node.Workspace, [], pending: true);
        }
        e.Handled = true;
    }

    private void OnInputPinReleased(object? sender, PointerReleasedEventArgs e)
    {
        if (_inputDrag is not { } drag || drag.Pointer != e.Pointer) return;
        var target = drag.Moved ? FindOutputAt(drag, e.GetPosition(drag.Canvas)) : null;
        EndInputDrag(drag);
        e.Pointer.Capture(null);
        var workspace = drag.Node.Workspace;
        if (!drag.Moved)
        {
            if (drag.PortId is { } portId) workspace.RunAuthoringAction(() => workspace.CompleteConnection(drag.Node, portId));
            else drag.Node.SelectInputPortCommand.Execute(null);
        }
        else if (target is { } output)
        {
            workspace.RunAuthoringAction(() => workspace.CompleteReverseConnection(output.Node, output.PortId));
        }
        else
        {
            workspace.CancelConnection();
        }
        e.Handled = true;
    }

    private void OnInputPinCaptureLost(object? sender, PointerCaptureLostEventArgs e)
    {
        if (_inputDrag is not { } drag) return;
        EndInputDrag(drag);
        if (drag.Moved) drag.Node.Workspace.CancelConnection();
    }

    private void EndInputDrag(InputDrag drag)
    {
        _inputDrag = null;
        drag.Pin.PointerCaptureLost -= OnInputPinCaptureLost;
        this.FindAncestorOfType<GraphEditorView>()?.ClearInteractionWires();
        _connectionFeedback.Dispose();
    }

    private (Control Pin, GraphNodeViewModel Node, string? PortId)[] FindOutputTargets(InputDrag drag)
    {
        var workspace = drag.Node.Workspace;
        drag.Cards = CardsOf(drag.Canvas);
        return drag.Canvas.GetVisualDescendants().OfType<Control>()
            .Where(pin => pin.Tag is GraphOutputPortDefinition or "OutputPort" && pin.IsEffectivelyVisible &&
                pin.FindAncestorOfType<GraphEditorView>()?.DataContext == workspace)
            .Select(pin => (Pin: pin, Node: pin.FindAncestorOfType<GraphNodeView>()?.DataContext as GraphNodeViewModel,
                PortId: (pin.Tag as GraphOutputPortDefinition)?.Id))
            .Where(item => item.Node is not null && workspace.CanConnectNodes(item.Node, drag.Node, out _, drag.PortId,
                item.PortId, replaceExisting: true, allowAutoConversion: true))
            .Select(item => (item.Pin, item.Node!, item.PortId)).ToArray();
    }

    private (Control Pin, GraphNodeViewModel Node, string? PortId)? FindOutputAt(InputDrag drag, Point position)
    {
        var root = TopLevel.GetTopLevel(drag.Canvas);
        if (root is null || drag.Canvas.TranslatePoint(position, root) is not { } pointer) return null;
        (Control Pin, GraphNodeViewModel Node, string? PortId)? best = null;
        var distance = PortSnapFeedback.AcquireRadius;
        foreach (var candidate in drag.Targets)
        {
            if (!candidate.Pin.IsEffectivelyVisible || candidate.Pin.TranslatePoint(
                    new Point(candidate.Pin.Bounds.Width / 2, candidate.Pin.Bounds.Height / 2), root) is not { } center) continue;
            var next = ((Vector)(center - pointer)).Length;
            var current = ReferenceEquals(candidate.Pin, _connectionFeedback.Pin);
            if (next <= distance || best is null && current && next <= PortSnapFeedback.ReleaseRadius)
            {
                best = candidate;
                distance = next;
            }
        }
        return best;
    }
}
