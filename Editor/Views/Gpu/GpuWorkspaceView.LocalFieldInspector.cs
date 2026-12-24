using Avalonia;
using Avalonia.Controls;
using Avalonia.Media;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Panels;

namespace LiberaFx.Views.Gpu;

public partial class GpuWorkspaceView
{
    private void InspectLocalFields(GpuWorkspaceViewModel vm)
    {
        var text = LocalizationService.Shared;
        SelectionLabel.Text = text.Get("Layers.LocalField");
        WritesSeparator.IsVisible = WritesHeading.IsVisible = WritesPanel.IsVisible = BindingsPanel.IsVisible = false;

        var hintBlock = new TextBlock
        {
            Text = text.Get("LocalField.ParticleHint"),
            TextWrapping = TextWrapping.Wrap
        };
        hintBlock.Bind(TextBlock.ForegroundProperty, new Avalonia.Markup.Xaml.MarkupExtensions.DynamicResourceExtension("EffectMutedForegroundBrush"));
        NodeInspector.Children.Add(hintBlock);

        var kindNames = vm.Graph.ReadableFieldNames(vm.ContainerId).Except(vm.Graph.WorldFieldNames(), StringComparer.Ordinal).ToArray();
        if (kindNames.Length > 0)
        {
            var kindsBlock = new TextBlock
            {
                Text = text.Get("LocalField.ParticleKinds", string.Join(", ", kindNames.Select(name => "◇ " + name))),
                TextWrapping = TextWrapping.Wrap,
                Margin = new Thickness(0, 4, 0, 0)
            };
            kindsBlock.Bind(TextBlock.ForegroundProperty, new Avalonia.Markup.Xaml.MarkupExtensions.DynamicResourceExtension("EffectMutedForegroundBrush"));
            NodeInspector.Children.Add(kindsBlock);
        }
    }
}
