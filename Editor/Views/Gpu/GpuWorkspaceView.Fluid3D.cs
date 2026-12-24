using System.Globalization;
using Avalonia;
using Avalonia.Controls;
using Avalonia.Layout;
using Avalonia.Media;
using LiberaFx.Converter.Gpu;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;
using LiberaFx.ViewModels.Panels;

namespace LiberaFx.Views.Gpu;

// Fluid 3D workspace (docs/design/fluid-3d.md §8): the fixed pass flow and the settings inspector.
// Every edit replaces the whole settings record through "fluid3d-settings".
public partial class GpuWorkspaceView
{
    private void BuildFluid3DSolverSteps(Panel target)
    {
        var settings = Workspace!.State.Fluid3D!;
        var text = LocalizationService.Shared;
        var resources = new StackPanel { Spacing = 5, Name = "Fluid3DResources" };
        resources.Children.Add(new TextBlock { Text = text.Get("Fluid.Resources"), FontWeight = FontWeight.SemiBold });
        foreach (var resource in Fluid3DCompiler.Resources(settings).Concat(Fluid3DCompiler.LightResources(settings)))
            resources.Children.Add(new TextBlock
            {
                Text = $"{resource.Id} · {resource.Format} · {resource.Width} × {resource.Height} × {resource.Depth} · " +
                    $"{resource.Bytes / 1048576.0:0.0} MiB",
                TextWrapping = TextWrapping.Wrap
            });
        target.Children.Add(FluidCard(resources));
        var pressureShown = false;
        foreach (var pass in Fluid3DCompiler.Step(settings))
        {
            if (pass.Pass == Fluid3DPass.Jacobi && pressureShown) continue;
            pressureShown |= pass.Pass == Fluid3DPass.Jacobi;
            target.Children.Add(new TextBlock { Text = "↓", HorizontalAlignment = HorizontalAlignment.Center });
            var panel = new StackPanel { Spacing = 5 };
            panel.Children.Add(new TextBlock
            {
                Text = text.Get("Fluid3D.Pass." + pass.Pass) +
                    (pass.Pass == Fluid3DPass.Jacobi ? $" × {Fluid3DCompiler.JacobiIterations(settings)}" : ""),
                FontWeight = FontWeight.SemiBold
            });
            var reads = string.Join(", ", new[] { pass.Read0, pass.Read1 }.OfType<Fluid3DField>().Distinct());
            var writes = string.Join(", ", new[] { pass.Write0, pass.Write1 }.OfType<Fluid3DField>());
            panel.Children.Add(new TextBlock
            {
                Text = pass.Pass == Fluid3DPass.Jacobi ? "Pressure ↔ PressureScratch · Divergence"
                    : $"{text.Get("Fluid.Reads")} {reads}\n{text.Get("Fluid.Writes")} {writes}",
                TextWrapping = TextWrapping.Wrap
            });
            var card = FluidCard(panel);
            card.Tag = pass.Pass;
            target.Children.Add(card);
        }
        target.Children.Add(FluidCard(new TextBlock
        {
            Text = text.Get("Fluid3D.Renderer." + settings.Model) + "\n" + text.Get("Fluid3D.FieldLayout"),
            TextWrapping = TextWrapping.Wrap
        }));
    }

