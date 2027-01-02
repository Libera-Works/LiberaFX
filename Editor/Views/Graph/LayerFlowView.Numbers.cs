using System.Text.Json;
using Avalonia;
using Avalonia.Automation;
using Avalonia.Controls;
using Avalonia.Media;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;

namespace LiberaFx.Views.Graph;

// The numbers of Field cards that a node or a formula gives (docs/design/field-inputs.md): a pin with its name for each of them at the
// left edge of the card, and the question which number a new wire gives.
public sealed partial class LayerFlowView
{
    private const double NumberHeight = 20;
    private const double ValueCardHeight = 56;

    /// <summary>A way to join two cards: the output and the input, with the names the author sees.</summary>
    internal sealed record FlowWire(string? Output, string? Input, string Label);

    private static bool IsFieldGraph(GraphWorkspaceViewModel graph) => graph.IsFieldLayer || graph.IsLocalFieldLayer;

    private static bool IsFieldCard(GraphNodeDefinition definition) =>
        definition.PortType is "Field" or "SdfShape" || WorldFieldTable.NumberPins(definition.Kind.Value).Count > 0 || LocalFieldScopes.IsProvider(definition.Kind);

    private static bool IsNumberWire(GraphConnectionViewModel edge) => WorldFieldTable.IsNumberPin(edge.Target.Definition.Kind.Value, edge.TargetPortId);

    /// <summary>The numbers of a card that a wire or a formula gives, in the order of its pins.</summary>
    internal static IReadOnlyList<GraphInputPortDefinition> WiredNumbers(GraphWorkspaceViewModel graph, GraphNodeViewModel node)
    {
        if (!IsFieldGraph(graph)) return [];
        var wired = graph.Connections.Where(edge => edge.Target == node && IsNumberWire(edge)).Select(edge => edge.TargetPortId).ToHashSet();
        return wired.Count == 0 ? [] : [.. node.InputPorts.Where(port => wired.Contains(port.Id))];
    }

    private double FieldCardHeight(GraphWorkspaceViewModel graph, GraphNodeViewModel node) => IsFieldCard(node.Definition)
        ? CardHeight + NumberHeight * WiredNumbers(graph, node).Count : ValueCardHeight;

    // Where a wire ends: at the pin of its number, else at the top of the card.
    private Point WireEnd(GraphConnectionViewModel edge, Point card)
    {
        if (_graph is { } graph && IsNumberWire(edge))
        {
            var numbers = WiredNumbers(graph, edge.Target);
            for (var index = 0; index < numbers.Count; index++)
                if (numbers[index].Id == edge.TargetPortId) return new(card.X, card.Y + CardHeight + NumberHeight * (index + .5) - 6);
        }
        return new(card.X + CardWidth / 2, card.Y);
    }

    private void AddNumberPins(GraphWorkspaceViewModel graph, GraphNodeViewModel node, Canvas host)
    {
        var numbers = WiredNumbers(graph, node);
        for (var index = 0; index < numbers.Count; index++)
        {
            var port = numbers[index];
            var top = CardHeight + NumberHeight * index - 6;
            var dot = new Avalonia.Controls.Shapes.Ellipse { Width = 8, Height = 8, Fill = ThemeBrush("EffectSelectionBorderBrush"), IsHitTestVisible = false };
            Canvas.SetLeft(dot, -4);
            Canvas.SetTop(dot, top + NumberHeight / 2 - 4);
            var parameter = node.Definition.Parameters.FirstOrDefault(item => item.Id == port.Id);
            var formula = parameter is null ? null : graph.FormulaOf(node, parameter)?.Whole;
            var label = new TextBlock
            {
                Text = formula is null ? NumberName(node.Definition, port) : $"{NumberName(node.Definition, port)} = {formula}", FontSize = 11, Width = CardWidth - 24, IsHitTestVisible = false,
                TextTrimming = TextTrimming.CharacterEllipsis, Foreground = ThemeBrush("EffectMutedForegroundBrush"), Tag = port.Id
            };
            AutomationProperties.SetAutomationId(label, $"FieldNumber.{node.Id:N}.{port.Id}");
            Canvas.SetLeft(label, 12);
            Canvas.SetTop(label, top + 2);
            host.Children.Add(dot);
            host.Children.Add(label);
        }
    }

    // The name that the box of this number has in the Inspector.
    private static string NumberName(GraphNodeDefinition definition, GraphInputPortDefinition port) =>
        definition.Parameters.FirstOrDefault(item => item.Id == port.Id) is { DisplayNameKey: { Length: > 0 } key } ? LocalizationService.Shared.Get(key) : port.Name;

