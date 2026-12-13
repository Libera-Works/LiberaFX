using Avalonia;
using Avalonia.Automation.Peers;
using Avalonia.Automation.Provider;
using Avalonia.Controls;
using Avalonia.Input;
using Avalonia.LogicalTree;
using Avalonia.Threading;
using LiberaFx.Models.Commands;
using LiberaFx.Services.Gpu;
using LiberaFx.ViewModels.Graph;
using LiberaFx.Views.Gpu;

namespace LiberaFx.Tests;

// Inside a Fluid 2D / Fluid 3D graph the Inspector always shows the fluid settings: clicking the
// Fluid Flow canvas or a card must not clear it, and each card's Show settings reveals its setting.
internal static class FluidInspectorRoutingTests
{
    public static void Run()
    {
        Verify(GpuParticleEditorService.CreateFluid, "FluidSimulationModel", "FluidWidth", "FluidSourceEnabled");
        Verify(GpuParticleEditorService.CreateFluid3D, "Fluid3DSimulationModel", "Fluid3DWidth", "Fluid3DSourceEnabled");
    }

    private static void Verify(Func<GraphWorkspaceViewModel, double, double, GraphNodeViewModel> create,
        string model, string width, string source)
    {
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        var node = create(graph, 80, 80);
        var view = new GpuWorkspaceView();
        view.Open(graph, node.Id);
        // Host the workspace's Inspector beside it, as the editor's Inspector pane does.
        var inspectorPane = new ContentControl { Content = view.FindControl<ScrollViewer>("GpuInspectorHost") };
        var layout = new Grid { ColumnDefinitions = new("*,360") };
        Grid.SetColumn(inspectorPane, 1);
        layout.Children.Add(view);
        layout.Children.Add(inspectorPane);
        var window = new Window { Width = 1440, Height = 840, Content = layout };
        window.Show();
        try
        {
            Pump(window);
            Require(HasSettings(view, model, width), $"{model}: entering a fluid graph shows its settings in the Inspector.");

            var canvas = Find<ScrollViewer>(view, "FlowScroll");
            Press(window, canvas, 1);
            Pump(window);
            Require(HasSettings(view, model, width),
                $"{model}: clicking the Fluid Flow canvas keeps the fluid settings in the Inspector.");

            var card = Find<Border>(view, "FluidCardForces");
            var handled = Press(window, card, 2);
            Pump(window);
            Require(handled && HasSettings(view, model, width),
                $"{model}: clicking a Fluid Flow card keeps the fluid settings in the Inspector.");

            foreach (var (id, target) in new[] { ("Domain", width), ("Source", source) })
            {
                Invoke(Find<Button>(view, "FluidCard" + id + "Edit"));
                Pump(window);
                Require(HasSettings(view, model, width),
                    $"{model}: Show settings on the {id} card keeps the fluid settings in the Inspector.");
                var revealed = Find<Control>(view, target);
                Require(revealed.IsFocused, $"{model}: Show settings on the {id} card reveals {target}.");
            }
        }
        finally
        {
            window.Close();
        }
    }

    private static bool HasSettings(GpuWorkspaceView view, string model, string width)
    {
        var inspector = Find<StackPanel>(view, "NodeInspector");
        var names = inspector.GetLogicalDescendants().OfType<Control>().Select(control => control.Name).ToHashSet();
        return names.Contains(model) && names.Contains(width);
    }

    private static bool Press(Window window, Control target, ulong timestamp)
    {
        var pointer = new Pointer(Pointer.GetNextFreeId(), PointerType.Mouse, true);
        var position = target.TranslatePoint(new Point(4, 4), window) ?? default;
        var args = new PointerPressedEventArgs(target, pointer, window, position, timestamp,
            new(RawInputModifiers.LeftMouseButton, PointerUpdateKind.LeftButtonPressed), KeyModifiers.None, 1);
        target.RaiseEvent(args);
        target.RaiseEvent(new PointerReleasedEventArgs(target, pointer, window, position, timestamp + 1,
            new(RawInputModifiers.None, PointerUpdateKind.LeftButtonReleased), KeyModifiers.None, MouseButton.Left));
        return args.Handled;
    }

    private static T Find<T>(GpuWorkspaceView view, string name) where T : Control =>
        view.FindControl<T>(name) ??
        view.GetLogicalDescendants().Concat(view.FindControl<StackPanel>("NodeInspector")!.GetLogicalDescendants())
            .OfType<T>().FirstOrDefault(control => control.Name == name)
        ?? throw new InvalidOperationException($"Missing {typeof(T).Name} {name}.");

    private static void Pump(Window window)
    {
        Dispatcher.UIThread.RunJobs();
        window.UpdateLayout();
        Dispatcher.UIThread.RunJobs();
    }

    private static void Invoke(Button button) =>
        new ButtonAutomationPeer(button).GetProvider<IInvokeProvider>()!.Invoke();

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }
}