    private void BuildFluid3DInspector()
    {
        var vm = Workspace!;
        var settings = vm.State.Fluid3D!;
        var text = LocalizationService.Shared;
        SelectionLabel.Text = text.Get("Fluid.Settings");
        NodeInspector.Children.Clear();
        WritesPanel.Children.Clear();
        BindingsPanel.Children.Clear();
        NodeInspector.Children.Add(new TextBlock { Text = text.Get("Fluid.SimulationModel") });
        var model = new ComboBox
        {
            Name = "Fluid3DSimulationModel",
            ItemsSource = Enum.GetValues<Fluid3DModel>().Select(value => text.Get("Fluid3D.Model." + value)).ToArray(),
            SelectedIndex = (int)settings.Model, IsEnabled = !vm.Graph.IsReadOnly
        };
        model.SelectionChanged += (_, _) =>
        {
            if (model.SelectedIndex < 0 || model.SelectedIndex == (int)vm.State.Fluid3D!.Model) return;
            var current = vm.State.Fluid3D!;
            // A model switch loads that model's preset at the current grid, keeping forces and World forces.
            Run(() => Edit(Fluid3DPresets.Create((Fluid3DModel)model.SelectedIndex) with
            {
                Width = current.Width, Height = current.Height, Depth = current.Depth,
                DomainWidth = current.DomainWidth, DomainHeight = current.DomainHeight, DomainDepth = current.DomainDepth,
                Forces = current.Forces, WorldForces = current.WorldForces,
                ExposureCompensation = current.ExposureCompensation, Light = current.Light
            }));
        };
        NodeInspector.Children.Add(model);
        NodeInspector.Children.Add(new TextBlock { Text = text.Get("Fluid3D.ModelHint"), TextWrapping = TextWrapping.Wrap });
        Add("Width", settings.Width, (s, v) => s with { Width = Integer(v) });
        Add("Height", settings.Height, (s, v) => s with { Height = Integer(v) });
        Add("Depth", settings.Depth, (s, v) => s with { Depth = Integer(v) });
        Add("DomainWidth", settings.DomainWidth, (s, v) => s with { DomainWidth = (float)v });
        Add("DomainHeight", settings.DomainHeight, (s, v) => s with { DomainHeight = (float)v });
        Add("DomainDepth", settings.DomainDepth, (s, v) => s with { DomainDepth = (float)v });
        Add("PressureIterations", settings.PressureIterations, (s, v) => s with { PressureIterations = Integer(v) });
        Add("MaximumStep", settings.MaximumStep, (s, v) => s with { MaximumStep = (float)v });
        Add("MaximumSubsteps", settings.MaximumSubsteps, (s, v) => s with { MaximumSubsteps = Integer(v) });
        Add("VelocityDissipation", settings.VelocityDissipation, (s, v) => s with { VelocityDissipation = (float)v });
        if (settings.Model != Fluid3DModel.Water)
        {
            Add("DensityDissipation", settings.DensityDissipation, (s, v) => s with { DensityDissipation = (float)v });
            Add("Buoyancy", settings.Buoyancy, (s, v) => s with { Buoyancy = (float)v });
        }
        if (settings.Model == Fluid3DModel.Water)
        {
            Add("Gravity", settings.Gravity, (s, v) => s with { Gravity = (float)v });
            Add("InitialWaterLevel", settings.InitialWaterLevel, (s, v) => s with { InitialWaterLevel = (float)v });
            Add("MaximumWaterSpeed", settings.MaximumWaterSpeed, (s, v) => s with { MaximumWaterSpeed = (float)v });
        }
        if (settings.Model == Fluid3DModel.Combustion)
        {
            Add("FuelBurnRate", settings.FuelBurnRate, (s, v) => s with { FuelBurnRate = (float)v });
            Add("IgnitionTemperature", settings.IgnitionTemperature, (s, v) => s with { IgnitionTemperature = (float)v });
            Add("HeatYield", settings.HeatYield, (s, v) => s with { HeatYield = (float)v });
            Add("CoolingRate", settings.CoolingRate, (s, v) => s with { CoolingRate = (float)v });
            Add("SourceTemperature", settings.SourceTemperature, (s, v) => s with { SourceTemperature = (float)v });
        }
        Add("Vorticity", settings.Vorticity, (s, v) => s with { Vorticity = (float)v });
        var source = new CheckBox
        {
            Name = "Fluid3DSourceEnabled", Content = text.Get("Fluid.SourceEnabled"), IsChecked = settings.SourceEnabled,
            IsEnabled = !vm.Graph.IsReadOnly
        };
        source.Click += (_, _) => Run(() => Edit(vm.State.Fluid3D! with { SourceEnabled = source.IsChecked == true }));
        NodeInspector.Children.Add(source);
        Add("SourceSeconds", settings.SourceSeconds, (s, v) => s with { SourceSeconds = (float)v });
        Add("SourceX", settings.SourceX, (s, v) => s with { SourceX = (float)v });
        Add("SourceY", settings.SourceY, (s, v) => s with { SourceY = (float)v });
        Add("SourceZ", settings.SourceZ, (s, v) => s with { SourceZ = (float)v });
        Add("SourceRadius", settings.SourceRadius, (s, v) => s with { SourceRadius = (float)v });
        Add("SourceAmount", settings.SourceAmount, (s, v) => s with { SourceAmount = (float)v });
        Add("SourceVelocityX", settings.SourceVelocityX, (s, v) => s with { SourceVelocityX = (float)v });
        Add("SourceVelocityY", settings.SourceVelocityY, (s, v) => s with { SourceVelocityY = (float)v });
        Add("SourceVelocityZ", settings.SourceVelocityZ, (s, v) => s with { SourceVelocityZ = (float)v });
        Add("ColorR", settings.ColorR, (s, v) => s with { ColorR = (float)v });
        Add("ColorG", settings.ColorG, (s, v) => s with { ColorG = (float)v });
        Add("ColorB", settings.ColorB, (s, v) => s with { ColorB = (float)v });
        Add("ColorA", settings.ColorA, (s, v) => s with { ColorA = (float)v });
        Add("Absorption", settings.Absorption, (s, v) => s with { Absorption = (float)v });
        Add("MarchSteps", settings.MarchSteps, (s, v) => s with { MarchSteps = Integer(v) });
        if (settings.Model == Fluid3DModel.Combustion) Add("Emission", settings.Emission, (s, v) => s with { Emission = (float)v });
        if (settings.Model == Fluid3DModel.Water) Add("Foam", settings.Foam, (s, v) => s with { Foam = (float)v });
        if (settings.Model != Fluid3DModel.Water) BuildFluid3DLight(vm);
        Add("ExposureCompensation", settings.ExposureCompensation, (s, v) => s with { ExposureCompensation = (float)v });
        NodeInspector.Children.Add(new TextBlock { Text = text.Get("Fluid.ExposureCompensationHint"), TextWrapping = TextWrapping.Wrap });
        Add("PublishThreshold", settings.PublishThreshold, (s, v) => s with { PublishThreshold = (float)v });
        NodeInspector.Children.Add(new TextBlock { Text = text.Get("Fluid3D.Units"), TextWrapping = TextWrapping.Wrap });
        BuildFluid3DForces(vm);
        BuildFluid3DWorldForces(vm);

        void Add(string id, double value, Func<Fluid3DSettings, double, Fluid3DSettings> update)
        {
            NodeInspector.Children.Add(new TextBlock { Text = text.Get("Fluid3D." + id) });
            var input = new TextBox
            {
                Name = "Fluid3D" + id, Text = ((float)value).ToString("R", CultureInfo.InvariantCulture), IsEnabled = !vm.Graph.IsReadOnly
            };
            var row = new Grid { ColumnDefinitions = new("*,Auto"), ColumnSpacing = 4 };
            Controls.NumberDrag.Enable(input);
            row.Children.Add(input);
            var apply = Button(text.Get("Fluid.Apply"), () => Edit(update(vm.State.Fluid3D!,
                double.Parse(input.Text ?? "", NumberStyles.Float, CultureInfo.InvariantCulture))));
            apply.Name = "ApplyFluid3D" + id;
            apply.IsEnabled = !vm.Graph.IsReadOnly;
            Grid.SetColumn(apply, 1);
            row.Children.Add(apply);
            NodeInspector.Children.Add(row);
        }
    }

