using System.Globalization;
using Avalonia.Automation;
using Avalonia.Controls;
using Avalonia.Input;
using Avalonia.Media;
using LiberaFx.Converter.Gpu;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;
using LiberaFx.ViewModels.Panels;

namespace LiberaFx.Views.Gpu;

// #359: the settings of Variable, Read Variable and Set Variable in a kernel, as on the cards of the other graphs.
public partial class GpuWorkspaceView
{
    private static string VariableSummary(KernelGraph kernel, GpuNode variable) => GpuVariables.NeedsMemory(kernel, variable.Attribute)
        ? LocalizationService.Shared.Get("Variable.Card.Memory", GpuOperationRegistry.Width(variable.Type) * sizeof(float))
        : LocalizationService.Shared.Get("Variable.Card.Unused");

    /// <summary>A right click on a Variable, or on the Read of a custom attribute, offers to turn one into the other.</summary>
    private MenuItem? ConversionItem(GpuWorkspaceViewModel vm, KernelGraph kernel)
    {
        if (vm.Graph.IsReadOnly || _selectedNodes.Count != 1 || kernel.Nodes.FirstOrDefault(node => node.Id == _selectedNodes.Single()) is not { } node ||
            GpuAttributeConversion.Offered(kernel, node) is not { } toAttribute) return null;
        var item = new MenuItem { Name = "GpuConvertVariable", Header = LocalizationService.Shared.Get(toAttribute ? "ParticleAttribute.Convert.ToAttribute" : "ParticleAttribute.Convert.ToVariable") };
        item.Click += (_, _) => Run(() => vm.ConvertVariable(node.Id));
        return item;
    }

    private void InspectVariable(GpuWorkspaceViewModel vm, KernelGraph kernel, GpuNode node)
    {
        var enabled = !vm.Graph.IsReadOnly;
        void Row(string label, Control control)
        {
            var text = LocalizationService.Shared.Get(label);
            NodeInspector.Children.Add(new TextBlock { Text = text });
            AutomationProperties.SetName(control, text);
            NodeInspector.Children.Add(control);
        }
        void Help(string text) => NodeInspector.Children.Add(new TextBlock { Text = text, TextWrapping = TextWrapping.Wrap, Opacity = 0.7 });
        void Apply(GpuEdit[] edits) => Run(() => vm.Edit(edits[0], edits[1..]));
        if (node.Op != GpuOp.Variable)
        {
            // A name no card declares any more stays selectable, so the card keeps it until the author picks another.
            string[] names = [.. GpuVariableEdits.Names(kernel).Append(node.Attribute ?? "").Where(name => name.Length > 0).Distinct(StringComparer.Ordinal)];
            var pick = new ComboBox { Name = "GpuVariablePick", ItemsSource = names, SelectedItem = node.Attribute, IsEnabled = enabled,
                PlaceholderText = LocalizationService.Shared.Get("Variable.Choice.None") };
            pick.SelectionChanged += (_, _) =>
            {
                if (pick.SelectedItem is string name && name != node.Attribute) Apply(GpuVariableEdits.Choose(kernel, node, name));
            };
            Row("Variable.Parameter.Variable", pick);
            Help(LocalizationService.Shared.Get("Variable.Help.Pick"));
            return;
        }
        var nameBox = new TextBox { Name = "GpuVariableName", Text = node.Attribute, MaxLength = 128, IsEnabled = enabled };
        OnCommit(nameBox, () =>
        {
            var name = nameBox.Text?.Trim() ?? "";
            if (name.Length > 0 && name != node.Attribute) Apply(GpuVariableEdits.Change(kernel, node, name, node.Type, node.Value));
        });
        Row("Variable.Parameter.Name", nameBox);
        var types = GpuVariableEdits.Types;
        var typeBox = new ComboBox { Name = "GpuVariableType", ItemsSource = types.Select(GpuTypeLabel).ToArray(), SelectedIndex = Array.IndexOf(types, node.Type), IsEnabled = enabled };
        typeBox.SelectionChanged += (_, _) =>
        {
            if (typeBox.SelectedIndex >= 0 && types[typeBox.SelectedIndex] != node.Type)
                Apply(GpuVariableEdits.Change(kernel, node, node.Attribute ?? "", types[typeBox.SelectedIndex], node.Value));
        };
        Row("Variable.Parameter.Type", typeBox);
        var initial = new StackPanel { Spacing = 4 };
        void Commit(int lane, double value) =>
            Apply(GpuVariableEdits.Change(kernel, node, node.Attribute ?? "", node.Type, [.. node.Value.Select((old, index) => index == lane ? value : old)]));
        for (var lane = 0; lane < node.Value.Count; lane++)
        {
            var index = lane;
            if (node.Type == GpuType.Bool)
            {
                var check = new CheckBox { Content = "True", IsChecked = node.Value[index] != 0, IsEnabled = enabled };
                check.IsCheckedChanged += (_, _) => Commit(index, check.IsChecked == true ? 1 : 0);
                initial.Children.Add(check);
                continue;
            }
            var box = new TextBox { Text = NumberText.Show(node.Value[index], CultureInfo.InvariantCulture, whole: node.Type is GpuType.Int or GpuType.UInt), IsEnabled = enabled };
            OnCommit(box, () =>
            {
                if (NumberText.Read(box.Text, node.Value[index], CultureInfo.InvariantCulture, out var number) && float.IsFinite((float)number) && number != node.Value[index])
                    Commit(index, number);
            });
            initial.Children.Add(Controls.NumberDrag.Enable(box));
        }
        Row("Variable.Parameter.Initial", initial);
        Help(LocalizationService.Shared.Get("Variable.Help.Initial"));
        Help(VariableSummary(kernel, node));
    }

    private static void OnCommit(TextBox box, Action commit)
    {
        box.LostFocus += (_, _) => commit();
        box.KeyDown += (_, e) => { if (e.Key == Key.Enter) { commit(); e.Handled = true; } };
    }
}
