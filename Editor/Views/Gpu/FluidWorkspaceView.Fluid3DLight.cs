using LiberaFx.Models.Appearance;
using LiberaFx.ViewModels.Graph;
using System.Globalization;
using Avalonia;
using Avalonia.Controls;
using Avalonia.Layout;
using Avalonia.Media;
using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Panels;
using LiberaFx.Views.Controls;
using LiberaFx.Views.Windows;

namespace LiberaFx.Views.Gpu;

// The light on smoke and fire in the Fluid 3D inspector (docs/design/fluid-3d-light.md, 5): the choice of the light, the
// colour and strength of the shadow; everything else is folded away, as its start values are meant to be left alone.
public partial class FluidWorkspaceView
{
    private bool _fluid3DLightMoreExpanded;

    private void BuildFluid3DLight(FluidWorkspaceViewModel vm)
    {
        var text = LocalizationService.Shared;
        var settings = vm.State.Fluid3D!;
        var light = settings.Light ?? new Fluid3DLight();
        Panel target = NodeInspector;
        target.Children.Add(new TextBlock { Text = text.Get("Fluid3D.Light"), FontWeight = FontWeight.SemiBold });
        Choice("LightSource", (int)light.Source, Enum.GetNames<Fluid3DLightSource>(), (l, i) => l with { Source = (Fluid3DLightSource)i });
        if (light.Source == Fluid3DLightSource.None) return;
        Colour("LightShadowColor", light.ShadowR, light.ShadowG, light.ShadowB, (l, c) => l with { ShadowR = (float)c.R, ShadowG = (float)c.G, ShadowB = (float)c.B });
        Number("LightShadowStrength", light.ShadowStrength, (l, v) => l with { ShadowStrength = v });

        var more = new StackPanel { Spacing = 5 };
        var expander = new Expander
        {
            Name = "Fluid3DLightMore", Header = text.Get("Fluid3D.LightMore"), Content = more, IsExpanded = _fluid3DLightMoreExpanded,
            HorizontalAlignment = HorizontalAlignment.Stretch
        };
        expander.PropertyChanged += (_, e) =>
        {
            if (e.Property == Expander.IsExpandedProperty) _fluid3DLightMoreExpanded = expander.IsExpanded;
        };
        target.Children.Add(expander);
        target = more;
        var others = new CheckBox { Name = "Fluid3DLightEffects", Content = text.Get("Fluid3D.LightEffects"), IsChecked = light.EffectLights, IsEnabled = !vm.Graph.IsReadOnly };
        others.Click += (_, _) => Run(() => Change(l => l with { EffectLights = others.IsChecked == true }));
        target.Children.Add(others.Explained(text.Get("Fluid3D.LightEffectsHint")));
        Number("LightThrough", light.Through, (l, v) => l with { Through = v });
        if (settings.Model == Fluid3DModel.Combustion)
        {
            Number("LightFireStrength", light.FireStrength, (l, v) => l with { FireStrength = v });
            Number("LightFireReach", light.FireReach, (l, v) => l with { FireReach = v });
            Colour("LightSmokeColor", light.SmokeR, light.SmokeG, light.SmokeB, (l, c) => l with { SmokeR = (float)c.R, SmokeG = (float)c.G, SmokeB = (float)c.B });
        }
        Choice("LightDetail", (int)light.Detail, Enum.GetNames<Fluid3DLightDetail>(), (l, i) => l with { Detail = (Fluid3DLightDetail)i });
        target.Children.Add(new TextBlock
        {
            Text = text.Get(light.Source == Fluid3DLightSource.Own ? "Fluid3D.LightOwnHint" : "Fluid3D.LightFallbackHint"),
            TextWrapping = TextWrapping.Wrap
        });
        Colour("LightColor", light.ColorR, light.ColorG, light.ColorB, (l, c) => l with { ColorR = (float)c.R, ColorG = (float)c.G, ColorB = (float)c.B });
        Number("LightStrength", light.Strength, (l, v) => l with { Strength = v });
        Colour("LightAmbient", light.AmbientR, light.AmbientG, light.AmbientB, (l, c) => l with { AmbientR = (float)c.R, AmbientG = (float)c.G, AmbientB = (float)c.B });
        Number("LightDirectionX", light.DirectionX, (l, v) => l with { DirectionX = v });
        Number("LightDirectionY", light.DirectionY, (l, v) => l with { DirectionY = v });
        Number("LightDirectionZ", light.DirectionZ, (l, v) => l with { DirectionZ = v });

        void Change(Func<Fluid3DLight, Fluid3DLight> update) =>
            Edit(vm.State.Fluid3D! with { Light = update(vm.State.Fluid3D!.Light ?? new Fluid3DLight()) });

        void Choice(string id, int value, string[] names, Func<Fluid3DLight, int, Fluid3DLight> update)
        {
            var box = new ComboBox
            {
                Name = "Fluid3D" + id, ItemsSource = names.Select(name => text.Get($"Fluid3D.{id}.{name}")).ToArray(), SelectedIndex = value,
                IsEnabled = !vm.Graph.IsReadOnly
            };
            box.SelectionChanged += (_, _) =>
            {
                if (box.SelectedIndex >= 0 && box.SelectedIndex != value) Run(() => Change(l => update(l, box.SelectedIndex)));
            };
            target.Children.Add(id == "LightSource" ? box : ParameterRow.For("Fluid3D." + id, box));
        }

        void Number(string id, float value, Func<Fluid3DLight, float, Fluid3DLight> update)
        {
            var input = new TextBox
            {
                Name = "Fluid3D" + id, Text = NumberText.Show(value, CultureInfo.InvariantCulture), IsEnabled = !vm.Graph.IsReadOnly
            };
            NumberDrag.Enable(input);
            var apply = Button(text.Get("Fluid.Apply"),
                () => Change(l => update(l, float.Parse(input.Text ?? "", NumberStyles.Float, CultureInfo.InvariantCulture))));
            apply.Name = "ApplyFluid3D" + id;
            apply.IsEnabled = !vm.Graph.IsReadOnly;
            target.Children.Add(ParameterRow.For("Fluid3D." + id, input, apply));
        }

        // The settings hold 0 to 1; a brighter choice is cut off there.
        void Colour(string id, float r, float g, float b, Func<Fluid3DLight, RgbaColor, Fluid3DLight> update)
        {
            var color = new RgbaColor(r, g, b, 1);
            var button = new Button
            {
                Name = "Fluid3D" + id, HorizontalAlignment = HorizontalAlignment.Stretch, IsEnabled = !vm.Graph.IsReadOnly, MinHeight = InputSize.Height, Padding = new Thickness(6, 0),
                Content = new Border
                {
                    Width = 48, Height = 12, Child = new ColorSwatch { Color = color.Preview }, BorderBrush = Brushes.Gray,
                    BorderThickness = new Thickness(1), HorizontalAlignment = HorizontalAlignment.Left
                }
            };
            button.Click += async (_, _) =>
            {
                if (TopLevel.GetTopLevel(button) is not Window owner) return;
                if (await new ColorEditorWindow(color).ShowDialog<RgbaColor?>(owner) is { } chosen)
                    Run(() => Change(l => update(l, new RgbaColor(Part(chosen.R), Part(chosen.G), Part(chosen.B), 1))));
            };
            target.Children.Add(ParameterRow.For("Fluid3D." + id, button));
        }

        static double Part(double value) => Math.Clamp(value, 0, 1);
    }
}