    /// <summary>The wires that a drop of one card of a Field graph on another can mean. One is taken at once, several are a list to choose from.</summary>
    internal static IReadOnlyList<FlowWire> FlowWires(GraphWorkspaceViewModel graph, GraphNodeViewModel source, GraphNodeViewModel target)
    {
        (string? Id, string Name)[] outputs = source.Definition.OutputPorts is { Count: > 0 } ? [.. source.OutputPorts.Select(port => ((string?)port.Id, port.Name))] : [(null, "")];
        (string? Id, string Name)[] inputs = target.Definition.InputPorts is { Count: > 0 } ? [.. target.InputPorts.Select(port => ((string?)port.Id, NumberName(target.Definition, port)))] : [(null, "")];
        List<FlowWire> Fitting(bool convert) => [.. from output in outputs
            from input in inputs
            where graph.CanConnectNodes(source, target, out _, input.Id, output.Id, replaceExisting: true, allowAutoConversion: convert)
            select new FlowWire(output.Id, input.Id, outputs.Length == 1 ? input.Name : input.Name.Length == 0 ? output.Name : $"{output.Name} → {input.Name}")];
        var fitting = Fitting(convert: false);
        if (fitting.Count == 0) fitting = Fitting(convert: true);
        // Two Fields go into the first free pin, as between all cards that flow.
        if (source.Definition.GetOutputPortType(fitting.FirstOrDefault()?.Output) is "Field" or "SdfShape" && fitting.Count > 1)
        {
            var more = MoreFields(target);
            if (more is not null) fitting = [.. fitting.Where(wire => wire.Input != "weight")];
            return [fitting.FirstOrDefault(wire => !graph.Connections.Any(edge => edge.Target == target && edge.TargetPortId == wire.Input))
                ?? (more is { } pins && pins.Count < pins.Group.MaxCount ? new FlowWire(fitting[0].Output, DynamicPinSchema.PinId(pins.Group, pins.Count), DynamicPinSchema.PinName(pins.Group, pins.Count)) : fitting[0])];
        }
        return fitting;
    }

    // #346: the pins of a Composite Field for a third Field and the next ones, which a drop on the card adds; null for another card, and for Blend,
    // which mixes two and has a Weight.
    private static (DynamicPinGroupDefinition Group, int Count)? MoreFields(GraphNodeViewModel node) =>
        node.Definition.Kind.Value == WorldFieldTable.CompositeKind && node.BaseDefinition.DynamicPins is [var group] &&
        !(node.Parameters?.FirstOrDefault(item => item.Id == "operation")?.Value is { ValueKind: JsonValueKind.Number } operation &&
            operation.GetDouble() == (double)WorldFieldCompositeOperation.Blend) ? (group, DynamicPinSchema.Count(group, node.Parameters)) : null;

    /// <summary>Joins two cards of a Field graph, and says which number the wire gives.</summary>
    internal static bool Join(GraphWorkspaceViewModel graph, GraphNodeViewModel from, GraphNodeViewModel to, FlowWire wire, out string? error)
    {
        var (source, target) = (from.Name, to.Name);
        if (MoreFields(to) is { } more && wire.Input == DynamicPinSchema.PinId(more.Group, more.Count))
            return graph.TryConnectNextInput(from, to, more.Group, out error, wire.Output);
        if (!graph.TryConnectNodes(from, to, out error, wire.Input, wire.Output, replaceExisting: true, allowAutoConversion: true)) return false;
        if (WorldFieldTable.IsNumberPin(to.Definition.Kind.Value, wire.Input)) graph.SetConnectionStatus("Layers.FlowNumber", source, target, wire.Label);
        return true;
    }

    // Returns false when the cards of this graph join as before.
    private bool DropInFieldGraph(GraphWorkspaceViewModel graph, GraphNodeViewModel from, GraphNodeViewModel to)
    {
        if (!IsFieldGraph(graph)) return false;
        var wires = FlowWires(graph, from, to);
        void Take(FlowWire wire) => graph.RunAuthoringAction(() =>
        {
            if (!Join(graph, from, to, wire, out var error)) graph.ReportStatus(error ?? LocalizationService.Shared.Get("Layers.FlowCannotConnect"));
        });
        if (wires.Count == 0) return false; // the ordinary way says why
        if (wires.Count == 1) { Take(wires[0]); return true; }
        var menu = new MenuFlyout();
        foreach (var wire in wires)
        {
            var item = new MenuItem { Header = wire.Label };
            item.Click += (_, _) => Take(wire);
            menu.Items.Add(item);
        }
        menu.ShowAt(_canvas, true);
        return true;
    }

    // Under the Fields: the nodes that give numbers, in the groups of the node list, and the names of the graph around.
    private void AddValueMenus(GraphWorkspaceViewModel graph, MenuItem add, Point at)
    {
        var text = LocalizationService.Shared;
        double X() => graph.Nodes.Count == 0 ? 0 : graph.Nodes.Max(node => node.X) + 240;
        var names = graph.CurrentOuterNames()?.Names.Order(StringComparer.CurrentCultureIgnoreCase).ToArray() ?? [];
        add.Items.Add(new Separator());
        if (names.Length > 0)
        {
            var around = new MenuItem { Header = text.Get("Layers.Context.NamesAround") };
            foreach (var name in names)
            {
                var item = new MenuItem { Header = new TextBlock { Text = name } };
                item.Click += (_, _) => graph.RunAuthoringAction(() => graph.CreateNamedUsage(name, X(), at.Y));
                around.Items.Add(item);
            }
            add.Items.Add(around);
        }
        var entries = NodeCatalogViewModel.BuildEntries(graph, graph.GroupAssets, graph.NodeDefinitions).Where(entry => entry is { GroupAssetId: null, EffectPath: null, Preset: null } &&
            GraphNodeDefinition.TryFind(entry.KindName, out var definition, graph.AvailableNodeDefinitions) && !IsFieldCard(definition!) && definition!.Kind != GraphNodeKind.Comment).ToArray();
        GraphEditorView.FillNodeMenu(add, entries, entry => graph.RunAuthoringAction(() =>
        {
            if (GraphNodeDefinition.TryFind(entry.KindName, out var definition, graph.AvailableNodeDefinitions))
                graph.SelectNode(graph.CreateNode(definition!.Kind, X(), at.Y, entry.IsPolymorphic));
        }));
    }
}
