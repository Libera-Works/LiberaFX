using Avalonia;
using Avalonia.Automation;
using Avalonia.Controls;
using Avalonia.Layout;
using Avalonia.Media;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Settings;
using LiberaFx.Views.Controls;

namespace LiberaFx.Views.Procedural;

// #114: which cards and chips the stack shows. What does not reach the result of a model shows in Nodes only.
public sealed partial class ProceduralWorkspaceView
{
    private IReadOnlyList<CardGraph.Cell> StackOf(ProceduralRecipe r)
    {
        if (Model) return Enumerable.Range(0, StageCount(r)).Select(row => new CardGraph.Cell([row], false, false, 1)).ToArray();
        var inputs = r.Operations.Select(InputRows).ToArray();
        var outputs = r.OutputChannels is { } channels
            ? channels.Select(channel => channel.Register).OfType<uint>().Select(source => (int)PixelSource.Row(source) - 1).Distinct().ToArray()
            : [(int)PixelSource.Row(r.OutputRegister) - 1];
        if (r.NormalRegister != 0) outputs = [.. outputs.Append((int)PixelSource.Row(r.NormalRegister) - 1).Distinct()];
        if (r.Repeat is { } repeat) outputs = [.. outputs.Concat([(int)PixelSource.Row(repeat.Start) - 1, (int)PixelSource.Row(repeat.Next) - 1]).Where(row => row >= 0).Distinct()];
        return CardGraph.Stack(inputs, outputs, row => IsCalculation(r.Operations[row].Kind));
    }

    private static IReadOnlyList<int> InputRows(ProceduralPixelOperation op) => Enumerable.Range(0, ProceduralResourceSchema.PixelInputCount(op.Kind))
        .Select(input => (int)ProceduralResourceSchema.PixelInput(op, input) - 1).Where(row => row >= 0).Distinct().ToArray();

    // What an input of row `count` can read: each output of the rows above it.
    private (string Label, uint Source)[] Sources(ProceduralRecipe r, int count) => [.. r.Operations.Take(count).SelectMany((op, row) =>
        Enumerable.Range(0, Math.Max(PixelSource.Outputs(op.Kind).Count, 1)).Select(output => PixelSource.Of((uint)row + 1, output)).Select(source =>
            (StageLabel(row, "Pixel." + ProceduralResourceSchema.PixelNames[op.Kind], op.Name) + OutputName(r, source), source)))];

    // " · Distance" for a row with several outputs, nothing for the others.
    private static string OutputName(ProceduralRecipe r, uint source) =>
        PixelSource.Outputs(r.Operations[PixelSource.Row(source) - 1].Kind) is { Count: > 1 } outputs && outputs[PixelSource.Output(source)] is var output
            ? " · " + LocalizationService.Shared.GetOrDefault(output.DisplayNameKey, output.Name) : "";

    private static bool IsCalculation(uint operation) => GraphNodeDefinition.Find(
        new GraphNodeKind("Image" + ProceduralResourceSchema.PixelNames[operation]))?.IsCalculation == true;

    private int CardCount(ProceduralRecipe r) => StackOf(r).Count(cell => !cell.IsChip);

    /// <summary>Selects the stage of a node that was selected in Nodes.</summary>
    internal void SelectStage(Guid id)
    {
        if (!IsVisible) return;
        _selected = 0; // the row is found by the id
        _selectedStage = id;
        Refresh();
    }

    /// <summary>
    /// Nodes shows the graph on the canvas; this view then only fills the Inspector while no node is selected: the picture
    /// of the result and the owner's own settings, as the stack's first card does.
    /// </summary>
    internal void OpenInspector(ViewModels.Graph.GraphWorkspaceViewModel workspace, Guid owner, ViewModels.Graph.ActiveGraphProvider provider)
    {
        if (IsVisible && ReferenceEquals(_workspace, workspace) && _nodeId == owner) return;
        _inspectorProvider = provider;
        Open(workspace, owner);
        provider.ActiveInspectorTitle = IsVisible ? _node.DisplayName : null;
    }

    internal void CloseInspector()
    {
        if (!IsVisible) return;
        var provider = _inspectorProvider;
        CloseWorkspace();
        if (provider is { ActiveGpuInspector: null }) provider.ActiveInspectorTitle = null;
    }