    private void Edit(Fluid3DSettings settings) => Workspace!.Edit(new() { Action = "fluid3d-settings", Fluid3D = settings });

    private void BuildFluid3DForces(GpuWorkspaceViewModel vm)
    {
        var text = LocalizationService.Shared;
        NodeInspector.Children.Add(new TextBlock { Text = text.Get("Fluid.Forces"), FontWeight = FontWeight.SemiBold });
        NodeInspector.Children.Add(new TextBlock { Text = text.Get("Fluid3D.ForcesHint"), TextWrapping = TextWrapping.Wrap });
        var forces = vm.State.Fluid3D!.Forces ?? [];
        foreach (var kind in Enum.GetValues<Fluid2DForceKind>())
        {
            var add = Button(text.Get("Fluid.AddForce") + " " + text.Get("Fluid.ForceKind." + kind), () => Edit(vm.State.Fluid3D! with
            {
                Forces = [.. vm.State.Fluid3D!.Forces ?? [], new Fluid3DForceNode
                {
                    Id = Guid.NewGuid(), Kind = kind, Y = kind is Fluid2DForceKind.Acceleration or Fluid2DForceKind.Smoothstep ? 1 : 0
                }]
            }));
            add.IsEnabled = !vm.Graph.IsReadOnly && forces.Count < Fluid3DCompiler.MaximumForceNodes;
            NodeInspector.Children.Add(add);
        }
        for (var index = 0; index < forces.Count; index++)
        {
            var node = forces[index];
            var earlier = forces.Take(index).ToArray();
            var panel = new StackPanel { Spacing = 4 };
            panel.Children.Add(new TextBlock { Text = $"{index + 1}. {text.Get("Fluid.ForceKind." + node.Kind)}", FontWeight = FontWeight.SemiBold });
            ComboBox? inputA = null, inputB = null;
            if (node.Kind is Fluid2DForceKind.Noise or Fluid2DForceKind.CurlNoise or Fluid2DForceKind.Add or Fluid2DForceKind.Multiply or
                Fluid2DForceKind.Sine or Fluid2DForceKind.Smoothstep)
            {
                inputA = Input("InputA", node.InputA);
                if (node.Kind is not (Fluid2DForceKind.Sine or Fluid2DForceKind.Smoothstep)) inputB = Input("InputB", node.InputB);
            }
            var inputs = new Dictionary<string, TextBox>();
            foreach (var (id, value) in new[] { ("X", (double)node.X), ("Y", node.Y), ("Z", node.Z), ("Strength", node.Strength),
                ("Frequency", node.Frequency), ("Seed", node.Seed), ("Octaves", node.Octaves),
                ("Roughness", node.Roughness), ("AnimationSpeed", node.AnimationSpeed) })
            {
                if (node.Kind is Fluid2DForceKind.CellPosition or Fluid2DForceKind.Time or Fluid2DForceKind.Density or Fluid2DForceKind.Temperature) continue;
                if (node.Kind is not (Fluid2DForceKind.Noise or Fluid2DForceKind.CurlNoise) && id is not ("X" or "Y" or "Z" or "Strength")) continue;
                if (node.Kind != Fluid2DForceKind.Acceleration && id == "Z") continue;
                if (node.Kind is not (Fluid2DForceKind.Acceleration or Fluid2DForceKind.Smoothstep) && id is "X" or "Y") continue;
                panel.Children.Add(new TextBlock { Text = text.Get("Fluid.Force." + id) });
                var input = new TextBox { Text = NumberText.Show(value, CultureInfo.InvariantCulture), IsEnabled = !vm.Graph.IsReadOnly };
                Controls.NumberDrag.Enable(input, whole: id is "Seed" or "Octaves");
                inputs[id] = input;
                panel.Children.Add(input);
            }
            var apply = Button(text.Get("Fluid.Apply"), () => Replace(node with
            {
                InputA = Reference(inputA, node.InputA), InputB = Reference(inputB, node.InputB),
                X = Value("X", node.X), Y = Value("Y", node.Y), Z = Value("Z", node.Z), Strength = Value("Strength", node.Strength),
                Frequency = Value("Frequency", node.Frequency), Seed = Integer(Value("Seed", node.Seed)),
                Octaves = Integer(Value("Octaves", node.Octaves)), Roughness = Value("Roughness", node.Roughness),
                AnimationSpeed = Value("AnimationSpeed", node.AnimationSpeed)
            }));
            apply.IsEnabled = !vm.Graph.IsReadOnly;
            panel.Children.Add(apply);
            var remove = Button(text.Get("Fluid.RemoveForce"), () =>
            {
                var rest = (vm.State.Fluid3D!.Forces ?? []).Where(item => item.Id != node.Id).Select(item => item with
                {
                    InputA = item.InputA == node.Id ? null : item.InputA, InputB = item.InputB == node.Id ? null : item.InputB
                }).ToList();
                Edit(vm.State.Fluid3D! with { Forces = rest.Count == 0 ? null : rest });
            });
            remove.IsEnabled = !vm.Graph.IsReadOnly;
            panel.Children.Add(remove);
            NodeInspector.Children.Add(FluidCard(panel));

            ComboBox Input(string label, Guid? reference)
            {
                panel.Children.Add(new TextBlock { Text = text.Get("Fluid.Force." + label) });
                var selector = new ComboBox
                {
                    ItemsSource = new[] { text.Get("Fluid.Force.DefaultInput") }
                        .Concat(earlier.Select((item, i) => $"{i + 1}. {text.Get("Fluid.ForceKind." + item.Kind)}")).ToArray(),
                    SelectedIndex = reference is { } id ? 1 + Array.FindIndex(earlier, item => item.Id == id) : 0,
                    IsEnabled = !vm.Graph.IsReadOnly
                };
                panel.Children.Add(selector);
                return selector;
            }
            Guid? Reference(ComboBox? selector, Guid? fallback) => selector is null ? fallback
                : selector.SelectedIndex > 0 ? earlier[selector.SelectedIndex - 1].Id : null;
            float Value(string id, float fallback) => inputs.TryGetValue(id, out var input)
                ? float.Parse(input.Text ?? "", NumberStyles.Float, CultureInfo.InvariantCulture) : fallback;
        }

        void Replace(Fluid3DForceNode node) => Edit(vm.State.Fluid3D! with
        {
            Forces = (vm.State.Fluid3D!.Forces ?? []).Select(item => item.Id == node.Id ? node : item).ToList()
        });
    }

