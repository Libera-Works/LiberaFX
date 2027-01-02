using System.Globalization;
using Avalonia;
using Avalonia.Controls;
using Avalonia.Input;
using Avalonia.Layout;
using Avalonia.Media;
using Avalonia.LogicalTree;
using Avalonia.VisualTree;
using LiberaFx.Converter.Gpu;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Panels;
using LiberaFx.Views.Controls;

namespace LiberaFx.Views.Gpu;

// The Fluid Flow screen of a Fluid 2D / Fluid 3D node: what an artist sets, in order
// (grid → source → forces → outputs → display). The solver's compute passes stay
// available under a collapsed "Solver steps" section; storage is unchanged.
public partial class FluidWorkspaceView
{
    private bool _fluidSolverStepsExpanded;

    private void BuildFluidOverview(FluidWorkspaceViewModel vm)
    {
        var text = LocalizationService.Shared;
        var volume = vm.State.Fluid3D;
        var plane = vm.State.Fluid2D;
        FlowPanel.Children.Clear();
        FlowPanel.Children.Add(new TextBlock
        {
            Name = "FluidFlowTitle", FontSize = 20, FontWeight = FontWeight.SemiBold,
            Text = volume is not null ? text.Get("Fluid3D.Model." + volume.Model) : text.Get("Fluid.Model." + plane!.Model)
        }.Explained(text.Get("Fluid.Flow.Hint")));

        string domain, source, forces;
        string prefix = volume is not null ? "Fluid3D" : "Fluid";
        if (volume is not null)
        {
            domain = text.Get("Fluid.Flow.Domain3D", volume.Width, volume.Height, volume.Depth,
                Number(volume.DomainWidth), Number(volume.DomainHeight), Number(volume.DomainDepth),
                Number(volume.MaximumStep), volume.MaximumSubsteps);
            source = volume.SourceEnabled
                ? text.Get("Fluid.Flow.Source3D", Number(volume.SourceX), Number(volume.SourceY), Number(volume.SourceZ),
                    Number(volume.SourceRadius), Number(volume.SourceAmount))
                : text.Get("Fluid.Flow.SourceOff");
            if (volume.Still) source = text.Get("Fluid.Flow.Still");
            forces = ForceText(volume.Forces?.Count ?? 0);
        }
        else
        {
            domain = text.Get("Fluid.Flow.Domain2D", plane!.Width, plane.Height, Number(plane.DomainWidth), Number(plane.DomainHeight),
                Number(plane.MaximumStep), plane.MaximumSubsteps);
            source = plane.SourceEnabled
                ? text.Get("Fluid.Flow.Source2D", Number(plane.SourceX), Number(plane.SourceY), Number(plane.SourceRadius), Number(plane.SourceDensity))
                : text.Get("Fluid.Flow.SourceOff");
            if (plane.SourceEnabled && plane.SourceRing > 0) source += "\n" + text.Get("Fluid.Flow.Ring", Number(plane.SourceRing));
            if (plane.DrainStrength > 0)
                source += "\n" + text.Get("Fluid.Flow.Drain", Number(plane.DrainX ?? .5f), Number(plane.DrainY ?? .5f), Number(plane.DrainRadius ?? .1f));
            forces = ForceText(plane.Forces?.Count ?? 0);
        }
        AddCard("Domain", "1. " + text.Get("Fluid.Flow.DomainTitle"), domain, prefix + "Width");
        AddCard("Source", "2. " + text.Get("Fluid.Flow.SourceTitle"), source, prefix + "SourceEnabled");
        AddCard("Forces", "3. " + text.Get("Fluid.Flow.ForcesTitle"), forces + "\n" + text.Get("Fluid.PushedByHint"),
            text.Get("Fluid.Forces"));
        var outputs = GpuWorldFields.Fluid.Select(output => "· " + text.Get("Field.Output." + output));
        AddCard("Outputs", "4. " + text.Get("Fluid.Flow.OutputsTitle"),
            string.Join("\n", outputs) + "\n" + text.Get("Fluid.Flow.OutputsHint"), null);
        var consumers = vm.State.GeneratedConsumers?.Count ?? 0;
        var renderer = volume is not null ? text.Get("Fluid3D.Renderer." + volume.Model) : text.Get("Fluid.Renderer." + plane!.Model);
        AddCard("Display", "5. " + text.Get("Fluid.Flow.DisplayTitle"),
            renderer + "\n" + (consumers == 0 ? text.Get("Fluid.Flow.NoConsumers") : text.Get("Fluid.Flow.Consumers", consumers)),
            volume is not null ? prefix + "ColorR" : text.Get("Fluid.DrawConsumers")); // a 3D fluid has no materials that read it: its colour, light and exposure

        var steps = new StackPanel { Spacing = 6 };
        steps.Children.Add(new TextBlock { Text = text.Get("Fluid.Summary"), TextWrapping = TextWrapping.Wrap, MaxWidth = 640 });
        if (volume is not null) BuildFluid3DSolverSteps(steps);
        else BuildFluidSolverSteps(steps);
        var solver = new Expander
        {
            Name = "FluidSolverSteps", Header = text.Get("Fluid.Flow.SolverSteps"), IsExpanded = _fluidSolverStepsExpanded,
            Content = steps, Margin = new Thickness(0, 8, 0, 0), HorizontalAlignment = HorizontalAlignment.Stretch
        };
        solver.PropertyChanged += (_, e) =>
        {
            if (e.Property == Expander.IsExpandedProperty) _fluidSolverStepsExpanded = solver.IsExpanded;
        };
        FlowPanel.Children.Add(solver);

        string ForceText(int count) => count == 0 ? text.Get("Fluid.Flow.NoForces") : text.Get("Fluid.Flow.ForceCount", count);

        void AddCard(string id, string title, string summary, string? inspectorTarget)
        {
            var panel = new StackPanel { Spacing = 6 };
            panel.Children.Add(new TextBlock { Text = title, FontWeight = FontWeight.SemiBold, FontSize = 15 });
            panel.Children.Add(new TextBlock { Text = summary, TextWrapping = TextWrapping.Wrap });
            if (inspectorTarget is not null)
            {
                var edit = Button(text.Get("Fluid.Flow.EditSettings"), () => RevealFluidSetting(inspectorTarget));
                edit.Name = "FluidCard" + id + "Edit";
                edit.HorizontalAlignment = HorizontalAlignment.Left;
                panel.Children.Add(edit);
            }
            if (FlowPanel.Children.Count > 2)
                FlowPanel.Children.Add(new TextBlock { Text = "↓", HorizontalAlignment = HorizontalAlignment.Center });
            var card = FluidCard(panel);
            card.Name = "FluidCard" + id;
            card.Cursor = inspectorTarget is null ? Cursor.Default : new Cursor(StandardCursorType.Hand);
            if (inspectorTarget is not null)
                card.PointerPressed += (_, e) =>
                {
                    if (e.Source is Visual source && source.GetSelfAndVisualAncestors().OfType<Avalonia.Controls.Button>().Any()) return;
                    RevealFluidSetting(inspectorTarget);
                    e.Handled = true;
                };
            FlowPanel.Children.Add(card);
        }
    }

    // Scrolls the Inspector to a setting: a control's Name, or a section heading's text. It then stands at the top, so that what follows it can be seen too.
    private void RevealFluidSetting(string target)
    {
        var control = NodeInspector.GetLogicalDescendants().Concat(BindingsPanel.GetLogicalDescendants()).OfType<Control>()
            .FirstOrDefault(item => item.Name == target || item is TextBlock block && block.Text == target);
        if (control is null) return;
        control.BringIntoView();
        var row = control.GetSelfAndLogicalAncestors().OfType<Control>().First(item => item.Parent is null || item.Parent == NodeInspector || item.Parent == BindingsPanel);
        if (InspectorHost.Content is Visual settings && row.TranslatePoint(default, settings) is { } place)
            InspectorHost.Offset = InspectorHost.Offset.WithY(place.Y);
        if (control is TextBox or CheckBox) control.Focus();
    }

    private static string Number(double value) => ((float)value).ToString("0.###", CultureInfo.InvariantCulture);
}