    // Connected calculations between two cards: one small chip with a picture of what they make.
    private void Chip(ProceduralRecipe r, CardGraph.Cell cell)
    {
        if (!cell.Unused) _flow.Children.Add(new TextBlock { Text = "↓", HorizontalAlignment = HorizontalAlignment.Center });
        var last = cell.Rows[^1];
        var text = cell.Rows.Count == 1 ? T("CalculationOne") : string.Format(T("Calculation"), cell.Rows.Count);
        var selected = cell.Rows.Contains(_selected);
        var picture = new Image { Name = "StagePicture", Source = _stageBitmaps.GetValueOrDefault(r.Operations[last].Id), Stretch = Stretch.Uniform };
        var box = new Border
        {
            Width = 36, Height = 36, CornerRadius = new CornerRadius(3), ClipToBounds = true, BorderThickness = new Thickness(1),
            VerticalAlignment = VerticalAlignment.Center,
            Child = new Grid { Children = { new ColorSwatch { Color = Colors.Transparent }, picture } }
        };
        box.Bind(Border.BorderBrushProperty, box.GetResourceObservable("EffectBorderBrush"));
        var status = new TextBlock { IsVisible = false, FontSize = 10.5 };
        status.Bind(TextBlock.ForegroundProperty, status.GetResourceObservable("EffectMutedForegroundBrush"));
        _stagePreviewSlots[r.Operations[last].Id] = new StagePreviewSlot(last, picture, null, status);
        var title = new WrapPanel { Orientation = Orientation.Horizontal, Children = { new TextBlock { Text = $"{Number(last)}. {text}", FontSize = 12 } } };
        void Mark(string key, bool shown)
        {
            if (!shown) return;
            var mark = new Border
            {
                CornerRadius = new CornerRadius(4), Padding = new Thickness(5, 0), Margin = new Thickness(6, 0, 0, 0),
                BorderThickness = new Thickness(1), Child = new TextBlock { Text = T(key), FontSize = 10.5 }
            };
            mark.Bind(Border.BorderBrushProperty, mark.GetResourceObservable("EffectBorderBrush"));
            ToolTip.SetTip(mark, T(key + "Help"));
            title.Children.Add(mark);
        }
        Mark("Shared", cell.Shared);
        Mark("Unused", cell.Unused);
        title.Children.Add(new CardRunsMark(_pictureCost, [.. cell.Rows.Select(row => r.Operations[row].Id)]) { Margin = new Thickness(6, 0, 0, 0) });
        var reads = string.Join(", ", cell.Rows.SelectMany(row => InputRows(r.Operations[row])).Except(cell.Rows).Select(Number).Distinct()
            .Order().Select(number => $"#{number}"));
        var names = new TextBlock
        {
            Text = string.Join(" · ", cell.Rows.Select(row => r.Operations[row].Name is { Length: > 0 } name ? name
                : T("Pixel." + ProceduralResourceSchema.PixelNames[r.Operations[row].Kind])).Prepend(reads).Where(part => part.Length > 0)),
            FontSize = 11, TextTrimming = TextTrimming.CharacterEllipsis, MaxWidth = 240
        };
        names.Bind(TextBlock.ForegroundProperty, names.GetResourceObservable("EffectMutedForegroundBrush"));
        var lines = new StackPanel { Spacing = 2, VerticalAlignment = VerticalAlignment.Center, Children = { title, names, status } };
        Grid.SetColumn(lines, 1);
        var chip = new Button
        {
            Name = "CalculationChip", HorizontalAlignment = HorizontalAlignment.Center, Padding = new Thickness(8, 4),
            CornerRadius = new CornerRadius(22), BorderThickness = new Thickness(selected ? 2 : 1),
            Cursor = new Avalonia.Input.Cursor(Avalonia.Input.StandardCursorType.Hand),
            Content = new Grid { ColumnDefinitions = new ColumnDefinitions("Auto,Auto"), ColumnSpacing = 8, Children = { box, lines } }
        };
        chip.Classes.Add("flow-card");
        if (selected) chip.Classes.Add("selected");
        chip.Bind(BackgroundProperty, chip.GetResourceObservable("EffectWindowBackgroundBrush"));
        chip.Bind(BorderBrushProperty, chip.GetResourceObservable(selected ? "EffectSelectionBorderBrush" : "EffectBorderBrush"));
        AutomationProperties.SetName(chip, text);
        ToolTip.SetTip(chip, T("CalculationHelp"));
        var ids = cell.Rows.Select(row => r.Operations[row].Id).ToArray();
        chip.Click += (_, _) => _workspace.RunAuthoringAction(() => _workspace.OpenCardDisplay(_node, true, ids));
        if (!_workspace.IsReadOnly) chip.ContextMenu = new ContextMenu { ItemsSource = new[] { BuildAddMenu(T("AddBelow"), last + 1) } };
        _flow.Children.Add(chip);
    }
}
