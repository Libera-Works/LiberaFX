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
        }
        finally { window.Close(); }
        RenderViewNames();
        Mcp(LiberaFx.Tests.FinishFixtures.GpuRockets(), null);
        Mcp(LiberaFx.Tests.FinishFixtures.GpuEndlessSparks(), "Sparks");
        // A Particle card that runs on the GPU is a GPU particle here too.
        var burst = WaitForSignalTests.System(3, false);
        Mcp(new([burst with { Parameters = [.. burst.Parameters ?? [], LiberaFx.Tests.FinishFixtures.Parameter(LiberaFx.Models.Graph.RunsOnSetting.ParameterId,
            LiberaFx.Models.Graph.RunsOnSetting.ParameterType, LiberaFx.Models.Graph.RunsOnSetting.Gpu)] }], []), null);
        EndsByItself(LiberaFx.Tests.FinishFixtures.Automatic(), null);
        EndsByItself(new([WaitForSignalTests.System(0, false, rate: 30)], []) { AutoDestroyWhenIdle = true }, "CPU Particle");
        UnboundedGpu(LiberaFx.Tests.FinishFixtures.Automatic(), null);
        UnboundedGpu(LiberaFx.Tests.FinishFixtures.Forever(), "gpu");
        UnboundedGpu(LiberaFx.Tests.FinishFixtures.GpuRockets(), null);
        UnboundedGpu(LiberaFx.Tests.FinishFixtures.GpuEndlessSparks(), "Sparks");
    }

    // #125: the button beside Render View offers the names the project uses, and choosing one is an ordinary edit.
    private static void RenderViewNames()
    {
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        graph.InitializeFromSnapshot(new([], []) { RenderView = "Hud_Top" });
        var pane = new NodePropertiesPaneViewModel(new ActiveGraphProvider(graph));
        var inspector = new NodePropertiesView { DataContext = pane };
        var window = new Window { Width = 400, Height = 750, Content = inspector };
        window.Show();
        try
        {
            Pump(window);
            var box = inspector.FindControl<TextBox>("RootRenderViewBox")!;
            var button = inspector.FindControl<Button>("RootRenderViewNames")!;
            var pending = pane.RenderViewNamesAsync();
            Pump(window);
            var names = pending.GetAwaiter().GetResult();
            if (box.Text != "Hud_Top" || !button.IsEffectivelyVisible || !names.SequenceEqual(["Game", "Hud_Top"]))
                throw new InvalidOperationException("The inspector must offer Game and the effect's own view name: " + string.Join(", ", names));
            var menu = NodePropertiesView.ShowRenderViewNames(button, names, name => pane.RootRenderView = name);
            Pump(window);
            var items = menu.Items.OfType<MenuItem>().ToArray();
            if (items.Length != 2 || items[1].Header is not TextBlock { Text: "Hud_Top" })
                throw new InvalidOperationException("The menu must show each name as it is.");
            items[0].RaiseEvent(new Avalonia.Interactivity.RoutedEventArgs(MenuItem.ClickEvent));
            menu.Hide();
            Pump(window);
            if (graph.RenderView != "Game" || box.Text != "Game" || !graph.History.Undo() || graph.RenderView != "Hud_Top")
                throw new InvalidOperationException("Choosing a name must set the Render View as one undoable edit.");
        }
        finally { window.Close(); }
    }

    // #290: libera_graph_compile_spawnable reports the seconds of the package and names the systems without an end.
    private static void Mcp(LiberaFx.Models.Graph.GraphSnapshot content, string? unbounded)
    {
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        graph.InitializeFromSnapshot(content);
        var pending = LiberaFx.Services.Mcp.LiberaFxMcpTools.CompileSpawnable(new ActiveGraphProvider(graph));
        Dispatcher.UIThread.RunJobs();
        using var result = System.Text.Json.JsonDocument.Parse(pending.GetAwaiter().GetResult());
        var life = result.RootElement.GetProperty("rootGpuLifetime");
        var names = string.Join(",", life.GetProperty("withoutLongestLifetime").EnumerateArray().Select(item => item.GetProperty("name").GetString()));
        var package = LiberaFx.Converter.Cpu.SpawnableGroupPackage.Compile(content).RootGpuLifetime!;
        if (names != (unbounded ?? "") || package.Known != (unbounded is null) || Math.Abs(life.GetProperty("automaticEndSeconds").GetDouble() - package.Seconds) > 1e-9)
            throw new InvalidOperationException($"MCP must report what the package holds ({package}): {life}");
    }

    // #290: GPU particles at the root with no known longest lifetime are named; bounded ones are not.
    private static void UnboundedGpu(LiberaFx.Models.Graph.GraphSnapshot content, string? name)
    {
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        graph.InitializeFromSnapshot(content);
        var inspector = new NodePropertiesView { DataContext = new NodePropertiesPaneViewModel(new ActiveGraphProvider(graph)) };
        var window = new Window { Width = 400, Height = 750, Content = inspector };
        window.Show();
        try
        {
            Pump(window);
            var hint = inspector.FindControl<TextBlock>("RootUnboundedGpuHint")!;
            if (hint.IsVisible != (name is not null) || name is not null && hint.Text?.Contains(name, StringComparison.Ordinal) != true)
                throw new InvalidOperationException($"The inspector must {(name is null ? "not name" : "name")} the GPU particles: {hint.Text}");
        }
        finally { window.Close(); }
    }

    // #393: beside the switch stands whether the effect ends by itself, and what may go on; a click goes there.
    private static void EndsByItself(LiberaFx.Models.Graph.GraphSnapshot content, string? goesOn)
    {
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        graph.InitializeFromSnapshot(content);
        var inspector = new NodePropertiesView { DataContext = new NodePropertiesPaneViewModel(new ActiveGraphProvider(graph)) };
        var window = new Window { Width = 400, Height = 750, Content = inspector };
        window.Show();
        try
        {
            Pump(window);
            var hint = inspector.FindControl<TextBlock>("RootEndHint")!;
            var expected = LiberaFx.Services.Settings.LocalizationService.Shared.Get(goesOn is null ? "Editor.EffectEndsByItself" : "Editor.EffectGoesOn");
            var items = ((NodePropertiesPaneViewModel)inspector.DataContext!).RootGoesOn;
            if (!hint.IsVisible || hint.Text != expected || items.Count != (goesOn is null ? 0 : 1))
                throw new InvalidOperationException($"The inspector must say whether the effect ends by itself: {hint.Text} ({items.Count})");
            if (goesOn is null) return;
            ((NodePropertiesPaneViewModel)inspector.DataContext!).ShowGoesOn(items[0]);
            Pump(window);
            if (graph.InspectorNode?.Id != content.Nodes[0].Id) throw new InvalidOperationException("A click on what goes on selects it.");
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
