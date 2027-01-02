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
        VerifyLight();
        VerifyDrain();
        VerifyFill();
        VerifySource(GpuParticleEditorService.CreateFluid, "Fluid", state => state with { Fluid2D = Converter.Gpu.Fluid2DPresets.Create(Converter.Gpu.Fluid2DModel.FreeSurface) with { SourceEnabled = true, SourceVelocityX = 5 } },
            state => state.Fluid2D!.SourceSetsSpeed);
        VerifySource(GpuParticleEditorService.CreateFluid3D, "Fluid3D", state => state with { Fluid3D = Converter.Gpu.Fluid3DPresets.Create(Converter.Gpu.Fluid3DModel.Water, 16) with { SourceVelocityX = 5 } },
            state => state.Fluid3D!.SourceSetsSpeed);
    }

    // #565: the speed of the source is shown while the source sets one; a speed above the limit of the water is told.
    private static void VerifySource(Func<GraphWorkspaceViewModel, double, double, GraphNodeViewModel> create, string prefix, Func<GpuEditorState, GpuEditorState> fast, Func<GpuEditorState, bool> sets)
    {
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        var node = create(graph, 80, 80);
        var view = new FluidWorkspaceView();
        view.Open(graph, node.Id);
        var window = WithInspector(view);
        window.Show();
        try
        {
            Pump(window);
            bool Shown(string name) => Find<StackPanel>(view, "NodeInspector").GetLogicalDescendants().OfType<Control>().Any(control => control.Name == name);
            Require(Shown(prefix + "SourceVelocityY") && !Shown("FluidSourceTooFast"), prefix + ": a new source has a speed, and it is no faster than it can be.");
            Find<CheckBox>(view, prefix + "SourceSetsSpeed").IsChecked = false;
            Find<CheckBox>(view, prefix + "SourceSetsSpeed").RaiseEvent(new(Button.ClickEvent));
            Pump(window);
            Require(!Shown(prefix + "SourceVelocityY") && !sets(GpuParticleEditorService.ReadState(graph.GetNode(node.Id))), prefix + ": a source that only pours has no speed to set.");
        }
        finally
        {
            window.Close();
        }
        var state = fast(GpuParticleEditorService.ReadState(graph.GetNode(node.Id)));
        FluidEditing.Apply(graph, node.Id, [state.Fluid3D is { } volume ? new() { Action = "fluid3d-settings", Fluid3D = volume } : new() { Action = "fluid-settings", Fluid2D = state.Fluid2D }], requireValid: true);
        view = new FluidWorkspaceView();
        view.Open(graph, node.Id);
        Require(Find<StackPanel>(view, "NodeInspector").GetLogicalDescendants().OfType<TextBlock>().Any(text => text.Name == "FluidSourceTooFast"), prefix + ": water cannot be as fast as this source; the card says so.");
    }

    // #346: the place and the size of the drain are shown while there is one.
    private static void VerifyDrain()
    {
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        var node = GpuParticleEditorService.CreateFluid(graph, 80, 80);
        HashSet<string?> Shown()
        {
            var view = new FluidWorkspaceView();
            view.Open(graph, node.Id);
            return Find<StackPanel>(view, "NodeInspector").GetLogicalDescendants().OfType<TextBox>().Select(box => box.Name).ToHashSet();
        }
        string[] place = ["FluidDrainX", "FluidDrainY", "FluidDrainRadius"];
        var names = Shown();
        Require(names.Contains("FluidSourceRing") && names.Contains("FluidDrainStrength") && !names.Overlaps(place), "A fluid without a drain shows only its strength.");
        FluidEditing.Apply(graph, node.Id, [new() { Action = "fluid-settings", Fluid2D = GpuParticleEditorService.ReadState(node).Fluid2D! with { DrainStrength = 4 } }], requireValid: true);
        Require(Shown().IsSupersetOf(place), "A fluid with a drain shows where it is.");
    }

    // #528: smoke has the numbers of its shape, and the size of the noise while there is noise; water has none of them.
    private static void VerifyFill()
    {
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        var node = GpuParticleEditorService.CreateFluid3D(graph, 80, 80);
        HashSet<string?> Shown(Func<Converter.Gpu.Fluid3DSettings, Converter.Gpu.Fluid3DSettings> change)
        {
            FluidEditing.Apply(graph, node.Id, [new() { Action = "fluid3d-settings", Fluid3D = change(GpuParticleEditorService.ReadState(node).Fluid3D!) }], requireValid: true);
            var view = new FluidWorkspaceView();
            view.Open(graph, node.Id);
            return Find<StackPanel>(view, "NodeInspector").GetLogicalDescendants().OfType<Control>().Select(control => control.Name).Where(name => name is "Fluid3DStill" || name?.StartsWith("Fluid3DFill") == true).ToHashSet();
        }
        Require(Shown(settings => settings with { Model = Converter.Gpu.Fluid3DModel.Smoke }).SetEquals(["Fluid3DStill", "Fluid3DFillAmount", "Fluid3DFillErosion"]), "Smoke has the numbers of its shape.");
        Require(Shown(settings => settings with { FillErosion = .5f }).Contains("Fluid3DFillErosionSize"), "Noise has a size.");
        Require(Shown(_ => Converter.Gpu.Fluid3DPresets.Create(Converter.Gpu.Fluid3DModel.Water, 16)).Count == 0, "Water takes no shape.");
    }

    // #349: one choice while the fluid is not lit; then the shadow's colour and strength, the rest folded away.
    private static void VerifyLight()
    {
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        var node = GpuParticleEditorService.CreateFluid3D(graph, 80, 80);
        var view = new FluidWorkspaceView();
        view.Open(graph, node.Id);
        var window = WithInspector(view);
        window.Show();
        try
        {
            Pump(window);
            HashSet<string?> Names() => Find<StackPanel>(view, "NodeInspector").GetLogicalDescendants().OfType<Control>().Select(control => control.Name)
                .Where(name => name?.StartsWith("Fluid3DLight", StringComparison.Ordinal) == true).ToHashSet();
            Require(Names().SetEquals(["Fluid3DLightSource"]), "A fluid that is not lit shows only the choice of the light.");
            Find<ComboBox>(view, "Fluid3DLightSource").SelectedIndex = 1;
            Pump(window);
            Require(Names().IsSupersetOf(["Fluid3DLightSource", "Fluid3DLightShadowColor", "Fluid3DLightShadowStrength", "Fluid3DLightMore"]) &&
                !Find<Expander>(view, "Fluid3DLightMore").IsExpanded, "A lit fluid shows the shadow; everything else is folded away. Shown: " +
                string.Join(", ", Names()));
            Find<Expander>(view, "Fluid3DLightMore").IsExpanded = true;
            Pump(window);
            var effects = Find<CheckBox>(view, "Fluid3DLightEffects");
            Require(effects.IsChecked == true, "Light Renderers light a lit fluid from the start.");
            effects.IsChecked = false;
            effects.RaiseEvent(new Avalonia.Interactivity.RoutedEventArgs(Button.ClickEvent));
            Pump(window);
            Require(GpuParticleEditorService.ReadState(node).Fluid3D!.Light is { EffectLights: false, Source: not Converter.Gpu.Fluid3DLightSource.None }, "The switch for Light Renderers goes into the settings.");
        }
        finally
        {
            window.Close();
        }
    }

    // Hosts the workspace's Inspector beside it, as the editor's Inspector pane does.
    private static Window WithInspector(FluidWorkspaceView view)
    {
        var inspectorPane = new ContentControl { Content = view.FindControl<ScrollViewer>("InspectorHost") };
        var layout = new Grid { ColumnDefinitions = new("*,360") };
        Grid.SetColumn(inspectorPane, 1);
        layout.Children.Add(view);
        layout.Children.Add(inspectorPane);
        return new Window { Width = 1440, Height = 840, Content = layout };
    }

    private static void Verify(Func<GraphWorkspaceViewModel, double, double, GraphNodeViewModel> create,
        string model, string width, string source)
    {
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        var node = create(graph, 80, 80);
        var view = new FluidWorkspaceView();
        view.Open(graph, node.Id);
        var window = WithInspector(view);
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
            foreach (var id in new[] { "Forces", "Display" })
            {
                var host = (ScrollViewer)window.GetLogicalDescendants().OfType<ScrollViewer>().First(item => item.Name == "InspectorHost");
                foreach (var start in new[] { 0, host.ScrollBarMaximum.Y })
                {
                    host.Offset = new(0, start);
                    Pump(window);
                    Invoke(Find<Button>(view, "FluidCard" + id + "Edit"));
                    Pump(window);
                    var first = FirstSetting(view, id);
                    var top = first.TranslatePoint(default, host)!.Value.Y;
                    // At the top, or as near to it as the end of the settings allows.
                    var atEnd = host.Offset.Y >= host.ScrollBarMaximum.Y - 1;
                    Require(top >= -1 && (top <= 40 || atEnd && top < host.Viewport.Height), $"{model}: Show settings on the {id} card shows its first settings: {(first as TextBlock)?.Text ?? first.Name} stands at {top:0} of {host.Viewport.Height:0}, scrolled {host.Offset.Y:0} of {host.ScrollBarMaximum.Y:0}.");
                }
            }
        }
        finally
        {
            window.Close();
        }
    }

    private static Control FirstSetting(FluidWorkspaceView view, string card)
    {
        if (card == "Display" && view.FindControl<StackPanel>("NodeInspector")!.GetLogicalDescendants().OfType<TextBox>().FirstOrDefault(box => box.Name == "Fluid3DColorR") is { } color) return color;
        var text = LiberaFx.Services.Settings.LocalizationService.Shared;
        var name = text.Get(card == "Forces" ? "Fluid.Forces" : "Fluid.DrawConsumers");
        return new[] { "NodeInspector", "BindingsPanel" }.SelectMany(panel => view.FindControl<StackPanel>(panel)!.GetLogicalDescendants())
            .OfType<TextBlock>().First(block => block.Text == name);
    }

    private static bool HasSettings(FluidWorkspaceView view, string model, string width)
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

    private static T Find<T>(FluidWorkspaceView view, string name) where T : Control =>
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
