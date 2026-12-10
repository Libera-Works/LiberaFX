using Avalonia;
using Avalonia.Controls;
using Avalonia.Media;
using LiberaGpu.Core.Fields;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Panels;

namespace LiberaFx.Views.Gpu;

// The GPU particle's Local Field card (top of its Flow): every field visible from the
// particle's scope — its own scope's, then its ancestors' — with a check box per field
// output. Checking one adds a field binding (read with Sample Field); unchecking removes it.
public partial class GpuWorkspaceView
{
    private void AddLocalFieldCard(GpuWorkspaceViewModel vm)
    {
        var text = LocalizationService.Shared;
        var panel = new StackPanel { Spacing = 6, Margin = new Thickness(12), Name = "LocalFieldCard" };
        panel.Children.Add(new TextBlock { Text = text.Get("Layers.LocalField"), FontWeight = FontWeight.SemiBold });
        panel.Children.Add(new TextBlock { Text = text.Get("LocalField.ParticleHint"), TextWrapping = TextWrapping.Wrap, MaxWidth = 640 });
        var visible = vm.Graph.VisibleLocalFields(vm.ContainerId);
        var fields = vm.State.Program.Fields ?? [];
        if (visible.Count == 0)
            panel.Children.Add(new TextBlock { Text = text.Get("LocalField.NoneVisible"), TextWrapping = TextWrapping.Wrap,
                Foreground = ThemeSettingsService.EditorBrush("GraphParameter") });
        var editable = !vm.Graph.IsReadOnly;
        foreach (var (scope, entry) in visible)
        {
            var node = entry.Node;
            var outputs = LocalFieldScopes.Outputs(node.Kind);
            panel.Children.Add(new TextBlock
            {
                Text = node.Name + " · " + scope.Name, FontWeight = FontWeight.SemiBold, Margin = new Thickness(0, 4, 0, 0)
            });
            foreach (var output in outputs)
            {
                var bound = fields.FirstOrDefault(field => field.Provider is { } provider &&
                    provider.ProducerNodeId == node.Id && provider.OutputId == output.OutputId);
                var check = new CheckBox
                {
                    Name = $"LocalField_{node.Id:N}_{output.OutputId}",
                    Content = text.Get("Field.Output." + output.OutputId) + (bound is null ? "" : $"  →  {bound.Name}"),
                    IsChecked = bound is not null,
                    IsEnabled = editable
                };
                var target = output;
                var producer = node.Id;
                check.Click += (_, _) => Run(() =>
                {
                    if (bound is not null) vm.Edit(new() { Action = "field-remove", Field = bound });
                    else vm.Edit(new() { Action = "field-add", Field = FieldProviders.Describe(target, producer, UniqueFieldName(target.OutputId)) });
                });
                panel.Children.Add(check);
            }
        }
        // #120: Local Field kinds are read by name with the worldField op (the World Field node's GPU form).
        var kindNames = vm.Graph.ReadableFieldNames(vm.ContainerId).Except(vm.Graph.WorldFieldNames(), StringComparer.Ordinal).ToArray();
        if (kindNames.Length > 0)
            panel.Children.Add(new TextBlock { Name = "LocalFieldKinds", Text = text.Get("LocalField.ParticleKinds", string.Join(", ", kindNames.Select(name => "◇ " + name))),
                TextWrapping = TextWrapping.Wrap, MaxWidth = 640, Margin = new Thickness(0, 4, 0, 0) });
        FlowPanel.Children.Add(new Border
        {
            Child = panel, BorderThickness = new Thickness(1), Margin = new Thickness(0, 0, 0, 4),
            BorderBrush = ThemeSettingsService.EditorBrush("GraphParameter"), CornerRadius = new CornerRadius(6)
        });

        string UniqueFieldName(string outputId)
        {
            var stem = outputId.ToLowerInvariant();
            var taken = fields.Select(field => field.Name).ToHashSet(StringComparer.Ordinal);
            if (!taken.Contains(stem)) return stem;
            for (var i = 2; ; i++)
                if (!taken.Contains(stem + i)) return stem + i;
        }
    }
}
