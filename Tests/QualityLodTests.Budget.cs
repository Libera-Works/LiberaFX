using Avalonia.Controls;
using Avalonia.Input;
using Avalonia.LogicalTree;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.ViewModels.Graph;
using LiberaFx.Views.Graph;

namespace LiberaFx.Tests;

// #233 the Budget section of the Quality and LOD page (docs/design/quality-lod.md §8.3, Editor/Views/Graph/QualityLodBudget.cs):
// the group picker lists the project's budget groups, the priority box commits on Enter (clamped), When over budget
// stores Hide / Stop / Never; each edit is one undo step, and a read-only document disables the controls.
public static partial class QualityLodTests
{
    private static void BudgetScreen()
    {
        var groups = QualityLevels.BudgetGroups;
        QualityLevels.BudgetGroups = ["Ambient", "Hero"];
        var history = new UndoRedoManager();
        var graph = new GraphWorkspaceViewModel(history);
        graph.InitializeFromSnapshot(Document(out _, out _));
        var window = new Window { Width = 1400, Height = 900, Content = new GraphEditorView { DataContext = graph } };
        window.Show();
        try
        {
            graph.StartAtRootOverview();
            Pump(window);
            window.GetLogicalDescendants().OfType<EffectOverviewView>().Single().GetLogicalDescendants().OfType<Button>()
                .Single(button => button.Name == "EditQualityLod")
                .RaiseEvent(new Avalonia.Interactivity.RoutedEventArgs(Button.ClickEvent));
            Pump(window);
            var view = window.GetLogicalDescendants().OfType<QualityLodView>().Single();
            T Find<T>(string name) where T : Control => view.GetLogicalDescendants().OfType<T>().Single(control => control.Name == name);
            EffectBudget Stored() => DrawLevelsEdits.Budget(graph.Document.CreateSnapshot());

            // Defaults: no group, priority 0, Hide (the opt-in budget changes nothing until a profile sets numbers).
            var group = Find<ComboBox>("BudgetGroup");
            Require(group.Items.Count == 3 && group.SelectedIndex == 0 && Find<TextBox>("BudgetPriority").Text == "0" &&
                    Find<ComboBox>("BudgetWhenOver").SelectedIndex == 0, "The Budget section starts at no group, 0, Hide.");

            group.SelectedIndex = 1;
            Pump(window);
            Require(Stored().Group == "Ambient" && Find<ComboBox>("BudgetGroup").SelectedIndex == 1, "Picking a group stores it.");

            var priority = Find<TextBox>("BudgetPriority");
            priority.Focus();
            Pump(window);
            priority.Text = "5000000";
            priority.RaiseEvent(new KeyEventArgs { RoutedEvent = InputElement.KeyDownEvent, Key = Key.Enter });
            Pump(window);
            Require(Stored().Priority == EffectBudget.MaximumPriority && Find<TextBox>("BudgetPriority").Text == "1000000",
                "Enter commits the priority, clamped to 1000000.");

            Find<ComboBox>("BudgetWhenOver").SelectedIndex = 2;
            Pump(window);
            Require(Stored() == new EffectBudget("Ambient", EffectBudget.MaximumPriority, EffectBudget.Never),
                "When over budget stores Never.");

            Require(history.Undo() && Stored().WhenOver == EffectBudget.Hide, "When over budget is one undo step.");
            Require(history.Undo() && Stored().Priority == 0, "The priority is one undo step.");
            Require(history.Undo() && Stored().IsDefault, "The group is one undo step; back to the defaults.");
            Pump(window);
            Require(Find<ComboBox>("BudgetGroup").SelectedIndex == 0, "Undo shows the defaults again.");

            // A group the project no longer has is listed as missing (kept until another is picked).
            graph.SetEffectBudget(new EffectBudget("Gone", 0, EffectBudget.Hide));
            Pump(window);
            var missing = Find<ComboBox>("BudgetGroup");
            Require(missing.Items.Count == 4 && missing.SelectedIndex == 3, "A removed group shows as missing.");
        }
        finally
        {
            window.Close();
            QualityLevels.BudgetGroups = groups;
        }
    }
}
