using System.Diagnostics;
using Avalonia;
using Avalonia.Controls;
using Avalonia.Input;
using Avalonia.Threading;
using Avalonia.VisualTree;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.ViewModels.Graph;
using LiberaFx.Views.Graph;
using Pointer = Avalonia.Input.Pointer;

namespace LiberaFx.Tests;

/// <summary>The wheel and a drag in a graph: the card follows the pointer at every zoom, and one drag is one undo step.</summary>
internal static class GraphGestureTests
{
    public static void Run()
    {
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        var node = graph.CreateNode(GraphNodeKind.Float, 260, 180);
        var view = new GraphEditorView { DataContext = graph };
        var window = new Window { Content = view, Width = 1280, Height = 850, ShowActivated = false };
        try
        {
            window.Show();
            Frame(window);
            var scroll = view.FindControl<ScrollViewer>("GraphScrollViewer")!;
            foreach (var wheel in new[] { 1, -3 })
            {
                var zoom = view.DebugZoom;
                var over = scroll.TranslatePoint(new Point(220, 150), window)!.Value;
                scroll.RaiseEvent(new PointerWheelEventArgs(scroll, new Pointer(450, PointerType.Mouse, true), window, over, 0,
                    new(RawInputModifiers.None, PointerUpdateKind.Other), KeyModifiers.None, new Vector(0, wheel)));
                Frame(window);
                Check(wheel > 0 ? view.DebugZoom > zoom : view.DebugZoom < zoom, $"The wheel zooms ({zoom} to {view.DebugZoom}).");

                var header = view.GetVisualDescendants().OfType<GraphNodeView>().Single(item => item.DataContext == node).Part<Control>("NodeHeader")!;
                var (start, by) = (header.TranslatePoint(new Point(40, 12), window)!.Value, new Vector(92, 46));
                var (before, step) = (new Point(node.X, node.Y), graph.History.CurrentNodeId);
                var pointer = new Pointer(455, PointerType.Mouse, true);
                header.RaiseEvent(new PointerPressedEventArgs(header, pointer, window, start, 0,
                    new(RawInputModifiers.LeftMouseButton, PointerUpdateKind.LeftButtonPressed), KeyModifiers.None, 1));
                header.RaiseEvent(new PointerEventArgs(InputElement.PointerMovedEvent, header, pointer, window, start + by, 0,
                    new(RawInputModifiers.LeftMouseButton, PointerUpdateKind.Other), KeyModifiers.None));
                Frame(window);
                header.RaiseEvent(new PointerReleasedEventArgs(header, pointer, window, start + by, 1,
                    new(RawInputModifiers.None, PointerUpdateKind.LeftButtonReleased), KeyModifiers.None, MouseButton.Left));
                Frame(window);
                var moved = new Point(node.X, node.Y) - before;
                Check(Math.Abs(moved.X - by.X / view.DebugZoom) < 0.01 && Math.Abs(moved.Y - by.Y / view.DebugZoom) < 0.01,
                    $"The card stays under the pointer at zoom {view.DebugZoom}: it moved {moved}.");
                Check(graph.History.Undo() && graph.History.CurrentNodeId == step, "One drag is one undo step.");
                node = graph.GetNode(node.Id);
                Check(new Point(node.X, node.Y) == before, "Undo takes the card back.");
                Frame(window);
            }
        }
        finally { window.Close(); }
    }

    private static void Frame(Window window)
    {
        var arrived = false;
        window.RequestAnimationFrame(_ => arrived = true);
        var timer = Stopwatch.StartNew();
        while (!arrived && timer.Elapsed < TimeSpan.FromSeconds(3))
        {
            Dispatcher.UIThread.RunJobs();
            Thread.Sleep(2);
        }
        Check(arrived, "The window did not draw.");
        Dispatcher.UIThread.RunJobs();
    }

    private static void Check(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }
}
