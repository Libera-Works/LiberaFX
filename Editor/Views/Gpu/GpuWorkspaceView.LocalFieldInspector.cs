using Avalonia;
using Avalonia.Controls;
using Avalonia.Controls.Templates;
using Avalonia.Input;
using Avalonia.Media;
using LiberaFx.Converter.Gpu.Fields;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Panels;

namespace LiberaFx.Views.Gpu;

public partial class GpuWorkspaceView
{
    private sealed record LocalFieldOption(string Label, Guid ProducerNodeId, string OutputId, FieldProviderOutput? Output)
    {
        public override string ToString() => Label;
    }

    private void InspectLocalFields(GpuWorkspaceViewModel vm)
    {
        var text = LocalizationService.Shared;
        SelectionLabel.Text = text.Get("Layers.LocalField");
        WritesSeparator.IsVisible = WritesHeading.IsVisible = WritesPanel.IsVisible = BindingsPanel.IsVisible = false;

        var visible = vm.Graph.VisibleLocalFields(vm.ContainerId);
        var fields = vm.State.Program.Fields ?? [];
        var editable = !vm.Graph.IsReadOnly;
        const int maxSlots = 4;

        var options = new List<LocalFieldOption> { new("(None)", Guid.Empty, "", null) };
        foreach (var (scope, entry) in visible)
        {
            foreach (var output in LocalFieldScopes.Outputs(entry.Node.Kind))
            {
                var label = $"{entry.Node.Name} · {text.Get("Field.Output." + output.OutputId)} ({scope.Name})";
                options.Add(new(label, entry.Node.Id, output.OutputId, output));
            }
        }

        var hintBlock = new TextBlock
        {
            Text = text.Get("LocalField.ParticleHint"),
            TextWrapping = TextWrapping.Wrap
        };
        hintBlock.Bind(TextBlock.ForegroundProperty, new Avalonia.Markup.Xaml.MarkupExtensions.DynamicResourceExtension("EffectMutedForegroundBrush"));
        NodeInspector.Children.Add(hintBlock);

        string UniqueFieldName(string outputId, Guid? excludeId = null)
        {
            var stem = outputId.ToLowerInvariant();
            var taken = fields.Where(f => f.Id != excludeId).Select(f => f.Name).ToHashSet(StringComparer.Ordinal);
            if (!taken.Contains(stem)) return stem;
            for (var n = 2; ; n++)
                if (!taken.Contains(stem + n)) return stem + n;
        }

        for (var i = 0; i < maxSlots; i++)
        {
            var bound = i < fields.Count ? fields[i] : null;
            var slotPanel = new StackPanel { Spacing = 6 };
            slotPanel.Children.Add(new TextBlock
            {
                Text = $"Slot {i + 1}",
                FontWeight = FontWeight.SemiBold
            });

            var selected = bound?.Provider is { } bp
                ? options.FirstOrDefault(o => o.ProducerNodeId == bp.ProducerNodeId && o.OutputId == bp.OutputId) ?? options[0]
                : options[0];

            var updating = false;
            var sourceBox = new ComboBox
            {
                Name = $"LocalFieldSlotPicker_{i}",
                ItemsSource = options,
                SelectedItem = selected,
                IsEnabled = editable,
                HorizontalAlignment = Avalonia.Layout.HorizontalAlignment.Stretch
            };
            sourceBox.SelectionChanged += (_, _) =>
            {
                if (updating || sourceBox.SelectedItem is not LocalFieldOption next) return;
                updating = true;
                try
                {
                    if (next.Output is null)
                    {
                        if (bound is not null)
                            Run(() => vm.Edit(new() { Action = "field-remove", Field = bound }));
                    }
                    else if (bound is null)
                    {
                        var created = FieldProviders.Describe(next.Output, next.ProducerNodeId, UniqueFieldName(next.OutputId));
                        Run(() => vm.Edit(new() { Action = "field-add", Field = created }));
                    }
                    else if (bound.Provider?.ProducerNodeId != next.ProducerNodeId || bound.Provider?.OutputId != next.OutputId)
                    {
                        var oldStem = bound.Provider?.OutputId.ToLowerInvariant() ?? "";
                        var keepName = !string.IsNullOrEmpty(oldStem) && !bound.Name.StartsWith(oldStem, StringComparison.Ordinal);
                        var nextName = keepName ? bound.Name : UniqueFieldName(next.OutputId, bound.Id);
                        var updated = bound with
                        {
                            Name = nextName,
                            Semantic = next.Output.Semantic,
                            ValueType = next.Output.ValueType,
                            Unit = next.Output.Unit,
                            Backend = next.Output.Backend,
                            Provider = new(next.ProducerNodeId, next.OutputId)
                        };
                        Run(() => vm.Edit(new() { Action = "field-update", Field = updated }));
                    }
                }
                finally { updating = false; }
            };
            slotPanel.Children.Add(sourceBox);

            if (bound is not null)
            {
                var nameRow = new Grid { ColumnDefinitions = new ColumnDefinitions("90,*"), ColumnSpacing = 6 };
                nameRow.Children.Add(new TextBlock { Text = text.Get("Editor.Name"), VerticalAlignment = Avalonia.Layout.VerticalAlignment.Center });
                var nameBox = new TextBox
                {
                    Name = $"LocalFieldSlotName_{i}",
                    Text = bound.Name,
                    IsEnabled = editable
                };
                void CommitName()
                {
                    var next = (nameBox.Text ?? "").Trim();
                    if (string.IsNullOrEmpty(next) || next == bound.Name) { nameBox.Text = bound.Name; return; }
                    if (fields.Any(f => f.Id != bound.Id && string.Equals(f.Name, next, StringComparison.Ordinal)))
                    {
                        nameBox.Text = bound.Name;
                        return;
                    }
                    Run(() => vm.Edit(new() { Action = "field-update", Field = bound with { Name = next } }));
                }
                nameBox.LostFocus += (_, _) => CommitName();
                nameBox.KeyDown += (_, e) => { if (e.Key == Key.Enter) { CommitName(); e.Handled = true; } };
                Grid.SetColumn(nameBox, 1);
                nameRow.Children.Add(nameBox);
                slotPanel.Children.Add(nameRow);

                var samplingRow = new Grid { ColumnDefinitions = new ColumnDefinitions("90,*"), ColumnSpacing = 6 };
                samplingRow.Children.Add(new TextBlock { Text = text.Get("Field.SamplingLabel"), VerticalAlignment = Avalonia.Layout.VerticalAlignment.Center });
                var samplingBox = new ComboBox
                {
                    ItemsSource = Enum.GetValues<FieldSampling>(),
                    SelectedItem = bound.Sampling,
                    IsEnabled = editable,
                    HorizontalAlignment = Avalonia.Layout.HorizontalAlignment.Stretch,
                    ItemTemplate = new FuncDataTemplate<FieldSampling>((value, _) =>
                        new TextBlock { Text = text.Get("Field.Sampling." + value) })
                };
                samplingBox.SelectionChanged += (_, _) =>
                {
                    if (samplingBox.SelectedItem is FieldSampling s && s != bound.Sampling)
                        Run(() => vm.Edit(new() { Action = "field-update", Field = bound with { Sampling = s } }));
                };
                Grid.SetColumn(samplingBox, 1);
                samplingRow.Children.Add(samplingBox);
                slotPanel.Children.Add(samplingRow);

                var oobRow = new Grid { ColumnDefinitions = new ColumnDefinitions("90,*"), ColumnSpacing = 6 };
                oobRow.Children.Add(new TextBlock { Text = text.Get("Field.OutOfBoundsLabel"), VerticalAlignment = Avalonia.Layout.VerticalAlignment.Center });
                var oobBox = new ComboBox
                {
                    ItemsSource = Enum.GetValues<FieldOutOfBounds>(),
                    SelectedItem = bound.OutOfBounds,
                    IsEnabled = editable,
                    HorizontalAlignment = Avalonia.Layout.HorizontalAlignment.Stretch,
                    ItemTemplate = new FuncDataTemplate<FieldOutOfBounds>((value, _) =>
                        new TextBlock { Text = text.Get("Field.OutOfBounds." + value) })
                };
                oobBox.SelectionChanged += (_, _) =>
                {
                    if (oobBox.SelectedItem is FieldOutOfBounds oob && oob != bound.OutOfBounds)
                    {
                        double[]? def = oob == FieldOutOfBounds.Default
                            ? (bound.DefaultValue ?? new double[FieldContract.Components(bound.ValueType)])
                            : null;
                        Run(() => vm.Edit(new() { Action = "field-update", Field = bound with { OutOfBounds = oob, DefaultValue = def } }));
                    }
                };
                Grid.SetColumn(oobBox, 1);
                oobRow.Children.Add(oobBox);
                slotPanel.Children.Add(oobRow);

                var timeRow = new Grid { ColumnDefinitions = new ColumnDefinitions("90,*"), ColumnSpacing = 6 };
                timeRow.Children.Add(new TextBlock { Text = text.Get("Field.TimeLabel"), VerticalAlignment = Avalonia.Layout.VerticalAlignment.Center });
                var timeBox = new ComboBox
                {
                    ItemsSource = Enum.GetValues<FieldTime>(),
                    SelectedItem = bound.Time,
                    IsEnabled = editable,
                    HorizontalAlignment = Avalonia.Layout.HorizontalAlignment.Stretch,
                    ItemTemplate = new FuncDataTemplate<FieldTime>((value, _) =>
                        new TextBlock { Text = text.Get("Field.SamplingTime." + value) })
                };
                timeBox.SelectionChanged += (_, _) =>
                {
                    if (timeBox.SelectedItem is FieldTime t && t != bound.Time)
                        Run(() => vm.Edit(new() { Action = "field-update", Field = bound with { Time = t } }));
                };
                Grid.SetColumn(timeBox, 1);
                timeRow.Children.Add(timeBox);
                slotPanel.Children.Add(timeRow);

                var metaBlock = new TextBlock
                {
                    Text = $"{bound.ValueType} · {bound.Unit}"
                };
                metaBlock.Bind(TextBlock.ForegroundProperty, new Avalonia.Markup.Xaml.MarkupExtensions.DynamicResourceExtension("EffectMutedForegroundBrush"));
                slotPanel.Children.Add(metaBlock);
            }

            var slotCard = new Border { Child = slotPanel };
            slotCard.Classes.Add("editor-card");
            NodeInspector.Children.Add(slotCard);
        }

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
