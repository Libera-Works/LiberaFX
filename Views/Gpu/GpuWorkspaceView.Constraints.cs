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
        var panel = new StackPanel { Spacing = 6, Name = "ConstraintsCard" };
        panel.Children.Add(new TextBlock { Text = text.Get("Gpu.Constraints.Title"), FontWeight = FontWeight.SemiBold });
        var hint = new TextBlock { Text = text.Get("Gpu.Constraints.Hint"), TextWrapping = TextWrapping.Wrap, MaxWidth = 640 };
        hint.Bind(TextBlock.ForegroundProperty, new Avalonia.Markup.Xaml.MarkupExtensions.DynamicResourceExtension("EffectMutedForegroundBrush"));
        panel.Children.Add(hint);
        if (settings is null)
        {
            var add = Button(text.Get("Gpu.Constraints.Add"), () =>
            {
                _selectedConstraints = true;
                _selectedLocalFields = false;
                _selectedRenderFlow = null;
                _selectedRibbonId = null;
                _selection = null;
                vm.Edit(new() { Action = "constraints", Constraints = new GpuConstraintSettings() });
            });
            add.Name = "ConstraintsAddButton";
            add.HorizontalAlignment = Avalonia.Layout.HorizontalAlignment.Left;
            add.IsEnabled = editable;
            panel.Children.Add(add);
        }
        else
        {
            var patternLabel = text.Get(settings.Pattern == GpuConstraintPattern.Chain ? "Gpu.Constraints.Chain" : "Gpu.Constraints.Grid");
            var sizeLabel = settings.Pattern == GpuConstraintPattern.Chain
                ? $"{text.Get("Gpu.Constraints.Strand")}: {settings.Strand}"
                : $"{text.Get("Gpu.Constraints.Width")}: {settings.Width}";
            panel.Children.Add(new TextBlock
            {
                Text = $"{patternLabel} · {sizeLabel} · {text.Get("Gpu.Constraints.Iterations")}: {settings.Iterations} · {text.Get("Gpu.Constraints.Substeps")}: {settings.Substeps}",
                TextWrapping = TextWrapping.Wrap,
                MaxWidth = 640
            });
            var costBlock = new TextBlock
            {
                Name = "ConstraintsCost",
                Text = text.Get("Gpu.Constraints.Cost", GpuConstraints.Cost(vm.State.Program).ToString("N0", CultureInfo.InvariantCulture)),
                TextWrapping = TextWrapping.Wrap,
                MaxWidth = 640
            };
            costBlock.Bind(TextBlock.ForegroundProperty, new Avalonia.Markup.Xaml.MarkupExtensions.DynamicResourceExtension("EffectMutedForegroundBrush"));
            panel.Children.Add(costBlock);
        }
        var card = new Border
        {
            Child = panel,
            HorizontalAlignment = Avalonia.Layout.HorizontalAlignment.Stretch,
            Margin = new Thickness(0, 0, 0, 4)
        };
        card.Classes.Add("flow-card");
        card.Classes.Add("clickable");
        if (_selectedConstraints) card.Classes.Add("selected");
        card.PointerPressed += (_, e) =>
        {
            if (!e.GetCurrentPoint(card).Properties.IsLeftButtonPressed) return;
            _selectedConstraints = true;
            _selectedLocalFields = false;
            _selectedRenderFlow = null;
            _selectedRibbonId = null;
            _selection = null;
            BuildInspector();
            BuildFlow();
            e.Handled = true;
        };
        if (settings is not null && editable)
        {
            var menu = new ContextMenu();
            var removeItem = new MenuItem { Header = text.Get("Gpu.Constraints.Remove") };
            removeItem.Click += (_, _) => Run(() => vm.Edit(new() { Action = "constraints-remove" }));
            menu.Items.Add(removeItem);
            card.ContextMenu = menu;
        }
        FlowPanel.Children.Add(card);
    }

    private void InspectConstraints(GpuWorkspaceViewModel vm)
    {
        var text = LocalizationService.Shared;
        SelectionLabel.Text = text.Get("Gpu.Constraints.Title");
        WritesSeparator.IsVisible = WritesHeading.IsVisible = WritesPanel.IsVisible = BindingsPanel.IsVisible = false;
        var settings = vm.State.Program.Constraints;
        var editable = !vm.Graph.IsReadOnly;

        var hint = new TextBlock { Text = text.Get("Gpu.Constraints.Hint"), TextWrapping = TextWrapping.Wrap };
        hint.Bind(TextBlock.ForegroundProperty, new Avalonia.Markup.Xaml.MarkupExtensions.DynamicResourceExtension("EffectMutedForegroundBrush"));
        NodeInspector.Children.Add(hint);

        if (settings is null)
        {
            var add = Button(text.Get("Gpu.Constraints.Add"), () => vm.Edit(new() { Action = "constraints", Constraints = new GpuConstraintSettings() }));
            add.Name = "ConstraintsAddButton";
            add.HorizontalAlignment = Avalonia.Layout.HorizontalAlignment.Left;
            add.IsEnabled = editable;
            NodeInspector.Children.Add(add);
            return;
        }

        void Commit(GpuConstraintSettings next) => Run(() => vm.Edit(new() { Action = "constraints", Constraints = next }));
        var grid = new Grid { ColumnDefinitions = new ColumnDefinitions("Auto,*"), ColumnSpacing = 8, RowSpacing = 6 };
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
            box.KeyDown += (_, e) => { if (e.Key == Key.Enter) { Apply(); e.Handled = true; } };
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
        NodeInspector.Children.Add(grid);

        var cost = new TextBlock
        {
            Text = text.Get("Gpu.Constraints.Cost", GpuConstraints.Cost(vm.State.Program).ToString("N0", CultureInfo.InvariantCulture)),
            TextWrapping = TextWrapping.Wrap
        };
        cost.Bind(TextBlock.ForegroundProperty, new Avalonia.Markup.Xaml.MarkupExtensions.DynamicResourceExtension("EffectMutedForegroundBrush"));
        NodeInspector.Children.Add(cost);

        var pinHint = new TextBlock { Text = text.Get("Gpu.Constraints.PinHint"), TextWrapping = TextWrapping.Wrap };
        pinHint.Bind(TextBlock.ForegroundProperty, new Avalonia.Markup.Xaml.MarkupExtensions.DynamicResourceExtension("EffectMutedForegroundBrush"));
        NodeInspector.Children.Add(pinHint);

        var remove = Button(text.Get("Gpu.Constraints.Remove"), () => vm.Edit(new() { Action = "constraints-remove" }));
        remove.Name = "ConstraintsRemoveButton";
        remove.HorizontalAlignment = Avalonia.Layout.HorizontalAlignment.Left;
        remove.IsEnabled = editable;
        NodeInspector.Children.Add(remove);
    }
}
