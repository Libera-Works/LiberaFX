using System.Reflection;
using Avalonia;
using Avalonia.Controls;
using Avalonia.Input;
using Avalonia.Threading;
using Avalonia.VisualTree;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Compilation;
using LiberaFx.ViewModels.Graph;
using LiberaFx.Views.Graph;

internal static class ConnectionSnapTests
{
    public static void Run()
    {
        foreach (var zoom in new[] { 1d, .25d })
        {
            var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
            var source = graph.CreateNode(new("Transform"), 80, 80);
            var target = graph.CreateNode(new("CpuParticle"), 560, 80);
            var view = new GraphEditorView { DataContext = graph };
            var window = new Window { Width = 1100, Height = 650, Content = view };
            window.Show();
            try
            {
                window.UpdateLayout(); Dispatcher.UIThread.RunJobs();
                typeof(GraphEditorView).GetMethod("SetZoom", BindingFlags.Instance | BindingFlags.NonPublic)!
                    .Invoke(view, [zoom, new Point(0, 0)]);
                window.UpdateLayout(); Dispatcher.UIThread.RunJobs();
                var sourceView = view.GetVisualDescendants().OfType<GraphNodeView>().Single(node => node.DataContext == source);
                var targetView = view.GetVisualDescendants().OfType<GraphNodeView>().Single(node => node.DataContext == target);
                var output = sourceView.GetVisualDescendants().OfType<Control>().Single(control =>
                    control.Tag is GraphOutputPortDefinition { Id: "value" });
                var input = targetView.GetVisualDescendants().OfType<Button>().Single(button =>
                    button.Tag is GraphInputPortDefinition { Id: "emitterMatrix" });
                var start = output.TranslatePoint(new Point(output.Bounds.Width / 2, output.Bounds.Height / 2), window)!.Value;
                var end = input.TranslatePoint(new Point(input.Bounds.Width / 2, input.Bounds.Height / 2), window)!.Value;
                var near = end + new Vector(-18, 0);
                var pointer = new Avalonia.Input.Pointer(201, PointerType.Mouse, true);
                var before = graph.History.CurrentNodeId;
                output.RaiseEvent(new PointerPressedEventArgs(output, pointer, window, start, 0,
                    new(RawInputModifiers.LeftMouseButton, PointerUpdateKind.LeftButtonPressed), KeyModifiers.None, 1));
                output.RaiseEvent(new PointerEventArgs(InputElement.PointerMovedEvent, output, pointer, window, near, 1,
                    new(RawInputModifiers.LeftMouseButton, PointerUpdateKind.Other), KeyModifiers.None));
                Dispatcher.UIThread.RunJobs();
                if (!input.Classes.Contains("connection-target") || graph.History.CurrentNodeId != before)
                    throw new InvalidOperationException($"Compatible input must highlight without editing at {zoom:P0} zoom.");
                output.RaiseEvent(new PointerReleasedEventArgs(output, pointer, window, near, 2,
                    new(RawInputModifiers.None, PointerUpdateKind.LeftButtonReleased), KeyModifiers.None, MouseButton.Left));
                if (graph.Connections.SingleOrDefault() is not { TargetPortId: "emitterMatrix" } ||
                    input.Classes.Contains("connection-target") || pointer.Captured is not null)
                    throw new InvalidOperationException($"Release near the pin must connect and clear feedback at {zoom:P0} zoom.");
                graph.History.Undo();
                if (graph.Connections.Count != 0 || graph.History.CurrentNodeId != before)
                    throw new InvalidOperationException("A snapped connection must use exactly one undo step.");

                // Reverse: drag from the input and drop near the output. Undo rebuilt the node views.
                window.UpdateLayout(); Dispatcher.UIThread.RunJobs();
                sourceView = view.GetVisualDescendants().OfType<GraphNodeView>().Single(node => node.DataContext is GraphNodeViewModel { Id: var id } && id == source.Id);
                targetView = view.GetVisualDescendants().OfType<GraphNodeView>().Single(node => node.DataContext is GraphNodeViewModel { Id: var id } && id == target.Id);
                source = (GraphNodeViewModel)sourceView.DataContext!;
                target = (GraphNodeViewModel)targetView.DataContext!;
                output = sourceView.GetVisualDescendants().OfType<Control>().Single(control =>
                    control.Tag is GraphOutputPortDefinition { Id: "value" });
                input = targetView.GetVisualDescendants().OfType<Button>().Single(button =>
                    button.Tag is GraphInputPortDefinition { Id: "emitterMatrix" });
                var nearOutput = start + new Vector(18, 0);
                var reverse = new Avalonia.Input.Pointer(202, PointerType.Mouse, true);
                input.RaiseEvent(new PointerPressedEventArgs(input, reverse, window, end, 3,
                    new(RawInputModifiers.LeftMouseButton, PointerUpdateKind.LeftButtonPressed), KeyModifiers.None, 1));
                input.RaiseEvent(new PointerEventArgs(InputElement.PointerMovedEvent, input, reverse, window, nearOutput, 4,
                    new(RawInputModifiers.LeftMouseButton, PointerUpdateKind.Other), KeyModifiers.None));
                Dispatcher.UIThread.RunJobs();
                if (!output.Classes.Contains("connection-target") || graph.PendingInputNode != target || graph.History.CurrentNodeId != before)
                    throw new InvalidOperationException($"Dragging from an input must highlight the compatible output at {zoom:P0} zoom.");
                input.RaiseEvent(new PointerReleasedEventArgs(input, reverse, window, nearOutput, 5,
                    new(RawInputModifiers.None, PointerUpdateKind.LeftButtonReleased), KeyModifiers.None, MouseButton.Left));
                if (graph.Connections.SingleOrDefault() is not { Source: var connectedSource, TargetPortId: "emitterMatrix" } ||
                    connectedSource != source || output.Classes.Contains("connection-target") || reverse.Captured is not null ||
                    graph.PendingInputNode is not null)
                    throw new InvalidOperationException($"Release near an output must connect from the input at {zoom:P0} zoom.");
                graph.History.Undo();
                if (graph.Connections.Count != 0 || graph.History.CurrentNodeId != before)
                    throw new InvalidOperationException("A connection dragged from an input must use exactly one undo step.");
                // Dropped on empty canvas: nothing changes.
                input.RaiseEvent(new PointerPressedEventArgs(input, reverse, window, end, 6,
                    new(RawInputModifiers.LeftMouseButton, PointerUpdateKind.LeftButtonPressed), KeyModifiers.None, 1));
                input.RaiseEvent(new PointerEventArgs(InputElement.PointerMovedEvent, input, reverse, window, end + new Vector(-150, 200), 7,
                    new(RawInputModifiers.LeftMouseButton, PointerUpdateKind.Other), KeyModifiers.None));
                input.RaiseEvent(new PointerReleasedEventArgs(input, reverse, window, end + new Vector(-150, 200), 8,
                    new(RawInputModifiers.None, PointerUpdateKind.LeftButtonReleased), KeyModifiers.None, MouseButton.Left));
                if (graph.Connections.Count != 0 || graph.PendingInputNode is not null || graph.ConnectionPreviewPoint is not null ||
                    graph.History.CurrentNodeId != before)
                    throw new InvalidOperationException("An input drag dropped on empty canvas must cancel.");
            }
            finally { window.Close(); }
        }
        Console.WriteLine("Connection snap (from outputs and from inputs) at 100% and 25% zoom passed.");
    }
}
