using System.Runtime.InteropServices;
using Avalonia;
using Avalonia.Automation;
using Avalonia.Automation.Peers;
using Avalonia.Automation.Provider;
using Avalonia.Controls;
using Avalonia.Input;
using Avalonia.Input;
using Avalonia.Threading;
using Avalonia.VisualTree;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Compilation;
using LiberaFx.Services.Mcp;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;
using LiberaFx.ViewModels.Main;
using LiberaFx.Views.Graph;

internal static class InlineGroupInterfaceTests
{
    public static void Run()
    {
        var main = new MainViewModel();
        var root = main.ActiveDocument!.Workspace;
        root.EnterLayer(GraphLayer.Effect); // A document opens on the root overview cards.
        var group = root.CreateNode(GraphNodeKind.GraphGroup, 40, 40);
        var groupId = group.Id;
        var rootNodeIds = root.Nodes.Select(node => node.Id).ToHashSet();
        var editor = new GraphEditorView { DataContext = root };
        var window = new Window
        {
            Title = "LIBERA FX isolated inline verification",
            Width = 1200, Height = 850, Content = editor
        };
        try
        {
            window.Show();
            Pump(window);
            Invoke("Inline.Toggle");
            Pump(window);
            Require(root.GetNode(groupId).IsInlineExpanded, "The bound expand action did not run.");
            var resizeName = LocalizationService.Shared.Get("Inline.Resize");
            var grip = editor.GetVisualDescendants().OfType<Border>().Single(control =>
                control.IsEffectivelyVisible && AutomationProperties.GetName(control) == resizeName);
            var initialWidth = root.GetNode(groupId).InlineWidth;
            var initialHeight = root.GetNode(groupId).InlineHeight;
            Drag(grip, window, new Point(grip.Bounds.Width / 2, grip.Bounds.Height / 2), new Vector(88, 52));
            Require(root.GetNode(groupId).InlineWidth > initialWidth &&
                root.GetNode(groupId).InlineHeight > initialHeight, "The visible resize grip did not resize the group.");
            main.UndoCommand.Execute(null);
            Pump(window);
            Require(root.GetNode(groupId).InlineWidth == initialWidth &&
                root.GetNode(groupId).InlineHeight == initialHeight, "Undo did not restore the inline canvas size.");
            var inline = editor.GetVisualDescendants().OfType<GraphEditorView>()
                .Single(view => view.DataContext is GraphWorkspaceViewModel { IsInlineWorkspace: true });
            var child = (GraphWorkspaceViewModel)inline.DataContext!;
            var scalar = child.CreateNode(GraphNodeKind.Float, 80, 80);
            var scalarId = scalar.Id;
            child.SetSelection([]);
            root.SelectNode(root.GetNode(groupId));
            root.ActivateEditingWorkspace();
            Pump(window);
            var nodeView = inline.GetVisualDescendants().OfType<GraphNodeView>()
                .Single(view => ReferenceEquals(view.DataContext, scalar));
            Click(nodeView, window);
            Require(ReferenceEquals(main.ActiveGraphProvider.Graph, child) &&
                child.SelectedNode?.Id == scalarId && ReferenceEquals(editor.DataContext, root),
                "Real child input did not select its own workspace while retaining the parent canvas.");
            var edit = LiberaFxMcpTools.CreateNode(main.ActiveGraphProvider, "Float", 150, 100);
            var deadline = System.Diagnostics.Stopwatch.StartNew();
            while (!edit.IsCompleted && deadline.Elapsed < TimeSpan.FromSeconds(5))
            {
                Pump(window);
            }
            edit.WaitAsync(TimeSpan.Zero).GetAwaiter().GetResult();
            Require(child.Nodes.Count == 2 && rootNodeIds.SetEquals(root.Nodes.Select(node => node.Id)),
                "MCP creation did not edit the focused inline canvas exclusively.");
            main.UndoCommand.Execute(null);
            Pump(window);
            Require(child.Nodes.Single().Id == scalarId, "Shared Undo did not remove the MCP edit.");
            nodeView = editor.GetVisualDescendants().OfType<GraphNodeView>()
                .Single(view => view.DataContext is GraphNodeViewModel node && node.Id == scalarId);
            Click(nodeView, window);
            PressKey(window, Key.Delete);
            Pump(window);
            Require(child.Nodes.Count == 0 && rootNodeIds.SetEquals(root.Nodes.Select(node => node.Id)),
                "Delete from the focused inline canvas affected its parent or did not execute.");
            main.UndoCommand.Execute(null);
            Pump(window);
            Require(child.Nodes.Single().Id == scalarId, "Shared Undo did not restore the visible inline node.");
            Invoke("Inline.Maximize");
            Pump(window);
            Require(root.GraphPath.SequenceEqual([groupId]) && root.Nodes.Single().Id == scalarId,
                "The bound maximize action did not navigate to the child.");
            root.NavigateToGraph(0);
            Pump(window);
            Invoke("Inline.Toggle");
            Pump(window);
            Require(!root.GetNode(groupId).IsInlineExpanded &&
                !editor.GetVisualDescendants().OfType<GraphEditorView>().Any(view => view.IsEffectivelyVisible),
                "The bound collapse action left the child canvas visible.");
        }
        finally
        {
            window.Close();
            main.DisposeStorageFiles();
        }

        void Invoke(string key)
        {
            var name = LocalizationService.Shared.Get(key);
            var button = editor.GetVisualDescendants().OfType<Button>()
                .Single(control => control.IsEffectivelyVisible && AutomationProperties.GetName(control) == name);
            new ButtonAutomationPeer(button).GetProvider<IInvokeProvider>()!.Invoke();
        }
    }

