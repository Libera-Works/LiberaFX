using Avalonia;
using Avalonia.Controls;
using Avalonia.Media;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Panels;

namespace LiberaFx.Views.Gpu;

// The GPU particle's Local Field card (top of its Flow): lists the Local Fields that this particle can read by
// name; clicking it shows them in the Inspector.
public partial class GpuWorkspaceView
{
    private void AddLocalFieldCard(GpuWorkspaceViewModel vm)
    {
        var text = LocalizationService.Shared;
        var panel = new StackPanel { Spacing = 6 };
        var visible = vm.Graph.VisibleLocalFields(vm.ContainerId);
        panel.Children.Add(new TextBlock { Text = text.Get("Layers.LocalField"), FontWeight = FontWeight.SemiBold });
        var hint = new TextBlock
        {
            Text = visible.Count == 0
                ? text.Get("LocalField.NoneVisible")
                : text.Get("LocalField.ParticleHint"),
            TextWrapping = TextWrapping.Wrap,
            MaxWidth = 640
        };
        hint.Bind(TextBlock.ForegroundProperty, new Avalonia.Markup.Xaml.MarkupExtensions.DynamicResourceExtension("EffectMutedForegroundBrush"));
        panel.Children.Add(hint);

        // #120: Local Field kinds are read by name with the worldField op (the World Field node's GPU form).
        var kindNames = vm.Graph.ReadableFieldNames(vm.ContainerId).Except(vm.Graph.WorldFieldNames(), StringComparer.Ordinal).ToArray();
        if (kindNames.Length > 0)
        {
            var kindsText = new TextBlock
            {
                Name = "LocalFieldKinds",
                Text = text.Get("LocalField.ParticleKinds", string.Join(", ", kindNames.Select(name => "◇ " + name))),
                TextWrapping = TextWrapping.Wrap,
                MaxWidth = 640,
                Margin = new Thickness(0, 2, 0, 0)
            };
            kindsText.Bind(TextBlock.ForegroundProperty, new Avalonia.Markup.Xaml.MarkupExtensions.DynamicResourceExtension("EffectMutedForegroundBrush"));
            panel.Children.Add(kindsText);
        }

        var card = new Border
        {
            Name = "LocalFieldCard",
            Child = panel,
            HorizontalAlignment = Avalonia.Layout.HorizontalAlignment.Stretch,
            Margin = new Thickness(0, 0, 0, 4)
        };
        card.Classes.Add("flow-card");
        card.Classes.Add("clickable");
        if (_selectedLocalFields) card.Classes.Add("selected");
        card.PointerPressed += (_, e) =>
        {
            if (!e.GetCurrentPoint(card).Properties.IsLeftButtonPressed) return;
            _selectedLocalFields = true;
            _selectedConstraints = false;
            _selectedRenderFlow = null;
            _selectedRibbonId = null;
            _selection = null;
            BuildInspector();
            BuildFlow();
            e.Handled = true;
        };
        FlowPanel.Children.Add(card);
    }
}
