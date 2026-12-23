using Avalonia;
using Avalonia.Controls;
using Avalonia.Media;
using Avalonia.VisualTree;
using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Panels;
using LiberaFx.Views.Graph;

namespace LiberaFx.Views.Gpu;

// #360: the card of a Graph Group in a kernel. Its inputs are the card's; each output is a node of the kernel that is drawn as a row of the card.
public partial class GpuWorkspaceView
{
    private readonly Dictionary<string, NodeVisual> _groupOutputs = new(StringComparer.Ordinal);

    /// <summary>What a wire from this node starts at: its card, or an output row of a Graph Group.</summary>
    private NodeVisual? SourceVisual(string id) => _nodeVisuals.GetValueOrDefault(id) ?? _groupOutputs.GetValueOrDefault(id);

    private static GpuNode[] OutputsOf(KernelGraph kernel, GpuNode card) => [.. kernel.Nodes.Where(node => node.Op == GpuOp.GroupOutput && node.Inputs.FirstOrDefault() == card.Id)];

    private bool SameGroupPins(KernelGraph kernel, IEnumerable<GpuNode> cards) => cards.Where(card => card.Op == GpuOp.Group).All(card =>
        _nodeVisuals[card.Id].Model.GroupPins?.SequenceEqual(card.GroupPins ?? []) == true &&
        OutputsOf(kernel, card).Select(pin => pin.Id).SequenceEqual(_groupOutputs.Values.Where(pin => pin.Card!.Model.Id == card.Id).Select(pin => pin.Model.Id)));

    private static List<(GpuNode Pin, Grid Row, Button Dot, TextBlock Label)> GroupOutputRows(KernelGraph kernel, GpuNode card) => [.. OutputsOf(kernel, card).Select(pin =>
    {
        var (dot, label) = (PortButton("gpu-group-output"), PortLabel());
        label.HorizontalAlignment = Avalonia.Layout.HorizontalAlignment.Right;
        var row = new Grid { ColumnDefinitions = new ColumnDefinitions("*,Auto"), Background = Brushes.Transparent };
        row.Children.Add(label);
        Grid.SetColumn(dot, 1);
        row.Children.Add(dot);
        return (pin, row, dot, label);
    })];

    private GraphNodeSnapshot? GroupOf(GpuNode card) => GpuKernelGroups.Find(Workspace?.ParticleGraph, card);

    private string GroupDisplayName(GpuNode node)
    {
        if (node.Op == GpuOp.Group) return GroupOf(node)?.Name ?? OperationDisplayName(GpuOp.Group) + " ?";
        return Workspace?.Kernel?.Nodes.FirstOrDefault(item => item.Id == node.Inputs.FirstOrDefault()) is { } card
            ? GroupDisplayName(card) + " / " + (GroupOf(card) is { } group ? GpuKernelGroups.Outputs(group).FirstOrDefault(port => port.Id == node.Attribute)?.Name ?? "?" : "?") : "?";
    }

    private void RefreshGroupCard(GpuWorkspaceViewModel vm, NodeVisual card)
    {
        var group = GroupOf(card.Model);
        var inputs = group is null ? [] : GpuKernelGroups.Inputs(group);
        for (var index = 0; index < card.Inputs.Length; index++)
        {
            var port = inputs.FirstOrDefault(item => item.Id == card.Model.GroupPins?.ElementAtOrDefault(index));
            var name = port?.Name ?? LocalizationService.Shared.Get("Gpu.Group.PinGone");
            card.InputLabels[index].Text = name;
            card.Inputs[index].Foreground = TypeBrush(GpuType.Float);
            var help = port is null ? LocalizationService.Shared.Get("Gpu.Group.PinGoneHelp") : $"{name} : {GpuTypeLabel(GpuKernelGroups.Type(port.PortType)!.Value)}";
            ToolTip.SetTip(card.Inputs[index], help);
            Avalonia.Automation.AutomationProperties.SetName(card.Inputs[index], help);
        }
        var outputs = group is null ? [] : GpuKernelGroups.Outputs(group);
        foreach (var pin in _groupOutputs.Values.Where(item => item.Card == card))
        {
            pin.Model = vm.Kernel!.Nodes.Single(node => node.Id == pin.Model.Id);
            var name = outputs.FirstOrDefault(port => port.Id == pin.Model.Attribute)?.Name ?? LocalizationService.Shared.Get("Gpu.Group.PinGone");
            pin.OutputLabel.Text = name;
            pin.Output.Foreground = TypeBrush(pin.Model.Type);
            ToolTip.SetTip(pin.Output, $"{name} : {GpuTypeLabel(pin.Model.Type)}");
            Avalonia.Automation.AutomationProperties.SetName(pin.Output, $"{name} : {GpuTypeLabel(pin.Model.Type)}");
        }
    }

    private void InspectGroup(GpuWorkspaceViewModel vm, GpuNode card)
    {
        var text = LocalizationService.Shared;
        if (GroupOf(card) is { } group)
        {
            NodeInspector.Children.Add(new TextBlock { Text = text.Get("Gpu.Group.Help"), TextWrapping = TextWrapping.Wrap });
            var open = Button(text.Get("Gpu.Group.Open"), () => OpenGroup(card.Id));
            open.Name = "OpenKernelGroup";
            var settings = Button(text.Get("Gpu.Group.Settings"), () =>
            {
                var graph = ParticleGraph(vm);
                graph.SelectNode(graph.Nodes.FirstOrDefault(node => node.Id == group.Id));
                graph.ActivateEditingWorkspace();
            });
            settings.Name = "InspectKernelGroup";
            NodeInspector.Children.Add(open);
            NodeInspector.Children.Add(settings);
        }
        else NodeInspector.Children.Add(new TextBlock { Text = text.Get("Gpu.Group.Gone"), TextWrapping = TextWrapping.Wrap });
        AddWireAndRemoveButtons(vm, card);
    }

    /// <summary>Opens the graph of the group that a card shows.</summary>
    public void OpenGroup(string cardId)
    {
        if (Workspace is not { } vm || vm.Kernel?.Nodes.FirstOrDefault(node => node.Id == cardId) is not { } card || GroupOf(card) is not { } group) return;
        this.FindAncestorOfType<GraphEditorView>()?.OpenKernelGroup(vm.Graph, vm.ContainerId, group.Id);
    }
}