    // World Field forces (§6.2): a Field of the effect's World Field graph, by name, pushes the fluid.
    private void BuildFluid3DWorldForces(GpuWorkspaceViewModel vm)
    {
        BuildFluidWorldForces(vm, vm.State.Fluid3D!.WorldForces, forces => Edit(vm.State.Fluid3D! with { WorldForces = forces }));
        BindingsPanel.Children.Add(new TextBlock { Text = LocalizationService.Shared.Get("Fluid3D.PublishHint"), TextWrapping = TextWrapping.Wrap, Margin = new(0, 8, 0, 0) });
    }

    // Shared by Fluid 2D and Fluid 3D: up to four World Fields, by name, that push the fluid.
    private void BuildFluidWorldForces(GpuWorkspaceViewModel vm, IReadOnlyList<FluidWorldForce>? current, Action<IReadOnlyList<FluidWorldForce>?> set)
    {
        var text = LocalizationService.Shared;
        BindingsPanel.Children.Add(new TextBlock { Text = text.Get("Fluid3D.WorldForces"), FontWeight = FontWeight.SemiBold });
        BindingsPanel.Children.Add(new TextBlock { Text = text.Get("Fluid3D.WorldForcesHint"), TextWrapping = TextWrapping.Wrap });
        var forces = current ?? [];
        var outputs = Enum.GetValues<FluidWorldForceOutput>();
        for (var index = 0; index < forces.Count; index++)
        {
            var force = forces[index];
            var at = index;
            var panel = new StackPanel { Spacing = 4 };
            var field = new TextBox { Text = force.Field, IsEnabled = !vm.Graph.IsReadOnly };
            var output = new ComboBox
            {
                ItemsSource = outputs.Select(value => text.Get("Fluid3D.WorldForceOutput." + value)).ToArray(),
                SelectedIndex = (int)force.Output, IsEnabled = !vm.Graph.IsReadOnly
            };
            var strength = new TextBox { Text = force.Strength.ToString("R", CultureInfo.InvariantCulture), IsEnabled = !vm.Graph.IsReadOnly };
            panel.Children.Add(new TextBlock { Text = text.Get("Fluid3D.WorldForceField") });
            panel.Children.Add(field);
            panel.Children.Add(new TextBlock { Text = text.Get("Fluid3D.WorldForceOutput") });
            panel.Children.Add(output);
            panel.Children.Add(new TextBlock { Text = text.Get("Fluid.Force.Strength") });
            panel.Children.Add(Controls.NumberDrag.Enable(strength));
            var apply = Button(text.Get("Fluid.Apply"), () => set(forces.Select((item, i) => i != at ? item : new FluidWorldForce
            {
                Field = (field.Text ?? "").Trim(), Output = outputs[Math.Max(output.SelectedIndex, 0)],
                Strength = float.Parse(strength.Text ?? "", NumberStyles.Float, CultureInfo.InvariantCulture)
            }).ToList()));
            var remove = Button(text.Get("Fluid.RemoveForce"), () =>
            {
                var rest = forces.Where((_, i) => i != at).ToList();
                set(rest.Count == 0 ? null : rest);
            });
            apply.IsEnabled = remove.IsEnabled = !vm.Graph.IsReadOnly;
            panel.Children.Add(apply);
            panel.Children.Add(remove);
            BindingsPanel.Children.Add(FluidCard(panel));
        }
        if (vm.Graph.IsReadOnly || forces.Count >= FluidWorldForces.Maximum) return;
        var name = new TextBox { PlaceholderText = text.Get("Fluid3D.WorldForceField") };
        BindingsPanel.Children.Add(name);
        BindingsPanel.Children.Add(Button(text.Get("Fluid3D.AddWorldForce"), () =>
            set([.. forces, new FluidWorldForce { Field = (name.Text ?? "").Trim() }])));
    }
}
