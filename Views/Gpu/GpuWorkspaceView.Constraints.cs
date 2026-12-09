using System.Globalization;
using Avalonia;
using Avalonia.Controls;
using Avalonia.Input;
using Avalonia.Media;
using LiberaGpu.Core;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Panels;

namespace LiberaFx.Views.Gpu;

// The GPU particle's Constraints card (#108, docs/design/constraints.md), shown in the Flow after Update: the
// solver that keeps distances between particles linked by spawn order (Chain or Grid), with pins from InvMass.
// Every field commits one undoable "constraints" edit; invalid values come back as diagnostics in the status line.
public partial class GpuWorkspaceView
{
    private void AddConstraintsCard(GpuWorkspaceViewModel vm)
    {
        var text = LocalizationService.Shared;
        var settings = vm.State.Program.Constraints;
        var editable = !vm.Graph.IsReadOnly;
        var panel = new StackPanel { Spacing = 6, Margin = new Thickness(12), Name = "ConstraintsCard" };
        panel.Children.Add(new TextBlock { Text = text.Get("Gpu.Constraints.Title"), FontWeight = FontWeight.SemiBold });
        panel.Children.Add(new TextBlock { Text = text.Get("Gpu.Constraints.Hint"), TextWrapping = TextWrapping.Wrap, MaxWidth = 640 });
        if (settings is null)
        {
            var add = Button(text.Get("Gpu.Constraints.Add"), () => vm.Edit(new() { Action = "constraints", Constraints = new GpuConstraintSettings() }));
            add.Name = "ConstraintsAddButton";
            add.IsEnabled = editable;
            panel.Children.Add(add);
        }
        else
        {
            void Commit(GpuConstraintSettings next) => Run(() => vm.Edit(new() { Action = "constraints", Constraints = next }));
            var grid = new Grid { ColumnDefinitions = new ColumnDefinitions("Auto,*"), ColumnSpacing = 8, RowSpacing = 4 };
            void Row(string label, Control editor)
            {
                var row = grid.RowDefinitions.Count;
                grid.RowDefinitions.Add(new RowDefinition(GridLength.Auto));
                var caption = new TextBlock { Text = text.Get(label), VerticalAlignment = Avalonia.Layout.VerticalAlignment.Center };
                Grid.SetRow(caption, row);
                Grid.SetRow(editor, row);
                Grid.SetColumn(editor, 1);
                editor.IsEnabled = editable;
                grid.Children.Add(caption);
                grid.Children.Add(editor);
            }
            TextBox Number(string name, double value, Func<double, GpuConstraintSettings> apply)
            {
                var box = new TextBox { Name = name, Text = value.ToString("R", CultureInfo.InvariantCulture) };
                void Apply()
                {
                    if (!double.TryParse(box.Text, NumberStyles.Float, CultureInfo.InvariantCulture, out var parsed))
                    {
                        Status.Text = text.Get("Gpu.Constraints.NumberRequired");
                        return;
                    }
                    if (parsed != value) Commit(apply(parsed));
                }
                box.LostFocus += (_, _) => Apply();
                box.KeyDown += (_, e) => { if (e.Key == Key.Enter) Apply(); };
                return box;
            }
            var pattern = new ComboBox
            {
                Name = "ConstraintsPattern",
                ItemsSource = new[] { text.Get("Gpu.Constraints.Chain"), text.Get("Gpu.Constraints.Grid") },
                SelectedIndex = (int)settings.Pattern,
                HorizontalAlignment = Avalonia.Layout.HorizontalAlignment.Stretch
            };
            pattern.SelectionChanged += (_, _) =>
            {
                if (!_refreshing && pattern.SelectedIndex >= 0 && pattern.SelectedIndex != (int)settings.Pattern)
                    Commit(settings with { Pattern = (GpuConstraintPattern)pattern.SelectedIndex });
            };
            Row("Gpu.Constraints.Pattern", pattern);
            if (settings.Pattern == GpuConstraintPattern.Chain)
                Row("Gpu.Constraints.Strand", Number("ConstraintsStrand", settings.Strand, v => settings with { Strand = (int)v }));
            else
                Row("Gpu.Constraints.Width", Number("ConstraintsWidth", settings.Width, v => settings with { Width = (int)v }));
            var bend = new CheckBox { Name = "ConstraintsBend", IsChecked = settings.Bend, Content = text.Get("Gpu.Constraints.BendHint") };
            bend.Click += (_, _) => Commit(settings with { Bend = bend.IsChecked == true });
            Row("Gpu.Constraints.Bend", bend);
            Row("Gpu.Constraints.Iterations", Number("ConstraintsIterations", settings.Iterations, v => settings with { Iterations = (int)v }));
            Row("Gpu.Constraints.Substeps", Number("ConstraintsSubsteps", settings.Substeps, v => settings with { Substeps = (int)v }));
            Row("Gpu.Constraints.Compliance", Number("ConstraintsCompliance", settings.Compliance, v => settings with { Compliance = v }));
            if (settings.Bend)
                Row("Gpu.Constraints.BendCompliance", Number("ConstraintsBendCompliance", settings.BendCompliance, v => settings with { BendCompliance = v }));
            Row("Gpu.Constraints.Damping", Number("ConstraintsDamping", settings.Damping, v => settings with { Damping = v }));
            Row("Gpu.Constraints.BreakStretch", Number("ConstraintsBreakStretch", settings.BreakStretch, v => settings with { BreakStretch = v }));
            panel.Children.Add(grid);
            panel.Children.Add(new TextBlock
            {
                Name = "ConstraintsCost",
                Text = text.Get("Gpu.Constraints.Cost", GpuConstraints.Cost(vm.State.Program).ToString("N0", CultureInfo.InvariantCulture)),
                TextWrapping = TextWrapping.Wrap,
                Foreground = ThemeSettingsService.EditorBrush("GraphParameter")
            });
            panel.Children.Add(new TextBlock { Text = text.Get("Gpu.Constraints.PinHint"), TextWrapping = TextWrapping.Wrap, MaxWidth = 640 });
            var remove = Button(text.Get("Gpu.Constraints.Remove"), () => vm.Edit(new() { Action = "constraints-remove" }));
            remove.Name = "ConstraintsRemoveButton";
            remove.IsEnabled = editable;
            panel.Children.Add(remove);
        }
        FlowPanel.Children.Add(new Border
        {
            Child = panel, BorderThickness = new Thickness(1), Margin = new Thickness(0, 0, 0, 4),
            BorderBrush = ThemeSettingsService.EditorBrush("GraphParameter"), CornerRadius = new CornerRadius(6)
        });
    }
}
