using Avalonia;
using Avalonia.Controls;
using Avalonia.Threading;
using Avalonia.VisualTree;
using LiberaFx.Models.Commands;
using LiberaFx.ViewModels.Graph;
using LiberaFx.ViewModels.Panels;
using LiberaFx.Views.Controls;
using LiberaFx.Views.Graph;
using LiberaFx.Views.Panels;

// #257: "End automatically when idle" lives in the root inspector (empty-space click), not in a gear flyout.
internal static class RootLifecycleInspectorTests
{
    public static void Run()
    {
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        var pane = new NodePropertiesPaneViewModel(new ActiveGraphProvider(graph));
        var editor = new GraphEditorView { DataContext = graph };
        var inspector = new NodePropertiesView { DataContext = pane };
        var layout = new Grid { ColumnDefinitions = new ColumnDefinitions("*,400") };
        layout.Children.Add(editor);
        Grid.SetColumn(inspector, 1);
        layout.Children.Add(inspector);
        var window = new Window { Width = 1100, Height = 750, Content = layout };
        window.Show();
        try
        {
            Pump(window);
            if (!graph.AutoDestroyWhenIdle) throw new InvalidOperationException("A new effect starts with End automatically when idle ON.");
            var card = inspector.FindControl<Border>("RootLifecycleCard")!;
            var box = inspector.FindControl<CheckBox>("RootAutoDestroyBox")!;
            var hint = inspector.FindControl<TextBlock>("RootLifecycleStaysHint")!;
            if (!pane.ShowRootEffectSettings || !card.IsVisible || box.IsChecked != true || !box.IsEnabled || hint.IsVisible)
                throw new InvalidOperationException("The root inspector did not show the lifecycle card with the flag on.");
            if (editor.GetVisualDescendants().OfType<Button>().Any(button => button.Flyout is Flyout { Content: Panel panel } && panel.Children.OfType<CheckBox>().Any()))
                throw new InvalidOperationException("The Effect settings gear flyout still exists.");
            box.IsChecked = false;
            Pump(window);
            if (graph.AutoDestroyWhenIdle || !hint.IsVisible || !graph.History.Undo() || !graph.AutoDestroyWhenIdle ||
                box.IsChecked != true || hint.IsVisible || !graph.History.Redo() || graph.AutoDestroyWhenIdle || box.IsChecked != false)
                throw new InvalidOperationException("Toggling the lifecycle checkbox did not change the flag with undo and redo.");

            // #290: GPU particles at the root with no known longest lifetime are named; bounded ones are not.
            var unbounded = inspector.FindControl<TextBlock>("RootUnboundedGpuHint")!;
            if (unbounded.IsVisible) throw new InvalidOperationException("An empty effect has no GPU particles to name.");
            graph.InitializeFromSnapshot(LiberaFx.Tests.FinishFixtures.Automatic());
            Pump(window);
            if (unbounded.IsVisible) throw new InvalidOperationException("A bounded GPU burst needs no hint.");
            graph.InitializeFromSnapshot(LiberaFx.Tests.FinishFixtures.Forever());
            Pump(window);
            if (!unbounded.IsVisible || unbounded.Text?.Contains("gpu", StringComparison.Ordinal) != true)
                throw new InvalidOperationException("The inspector does not name GPU particles without a longest lifetime.");
        }
        finally { window.Close(); }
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
