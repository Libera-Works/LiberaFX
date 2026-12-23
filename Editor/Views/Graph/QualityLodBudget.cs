using System.Globalization;
using Avalonia;
using Avalonia.Automation;
using Avalonia.Controls;
using Avalonia.Input;
using Avalonia.Layout;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;

namespace LiberaFx.Views.Graph;

// #233 the Budget section of the Quality and LOD page (docs/design/quality-lod.md §8.3): the effect's budget group
// (a project budget group, Settings › Project › Quality and LOD), its priority and When over budget. The limits are per platform and tier
// in the .lfxprofile; the game's shared effect world applies them.
internal static class QualityLodBudget
{
    public static Control Build(GraphWorkspaceViewModel graph, Action changed)
    {
        var text = LocalizationService.Shared;
        var editable = !graph.IsReadOnly;
        var budget = DrawLevelsEdits.Budget(graph.Document.CreateSnapshot());
        var row = new WrapPanel { Orientation = Orientation.Horizontal, ItemSpacing = 16, LineSpacing = 8 };

        var groups = QualityLevels.BudgetGroups;
        var group = new ComboBox { Name = "BudgetGroup", MinWidth = 160, IsEnabled = editable };
        group.Items.Add(text.Get("QualityLod.BudgetNoGroup"));
        foreach (var name in groups) group.Items.Add(name);
        var index = budget.Group is { } current ? groups.ToList().IndexOf(current) : -1;
        if (budget.Group is not null && index < 0) group.Items.Add(text.Get("QualityLod.BudgetMissingGroup", budget.Group));
        group.SelectedIndex = budget.Group is null ? 0 : index >= 0 ? index + 1 : group.Items.Count - 1;
        AutomationProperties.SetName(group, text.Get("QualityLod.BudgetGroup"));
        ToolTip.SetTip(group, text.Get("QualityLod.BudgetGroupTip"));
        group.SelectionChanged += (_, _) =>
        {
            if (group.SelectedIndex < 0 || group.SelectedIndex > groups.Count) return;
            var next = group.SelectedIndex == 0 ? null : groups[group.SelectedIndex - 1];
            if (next == budget.Group) return;
            graph.SetEffectBudget(budget with { Group = next });
            changed();
        };
        row.Children.Add(Labeled(text.Get("QualityLod.BudgetGroup"), group));

        var priority = new TextBox
        {
            Name = "BudgetPriority", Text = budget.Priority.ToString(CultureInfo.InvariantCulture), Width = 96, MinHeight = 26,
            Padding = new Thickness(6, 3), VerticalContentAlignment = VerticalAlignment.Center, IsEnabled = editable
        };
        AutomationProperties.SetName(priority, text.Get("QualityLod.BudgetPriority"));
        ToolTip.SetTip(priority, text.Get("QualityLod.BudgetPriorityTip"));
        var editing = false;
        void CommitPriority()
        {
            if (!editing) return;
            editing = false;
            if (!int.TryParse(priority.Text, NumberStyles.Integer, CultureInfo.InvariantCulture, out var value)) { changed(); return; }
            value = Math.Clamp(value, -EffectBudget.MaximumPriority, EffectBudget.MaximumPriority);
            if (value != budget.Priority) graph.SetEffectBudget(budget with { Priority = value });
            changed();
        }
        priority.GotFocus += (_, _) => editing = true;
        priority.LostFocus += (_, _) => CommitPriority();
        priority.KeyDown += (_, e) => { if (e.Key == Key.Enter) { CommitPriority(); e.Handled = true; } };
        Controls.NumberDrag.Enable(priority, whole: true, -EffectBudget.MaximumPriority, EffectBudget.MaximumPriority);
        row.Children.Add(Labeled(text.Get("QualityLod.BudgetPriority"), priority));

        var whenOver = new ComboBox { Name = "BudgetWhenOver", MinWidth = 140, IsEnabled = editable };
        foreach (var value in EffectBudget.WhenOverValues) whenOver.Items.Add(text.Get("QualityLod.BudgetWhenOver." + value));
        whenOver.SelectedIndex = EffectBudget.WhenOverValues.ToList().IndexOf(budget.WhenOver);
        AutomationProperties.SetName(whenOver, text.Get("QualityLod.BudgetWhenOver"));
        ToolTip.SetTip(whenOver, text.Get("QualityLod.BudgetWhenOverTip"));
        whenOver.SelectionChanged += (_, _) =>
        {
            if (whenOver.SelectedIndex < 0) return;
            var next = EffectBudget.WhenOverValues[whenOver.SelectedIndex];
            if (next == budget.WhenOver) return;
            graph.SetEffectBudget(budget with { WhenOver = next });
            changed();
        };
        row.Children.Add(Labeled(text.Get("QualityLod.BudgetWhenOver"), whenOver));
        return row;
    }

    private static Control Labeled(string label, Control control)
    {
        var panel = new StackPanel { Spacing = 2 };
        panel.Children.Add(QualityLodView.Muted(label));
        panel.Children.Add(control);
        return panel;
    }
}