    private static void Pump(Window window)
    {
        var frame = new DispatcherFrame();
        using var timer = DispatcherTimer.RunOnce(() => frame.Continue = false, TimeSpan.FromMilliseconds(150));
        Dispatcher.UIThread.PushFrame(frame);
        window.UpdateLayout();
    }

    private static void Click(Control control, Window window)
        => Drag(control, window, new Point(Math.Min(90, control.Bounds.Width / 2), 16), default);

    private static void Drag(Control control, Window window, Point start, Vector delta)
    {
        // Input hit testing reads the rendered scene, which trails layout until the next frame is committed.
        // A canvas rebuilt by Undo can be laid out but not yet rendered; a click sent then lands on what was
        // drawn before. Wait until the press point reaches the control itself.
        var target = control.TranslatePoint(start, window)!.Value;
        var waited = System.Diagnostics.Stopwatch.StartNew();
        while (window.InputHitTest(target) is not Visual hit || !(hit == control || control.IsVisualAncestorOf(hit)))
        {
            Require(waited.Elapsed < TimeSpan.FromSeconds(5), "The control never became the hit target of its press point.");
            Pump(window);
        }
        // In-process Avalonia pointer events, routed from the control the hit test found: no OS cursor, focus or
        // window message is involved, so another window or the user's mouse cannot disturb the run.
        var pointer = new Pointer(Pointer.GetNextFreeId(), PointerType.Mouse, true);
        var source = (InputElement)window.InputHitTest(target)!;
        var end = target + delta;
        source.RaiseEvent(new PointerEventArgs(InputElement.PointerMovedEvent, source, pointer, window, target, 1,
            new(RawInputModifiers.None, PointerUpdateKind.Other), KeyModifiers.None));
        source.RaiseEvent(new PointerPressedEventArgs(source, pointer, window, target, 2,
            new(RawInputModifiers.LeftMouseButton, PointerUpdateKind.LeftButtonPressed), KeyModifiers.None, 1));
        Pump(window);
        if (delta != default)
        {
            var moveSource = pointer.Captured as InputElement ?? source;
            moveSource.RaiseEvent(new PointerEventArgs(InputElement.PointerMovedEvent, moveSource, pointer, window, end, 3,
                new(RawInputModifiers.LeftMouseButton, PointerUpdateKind.Other), KeyModifiers.None));
            Pump(window);
        }
        var releaseSource = pointer.Captured as InputElement ?? source;
        releaseSource.RaiseEvent(new PointerReleasedEventArgs(releaseSource, pointer, window, end, 4,
            new(RawInputModifiers.None, PointerUpdateKind.LeftButtonReleased), KeyModifiers.None, MouseButton.Left));
        Pump(window);
    }

    private static void PressKey(Window window, Key key)
    {
        var focused = (InputElement?)window.FocusManager?.GetFocusedElement() ?? window;
        focused.RaiseEvent(new KeyEventArgs { RoutedEvent = InputElement.KeyDownEvent, Key = key, Source = focused });
        focused.RaiseEvent(new KeyEventArgs { RoutedEvent = InputElement.KeyUpEvent, Key = key, Source = focused });
    }

    private static void Require(bool condition, string message)
    { if (!condition) throw new InvalidOperationException(message); }
}
