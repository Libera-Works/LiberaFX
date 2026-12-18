using Avalonia;
using Avalonia.Controls;
using Avalonia.Media;
using LiberaFx.Converter.Gpu.Fields;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Panels;

namespace LiberaFx.Views.Gpu;

// The GPU particle's Local Field card (top of its Flow): summarizes the bound Local Field slots (up to 4)
// and World-Field-readable Local Field nodes; clicking it opens the Local Field Inspector to pick slots and parameters.
public partial class GpuWorkspaceView
{
    private void AddLocalFieldCard(GpuWorkspaceViewModel vm)
    {
        var text = LocalizationService.Shared;
        var panel = new StackPanel { Spacing = 6 };
        var visible = vm.Graph.VisibleLocalFields(vm.ContainerId);
        var fields = vm.State.Program.Fields ?? [];
        const int maxSlots = 4;

        var header = new Grid { ColumnDefinitions = new ColumnDefinitions("*,Auto"), ColumnSpacing = 8 };
        header.Children.Add(new TextBlock { Text = text.Get("Layers.LocalField"), FontWeight = FontWeight.SemiBold });
        var slotBadge = new TextBlock
        {
            Text = $"{fields.Count} / {maxSlots}"
        };
        slotBadge.Bind(TextBlock.ForegroundProperty, new Avalonia.Markup.Xaml.MarkupExtensions.DynamicResourceExtension("EffectMutedForegroundBrush"));
        Grid.SetColumn(slotBadge, 1);
        header.Children.Add(slotBadge);
        panel.Children.Add(header);

        if (fields.Count == 0)
        {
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
        }
        else
        {
            for (var i = 0; i < fields.Count; i++)
            {
                var field = fields[i];
                var providerLabel = DescribeFieldProvider(vm, visible, field);
                panel.Children.Add(new TextBlock
                {
                    Name = $"LocalFieldSlotSummary_{i}",
                    Text = $"Slot {i + 1}: {field.Name}  ←  {providerLabel}",
                    TextWrapping = TextWrapping.Wrap,
                    MaxWidth = 640
                });
            }
        }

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

    private static string DescribeFieldProvider(
        GpuWorkspaceViewModel vm,
        IReadOnlyList<(LocalFieldScope Scope, LocalFieldEntry Field)> visible,
        FieldDescriptor field)
    {
        if (field.Provider is not { } provider) return "-";
        var text = LocalizationService.Shared;
        var outputLabel = text.Get("Field.Output." + provider.OutputId);
        var match = visible.FirstOrDefault(item => item.Field.Node.Id == provider.ProducerNodeId);
        return match.Field is not null
            ? $"{match.Field.Node.Name} · {outputLabel} ({match.Scope.Name})"
            : outputLabel;
    }
}
