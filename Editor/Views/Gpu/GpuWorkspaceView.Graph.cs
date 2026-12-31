using System.Globalization;
using Avalonia;
using Avalonia.Controls;
using Avalonia.Input;
using Avalonia.Input.Platform;
using Avalonia.Interactivity;
using Avalonia.Media;
using Avalonia.Platform.Storage;
using Avalonia.Threading;
using Avalonia.VisualTree;
using LiberaFx.Models.Appearance;
using LiberaFx.Converter.Gpu;
using LiberaFx.Converter.Cpu;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;
using LiberaFx.Views.Graph;

namespace LiberaFx.Views.Gpu;

public partial class GpuWorkspaceView : UserControl
{
    private static GpuNode WithInputDefault(GpuNode node, int inputIndex, IReadOnlyList<double> values)
    {
        var defaults = GpuOperationRegistry.GetDefaultInputs(node.Op, node.Type);
        var list = new List<List<double>>(Math.Max(inputIndex + 1, node.InputDefaults?.Count ?? defaults.Count));
        for (var i = 0; i < Math.Max(inputIndex + 1, Math.Max(node.Inputs.Count, defaults.Count)); i++)
        {
            if (i == inputIndex)
            {
                list.Add(values.ToList());
            }
            else if (node.InputDefaults is not null && i < node.InputDefaults.Count && node.InputDefaults[i].Count > 0)
            {
                list.Add(node.InputDefaults[i].ToList());
            }
            else if (i < defaults.Count)
            {
                list.Add(defaults[i].DefaultValue.ToList());
            }
            else
            {
                list.Add([0d]);
            }
        }
        return node with { InputDefaults = GpuOperationRegistry.Find(node.Op) is { Grows: true } grows ? list.Take(grows.PinCount(node.Inputs.Count)).ToList() : list };
    }

    private int _visualPackRevision;

    private void BuildGraph()
    {
        var vm = Workspace!; var k = vm.Kernel!;
        var visibleNodes = k.Nodes.Where(GpuGraphLayout.IsDrawn).ToArray();
        if (_visualKernelId != k.Id) _selectedNodes.Clear();
        _selectedNodes.IntersectWith(visibleNodes.Select(n => n.Id));
        if (_selection is not null && !_selectedNodes.Contains(_selection)) _selection = _selectedNodes.LastOrDefault();
        var sameTopology = _visualKernelId == k.Id && _visualPackRevision == vm.PackRevision && _nodeVisuals.Count == visibleNodes.Length &&
            visibleNodes.All(n => _nodeVisuals.TryGetValue(n.Id, out var visual) &&
                visual.Model.Op == n.Op && visual.Model.Inputs.SequenceEqual(n.Inputs)) && SameGroupPins(k, visibleNodes);
        if (!sameTopology)
        {
            FinishDrag(commit: false);
            CancelConnectionDrag();
            NodeCanvas.Children.Clear();
            _grid = new GraphSceneLayer { GridOnly = true, DataContext = null, IsHitTestVisible = false };
            NodeCanvas.Children.Add(_grid);
            _viewport.SetGrid(_grid);
            _nodeVisuals.Clear();
            _groupOutputs.Clear();
            _wireVisuals.Clear();
            _visualKernelId = k.Id;
            _visualPackRevision = vm.PackRevision;
            foreach (var n in visibleNodes)
            {
                var panel = new StackPanel { Spacing = 0 };
                var title = new TextBlock
                {
                    Tag = n.Id,
                    TextWrapping = TextWrapping.Wrap,
                    FontWeight = FontWeight.SemiBold,
                    Foreground = this.FindResource("EffectForegroundBrush") as IBrush ?? Brushes.White
                };
                ToolTip.SetTip(title, OpDescription(n.Op));
                var header = new Border
                {
                    Padding = new Thickness(8, 6),
                    CornerRadius = CardFrame.HeaderRadius,
                    Background = this.FindResource("EffectBorderBrush") as IBrush ?? Brushes.Gray,
                    Child = title,
                    IsVisible = n.Op != GpuOp.Reroute
                };
                panel.Children.Add(header);
                if (GpuOperatorNames.IsMissing(n.Op)) panel.Children.Add(MissingOperatorPanel(n.Op));

                var output = PortButton("gpu-output");
                var outputLabel = PortLabel();
                outputLabel.HorizontalAlignment = Avalonia.Layout.HorizontalAlignment.Right;
                outputLabel.IsVisible = n.Op != GpuOp.Reroute;
                var outputRow = new Grid
                {
                    ColumnDefinitions = new ColumnDefinitions("*,Auto"),
                    Background = Brushes.Transparent,
                    VerticalAlignment = Avalonia.Layout.VerticalAlignment.Top
                };
                outputRow.Children.Add(outputLabel);
                Grid.SetColumn(output, 1);
                outputRow.Children.Add(output);
                outputRow.IsVisible = !GpuVariables.HasNoOutput(n.Op) && n.Op != GpuOp.Group;

                var destinationLabel = PortLabel();
                destinationLabel.IsVisible = false;

                var inputsPanel = new StackPanel { Spacing = 4 };
                var inputs = new Button[GpuGraphLayout.InputCount(n)];
                var inputLabels = new TextBlock[inputs.Length];
                for (var i = 0; i < inputs.Length; i++)
                {
                    var input = i;
                    inputs[i] = PortButton("gpu-input-" + i);
                    inputs[i].Click += (_, _) => Run(() =>
                    {
                        if (_wireSource is null) { SelectVisualNode(n.Id); return; }
                        vm.Edit(new() { Action = "connect", KernelId = k.Id, NodeId = n.Id, SourceId = _wireSource, Input = input });
                        _wireSource = null;
                    });
                    inputLabels[i] = PortLabel();
                    inputLabels[i].Margin = new Thickness(4, 0, 0, 0);
                    inputLabels[i].IsVisible = n.Op != GpuOp.Reroute;
                    var row = new Grid { ColumnDefinitions = new ColumnDefinitions("Auto,*,Auto") };
                    row.Children.Add(inputs[i]);
                    Grid.SetColumn(inputLabels[i], 1);
                    row.Children.Add(inputLabels[i]);
                    if (n.Op != GpuOp.Reroute && n.Op != GpuOp.Constant &&
                        string.IsNullOrEmpty(n.Inputs.ElementAtOrDefault(i)) &&
                        i != GpuGoalLowering.EaseInput(n.Op) &&
                        GpuOperationRegistry.GetDefaultInputs(n.Op, n.Type).ElementAtOrDefault(i) is { } inputDef &&
                        (inputDef.DefaultType == GpuType.Float || n.Op is GpuOp.Choose or GpuOp.SetVariable && inputDef.DefaultType != GpuType.Bool))
                    {
                        var initialVal = n.InputDefaults is not null && i < n.InputDefaults.Count && n.InputDefaults[i].Count > 0
                            ? n.InputDefaults[i][0]
                            : (inputDef.DefaultValue.Count > 0 ? inputDef.DefaultValue[0] : 0d);
                        var box = new TextBox
                        {
                            Text = NumberText.Show(initialVal, CultureInfo.InvariantCulture, whole: inputDef.DefaultType is GpuType.Int or GpuType.UInt),
                            Width = 52,
                            FontSize = 10,
                            MinHeight = 20,
                            Padding = new Thickness(4, 1),
                            Margin = new Thickness(4, 0, 0, 0),
                            VerticalAlignment = Avalonia.Layout.VerticalAlignment.Center
                        };
                        void CommitDefault()
                        {
                            if (!NumberText.Read(box.Text, initialVal, CultureInfo.InvariantCulture, out var parsed)) return;
                            Run(() => vm.Edit(new() { Action = "update", KernelId = k.Id, Node = WithInputDefault(n, input,
                                Enumerable.Repeat(parsed, GpuOperationRegistry.Width(inputDef.DefaultType)).ToArray()) }));
                        }
                        box.LostFocus += (_, _) => CommitDefault();
                        box.KeyDown += (_, e) => { if (e.Key == Key.Enter) { CommitDefault(); e.Handled = true; } };
                        Controls.NumberDrag.Enable(box);
                        Grid.SetColumn(box, 2);
                        row.Children.Add(box);
                    }
                    inputsPanel.Children.Add(row);
                }

                var reroute = n.Op == GpuOp.Reroute;
                var portsGrid = new Grid
                {
                    ColumnDefinitions = new ColumnDefinitions(reroute ? "Auto,0,Auto" : "*,8,*"),
                    Margin = reroute ? new Thickness(10, 4, 0, 4) : new Thickness(6, 6)
                };
                if (reroute)
                {
                    // The dot in the middle draws a wire; the rest of the card moves it (#358). Wires end at the narrow input beside it.
                    output.Width = output.Height = output.MinWidth = output.MinHeight = 20;
                    output.Cursor = new Cursor(StandardCursorType.Cross);
                    outputRow.Background = null;
                    inputs[0].Width = inputs[0].MinWidth = 6;
                    inputs[0].Height = inputs[0].MinHeight = 20;
                    inputs[0].Content = null;
                    inputLabels[0].Margin = default;
                }
                portsGrid.Children.Add(inputsPanel);
                Grid.SetColumn(outputRow, 2);
                portsGrid.Children.Add(outputRow);
                var groupOutputs = n.Op == GpuOp.Group ? GroupOutputRows(k, n) : [];
                if (groupOutputs.Count > 0)
                {
                    var rows = new StackPanel { Spacing = 4 };
                    rows.Children.AddRange(groupOutputs.Select(item => item.Row));
                    Grid.SetColumn(rows, 2);
                    portsGrid.Children.Add(rows);
                }
                panel.Children.Add(portsGrid);
                if (GpuOperationRegistry.Find(n.Op) is { Grows: true } growing) panel.Children.Add(InputCountButtons(vm, k, n, growing));

                if (n.Op == GpuOp.Constant && n.Type is GpuType.Float or GpuType.Bool)
                {
                    if (n.Type == GpuType.Bool)
                    {
                        var cb = new CheckBox
                        {
                            Content = "True",
                            IsChecked = n.Value.Count > 0 && n.Value[0] != 0d,
                            Margin = new Thickness(8, 0, 8, 4)
                        };
                        cb.IsCheckedChanged += (_, _) => Run(() =>
                            vm.Edit(new() { Action = "update", KernelId = k.Id, Node = n with { Value = [cb.IsChecked == true ? 1d : 0d] } }));
                        panel.Children.Add(cb);
                    }
                    else
                    {
                        var box = new TextBox
                        {
                            Text = NumberText.Show(n.Value.Count > 0 ? n.Value[0] : 0d, CultureInfo.InvariantCulture, whole: n.Type is GpuType.Int or GpuType.UInt),
                            FontSize = 11,
                            MinHeight = 22,
                            Margin = new Thickness(8, 0, 8, 4)
                        };
                        void CommitInline()
                        {
                            if (NumberText.Read(box.Text, n.Value.Count > 0 ? n.Value[0] : 0d, CultureInfo.InvariantCulture, out var parsed))
                                Run(() => vm.Edit(new() { Action = "update", KernelId = k.Id, Node = n with { Value = [parsed] } }));
                        }
                        box.LostFocus += (_, _) => CommitInline();
                        box.KeyDown += (_, e) => { if (e.Key == Key.Enter) { CommitInline(); e.Handled = true; } };
                        panel.Children.Add(Controls.NumberDrag.Enable(box));
                    }
                }
                // Ease, Arrive and Arrive Progress pick their easing type from the EasingType enum.
                else if (GpuGoalLowering.EaseInput(n.Op) is var easeInput and >= 0 && n.Inputs.Count > easeInput &&
                         LiberaFx.Models.Graph.GraphEnumDefinition.All.TryGetValue(
                             Guid.Parse("74305ac1-91b2-4c33-8d44-00000000013a"), out var easingEnum))
                {
                    var easeTypeNode = k.Nodes.FirstOrDefault(src => src.Id == n.Inputs[easeInput] && src.Op == GpuOp.Constant);
                    if (string.IsNullOrEmpty(n.Inputs[easeInput]) || easeTypeNode is not null)
                    {
                        var currentType = easeTypeNode is not null
                            ? (easeTypeNode.Value.Count > 0 ? (int)Math.Round(easeTypeNode.Value[0]) : 0)
                            : (n.InputDefaults is not null && n.InputDefaults.Count > easeInput && n.InputDefaults[easeInput].Count > 0
                                ? (int)Math.Round(n.InputDefaults[easeInput][0]) : 0);
                        var combo = new ComboBox
                        {
                            ItemsSource = easingEnum.Values.Select(v => v.Name).ToArray(),
                            SelectedIndex = Math.Clamp(currentType, 0, easingEnum.Values.Count - 1),
                            FontSize = 11,
                            MinHeight = 22,
                            Margin = new Thickness(8, 0, 8, 4),
                            HorizontalAlignment = Avalonia.Layout.HorizontalAlignment.Stretch
                        };
                        combo.SelectionChanged += (_, _) =>
                        {
                            if (combo.SelectedIndex < 0 || combo.SelectedIndex >= easingEnum.Values.Count) return;
                            var nextVal = (double)easingEnum.Values[combo.SelectedIndex].Value;
                            if (easeTypeNode is not null)
                            {
                                if (easeTypeNode.Value.Count > 0 && Math.Abs(easeTypeNode.Value[0] - nextVal) < 1e-6) return;
                                Run(() => vm.Edit(new() { Action = "update", KernelId = k.Id, Node = easeTypeNode with { Value = [nextVal] } }));
                            }
                            else
                            {
                                Run(() => vm.Edit(new() { Action = "update", KernelId = k.Id, Node = WithInputDefault(n, easeInput, [nextVal]) }));
                            }
                        };
                        panel.Children.Add(combo);
                    }
                }

                var footer = new TextBlock
                {
                    Text = OperationDisplayName(n.Op),
                    FontSize = 11,
                    HorizontalAlignment = Avalonia.Layout.HorizontalAlignment.Center,
                    Margin = new Thickness(6, 0, 6, 5),
                    Foreground = this.FindResource("EffectMutedForegroundBrush") as IBrush ?? Brushes.Gray,
                    IsVisible = n.Op != GpuOp.Reroute
                };
                panel.Children.Add(footer);
                var pointSet = GpuGraphLayout.ShowsPointSet(n) ? AddPointSetPicture(n, title, header, panel) : null;

                var border = new Border
                {
                    Width = n.Op == GpuOp.Reroute ? 56 : 230, Child = panel, Padding = new Thickness(0),
                    CornerRadius = n.Op == GpuOp.Reroute ? new CornerRadius(14) : CardFrame.Radius,
                    Background = this.FindResource("EffectSurfaceBrush") as IBrush ?? Brushes.DimGray,
                    BorderThickness = CardFrame.Border, Tag = n.Id, Cursor = new Cursor(StandardCursorType.SizeAll)
                };
                var visual = new NodeVisual(n, border, title, output, inputs, outputLabel, destinationLabel, inputLabels)
                { CanvasOrigin = _viewport.Origin, Footer = footer, PointSet = pointSet };
                border.RenderTransform = visual.Translation;
                _nodeVisuals.Add(n.Id, visual);
                foreach (var (pin, _, dot, label) in groupOutputs)
                {
                    var part = new NodeVisual(pin, border, title, dot, [], label, destinationLabel, []) { Card = visual };
                    _groupOutputs.Add(pin.Id, part);
                    AttachOutput(part);
                }
                if (n.Op == GpuOp.Group) border.DoubleTapped += (_, e) => { if (!IsInteractiveSource(e.Source as Visual, border)) OpenGroup(n.Id); };
                border.PointerPressed += (_, e) => BeginDrag(visual, e);
                border.PointerMoved += (_, e) => MoveDrag(visual, e);
                border.PointerReleased += (_, e) => ReleaseDrag(visual, e);
                border.PointerCaptureLost += (_, _) =>
                {
                    if (_drag?.Visual == visual) FinishDrag(commit: true);
                };
                AttachOutput(visual);
                for (var i = 0; i < inputs.Length; i++) AddInputDragHandlers(visual, i);
                border.PointerEntered += (_, _) => { visual.IsHovered = true; UpdateSelectionStyles(); };
                border.PointerExited += (_, _) => { visual.IsHovered = false; UpdateSelectionStyles(); };
                border.SizeChanged += (_, _) => { _anchorsDirty = true; ScheduleFrame(); };
                NodeCanvas.Children.Add(border);
            }
            foreach (var n in visibleNodes)
                for (var input = 0; input < n.Inputs.Count; input++)
                    if (SourceVisual(n.Inputs[input]) is { } source)
                    {
                        var target = _nodeVisuals[n.Id];
                        var curve = new GpuConnectionCurve { Width = NodeCanvas.Width, Height = NodeCanvas.Height,
                            StrokeThickness = 2, IsHitTestVisible = false };
                        var wire = new WireVisual(source, target, input, curve);
                        _wireVisuals.Add(wire);
                        (source.Card ?? source).Wires.Add(wire);
                        target.Wires.Add(wire);
                        NodeCanvas.Children.Insert(1, curve);
                    }
            _anchorsDirty = true;
        }
        var destinations = _wireVisuals.ToLookup(wire => wire.Source.Model.Id);
        var modelsById = k.Nodes.ToDictionary(node => node.Id);
        var writes = k.Writes.ToLookup(write => write.Value);
        foreach (var n in visibleNodes)
        {
            var visual = _nodeVisuals[n.Id];
            visual.Model = n;
            visual.Title.Text = NodeDisplayName(n);
            visual.PointSet?.Refresh();
            if (n.Op == GpuOp.Group) { RefreshGroupCard(vm, visual); continue; }
            if (n.Op == GpuOp.Variable) visual.Footer!.Text = VariableSummary(k, n);
            var targets = destinations[n.Id].Select(wire =>
            {
                var target = modelsById[wire.Target.Model.Id];
                var input = GpuOperationRegistry.GetDefaultInputs(target.Op, target.Type).ElementAtOrDefault(wire.Input);
                return $"{NodeDisplayName(target)} / {GpuNodeCards.InputName(target.Op, wire.Input, ChoosesByBool(k, target)) ?? InputDisplayName(input?.Id ?? "input")}";
            }).Concat(writes[n.Id].Select(write =>
                LocalizationService.Shared.Get("Gpu.OutputAttributeTarget", AttributeDisplayName(write.Attribute)))).ToArray();
            var outputText = OutputDisplayName(n);
            visual.OutputLabel.Text = outputText;
            visual.DestinationLabel.IsVisible = false;
            visual.DestinationLabel.Text = targets.Length switch
            {
                0 => "",
                1 => $"→ {targets[0]}",
                _ => $"→ {LocalizationService.Shared.Get("Gpu.OutputTargetCount", targets.Length)}"
            };
            var outputDetails = targets.Length == 0 ? outputText : outputText + Environment.NewLine +
                string.Join(Environment.NewLine, targets.Select(target => $"→ {target}"));
            ToolTip.SetTip(visual.Output, outputDetails);
            if (visual.OutputLabel.Parent is Control outputRow) ToolTip.SetTip(outputRow, outputDetails);
            Avalonia.Automation.AutomationProperties.SetName(visual.Output, outputDetails);
            visual.Output.Foreground = TypeBrush(n.Type);
            for (var i = 0; i < visual.Inputs.Length; i++)
            {
                var source = k.Nodes.FirstOrDefault(x => x.Id == n.Inputs.ElementAtOrDefault(i));
                var defaults = GpuOperationRegistry.GetDefaultInputs(n.Op, n.Type);
                var descriptor = defaults.ElementAtOrDefault(i);
                visual.InputLabels[i].Text = n.Op == GpuOp.SetVariable && i == 0 && source is null ? LocalizationService.Shared.Get("Variable.Port.EveryStep") : (GpuNodeCards.InputName(n.Op, i, ChoosesByBool(k, n)) ?? InputDisplayName(descriptor?.Id ?? "input")) + (GpuOperatorNames.IsMissing(n.Op) ? $" {i + 1}" : "");
                visual.Inputs[i].Foreground = TypeBrush(source?.Type ?? descriptor?.DefaultType ?? n.Type);
            }
        }
        UpdateSelectionStyles();
        if (_drag is null) ApplySavedPositions();
        RebuildStageOutput(vm, k);
        UpdateStageOutputAnchors();
        Dispatcher.UIThread.Post(_viewport.Initialize);
        ScheduleFrame();
    }
    private void AttachOutput(NodeVisual visual)
    {
        visual.Output.AddHandler(InputElement.PointerPressedEvent, (_, e) => BeginConnectionDrag(visual, e),
            RoutingStrategies.Tunnel);
        visual.Output.AddHandler(InputElement.PointerMovedEvent, (_, e) =>
        {
            if (_connectionDrag is not { } connection || connection.Source != visual || connection.Pointer != e.Pointer) return;
            connection.Latest = e.GetPosition(NodeCanvas);
            ScheduleFrame();
            e.Handled = true;
        }, RoutingStrategies.Tunnel);
        visual.Output.AddHandler(InputElement.PointerReleasedEvent, (_, e) => ReleaseConnectionDrag(visual, e),
            RoutingStrategies.Tunnel);
        visual.Output.PointerCaptureLost += (_, _) =>
        {
            if (_connectionDrag?.Source == visual) CancelConnectionDrag();
        };
    }
    /// <summary>#359: a Select whose chooser is a Bool names its first inputs False and True.</summary>
    private static bool ChoosesByBool(KernelGraph kernel, GpuNode node) => node.Op == GpuOp.Choose &&
        kernel.Nodes.FirstOrDefault(source => source.Id == node.Inputs.FirstOrDefault())?.Type == GpuType.Bool;

    /// <summary>#359: "+" and "−" of an operator whose inputs the author adds, as on the cards of the other graphs.</summary>
    private StackPanel InputCountButtons(LiberaFx.ViewModels.Panels.GpuWorkspaceViewModel vm, KernelGraph kernel, GpuNode node, GpuOperationDescriptor operation)
    {
        LiberaFx.Views.Controls.IconButton Create(string name, LiberaFx.Models.Appearance.EditorIcon icon, string help, bool enabled, Func<GpuNode> next)
        {
            var button = new LiberaFx.Views.Controls.IconButton { Name = name, Icon = icon, IsEnabled = enabled };
            ToolTip.SetTip(button, LocalizationService.Shared.Get(help));
            Avalonia.Automation.AutomationProperties.SetName(button, LocalizationService.Shared.Get(help));
            button.Click += (_, _) => Run(() => vm.Edit(new() { Action = "update", KernelId = kernel.Id, Node = next() }));
            return button;
        }
        var count = operation.PinCount(node.Inputs.Count);
        return new StackPanel
        {
            Orientation = Avalonia.Layout.Orientation.Horizontal, Margin = new Thickness(8, 0, 8, 6), Spacing = 4,
            Children =
            {
                Create("GpuAddInputButton", LiberaFx.Models.Appearance.EditorIcon.Add, "Editor.DynamicPins.AddInput", count < operation.MaxInputs,
                    () => node with { Inputs = [.. node.Inputs, .. Enumerable.Repeat("", count + 1 - node.Inputs.Count)] }),
                Create("GpuRemoveInputButton", LiberaFx.Models.Appearance.EditorIcon.Remove, "Editor.DynamicPins.RemoveInput", count > operation.MinInputs,
                    () => node with { Inputs = node.Inputs.Take(count - 1).ToList(), InputDefaults = node.InputDefaults?.Take(count - 1).ToList() })
            }
        };
    }
    /// <summary>#320: marks a node whose operator no installed pack has, as GraphNodeView marks an unknown node (#117).</summary>
    private static Border MissingOperatorPanel(GpuOp op)
    {
        var brush = ThemeSettingsService.EditorBrush("GraphSignal");
        var panel = new Border
        {
            Name = "MissingOperatorPanel", Margin = new Thickness(8, 4), Padding = new Thickness(4, 2), CornerRadius = new CornerRadius(3),
            BorderBrush = brush, BorderThickness = new Thickness(1),
            Child = new TextBlock
            {
                Text = LocalizationService.Shared.Get("Editor.UnknownNode.Label", GpuOperatorNames.FullName(op)),
                TextWrapping = TextWrapping.Wrap, Foreground = brush, FontSize = 11
            }
        };
        ToolTip.SetTip(panel, MissingOperatorHelp(op));
        Avalonia.Automation.AutomationProperties.SetHelpText(panel, MissingOperatorHelp(op));
        return panel;
    }
    private static string MissingOperatorHelp(GpuOp op)
    {
        var name = GpuOperatorNames.FullName(op);
        if (GpuOperatorNames.IsRemoved(op)) return LocalizationService.Shared.Get("Gpu.MissingOperator.EmitterShape", name);
        return LocalizationService.Shared.Get("Gpu.MissingOperator.Help", name[..name.IndexOf('/')], name);
    }
    private static Button PortButton(string tag)
    {
        var dot = new Avalonia.Controls.Shapes.Ellipse
        {
            Width = 9,
            Height = 9,
            HorizontalAlignment = Avalonia.Layout.HorizontalAlignment.Center,
            VerticalAlignment = Avalonia.Layout.VerticalAlignment.Center,
            IsHitTestVisible = false,
            [!Avalonia.Controls.Shapes.Shape.FillProperty] = new Avalonia.Data.Binding(nameof(Avalonia.Controls.Button.Foreground))
            {
                RelativeSource = new Avalonia.Data.RelativeSource(Avalonia.Data.RelativeSourceMode.FindAncestor)
                {
                    AncestorType = typeof(Avalonia.Controls.Button)
                }
            }
        };
        return new Button
        {
            Content = dot, Tag = tag, Width = 24, Height = 24, MinWidth = 24, MinHeight = 24,
            Padding = new Thickness(0), Background = Brushes.Transparent, BorderThickness = new Thickness(0),
            Cursor = new Cursor(StandardCursorType.Hand),
            HorizontalContentAlignment = Avalonia.Layout.HorizontalAlignment.Center,
            VerticalContentAlignment = Avalonia.Layout.VerticalAlignment.Center
        };
    }
    private static TextBlock PortLabel() => new()
    {
        VerticalAlignment = Avalonia.Layout.VerticalAlignment.Center, TextTrimming = TextTrimming.CharacterEllipsis,
        IsHitTestVisible = false
    };
    private static string InputDisplayName(string id) => LocalizationService.Shared.GetOrDefault("Gpu.Input." + id, id);
    private static string AttributeDisplayName(string? id) => id is null
        ? "?"
        : LocalizationService.Shared.Get("Gpu.Attribute." + id);
    private static string UniformDisplayName(string? id) => id is null
        ? "?"
        : LocalizationService.Shared.Get("Gpu.Uniform." + id);
    // The name on a pin or in a list, without the name in the program that a node of its own shows as well.
    private static string UniformPinLabel(string id) => id == "deltaTime" ? LocalizationService.Shared.GetNodeLabel("Editor.Node.DeltaTime", "Delta Time") : UniformDisplayName(id);
    private string NodeDisplayName(GpuNode node)
    {
        if (GpuGroupCards.Is(node.Op)) return GroupDisplayName(node);
        var operation = node.Op switch
        {
            GpuOp.ReadAttribute => LocalizationService.Shared.GetNodeLabel("Gpu.ReadAttribute", "Read Attribute") + " · " +
                AttributeDisplayName(node.Attribute),
            GpuOp.ReadAttributeById => OperationDisplayName(node.Op) + " · " + AttributeDisplayName(node.Attribute),
            GpuOp.ReadParticleFound => OperationDisplayName(node.Op),
            GpuOp.ReadUniform => LocalizationService.Shared.GetNodeLabel("Gpu.ReadUniform", "Read Uniform") + " · " +
                UniformDisplayName(node.Uniform),
            GpuOp.WorldField => "◇ " + GpuWorldFields.Format(node.Resource ?? "", node.ComponentIndex ?? 0),
            GpuOp.SceneDepth or GpuOp.SceneCollide => OperationDisplayName(node.Op) + " · " + GpuSceneDepth.Format(node.Op, node.Resource ?? "", node.ComponentIndex ?? 0) + GpuCollideRadius.Suffix(node.RadiusFromSize),
            GpuOp.CollideShape when GpuCollideLowering.Valid(node) =>
                OperationDisplayName(node.Op) + " · " + GpuCollideLowering.Format((int)node.Value[0], node.Value[1] == 1, node.ComponentIndex!.Value) + GpuCollideRadius.Suffix(node.RadiusFromSize),
            GpuOp.PointSetSample => "▲ " + node.Resource + " · " + GpuPointSets.Domains[Math.Clamp(node.ComponentIndex ?? 1, 0, GpuPointSets.Domains.Count - 1)],
            GpuOp.EmitEvent when node.Resource is not null => OperationDisplayName(node.Op) + " · " + node.Resource,
            GpuOp.PointSetCount => "▲ " + node.Resource + " · " + (node.ComponentIndex == 0 ? "points" : "triangles"),
            GpuOp.PointSetRead when node.Resource is not null => OperationDisplayName(node.Op) + " · " + node.Resource,
            GpuOp.PointSetRead => OperationDisplayName(node.Op) + " · " + GpuPointSets.Attributes[Math.Clamp(node.ComponentIndex ?? 0, 0, GpuPointSets.Attributes.Count - 1)],
            _ when GpuVariables.Is(node.Op) => OperationDisplayName(node.Op) + ": " + (string.IsNullOrWhiteSpace(node.Attribute) ? "?" : node.Attribute),
            GpuOp.DecomposeTransform => OperationDisplayName(node.Op) + " · " + LocalizationService.Shared.Get("Gpu.DecomposeOutput." +
                GpuOperationRegistry.DecomposeOutputs[Math.Clamp(node.ComponentIndex ?? 0, 0, GpuOperationRegistry.DecomposeOutputs.Count - 1)]),
            GpuOp.Scalability => OperationDisplayName(node.Op) + " · " +
                string.Join(" / ", node.Value.Select(value => value.ToString("G4", System.Globalization.CultureInfo.InvariantCulture))),
            _ => OperationDisplayName(node.Op)
        };
        return $"{operation} : {GpuTypeLabel(node.Type)}";
    }
    internal static string GpuTypeLabel(GpuType type) => type switch
    {
        GpuType.Float2 => "Vector2",
        GpuType.Float3 => "Vector3",
        GpuType.Float4 => "Vector4",
        _ => type.ToString()
    };
    private static string OperationDisplayName(GpuOp operation) => operation is GpuOp.GreaterThan or GpuOp.LessThan
        ? LocalizationService.Shared.Get("Fluid.Operation." + operation) : GpuNodeCards.Name(operation) ??
            operation switch
            {
                GpuOp.ReadAttributeById => LocalizationService.Shared.GetNodeLabel("Gpu.ReadAttributeById", "Read By ID"),
                GpuOp.ReadParticleFound => LocalizationService.Shared.GetNodeLabel("Gpu.ReadParticleFound", "Exists By ID"),
                _ => null
            } ?? GpuOperationRegistry.Describe(operation).DisplayName;
    private static string OutputDisplayName(GpuNode node) => node.Op switch
    {
        GpuOp.ReadAttribute => AttributeDisplayName(node.Attribute),
        GpuOp.ReadUniform => UniformDisplayName(node.Uniform),
        _ => LocalizationService.Shared.Get("Gpu.Output")
    };
    // A Bool is a value like the others, in the colour the other graphs give it; the Signal colour is for Signals (#359).
    private static IBrush TypeBrush(GpuType type) => ThemeSettingsService.EditorBrush("GraphParameter");
    private void SelectVisualNode(string id, bool preserveGroup = false)
    {
        if (!preserveGroup || !_selectedNodes.Contains(id)) { _selectedNodes.Clear(); _selectedNodes.Add(id); }
        _selection = id;
        UpdateSelectionStyles();
        BuildInspector();
    }
    private void UpdateSelectionStyles()
    {
        FrameButton.IsEnabled = _selectedNodes.Count > 0;
        var errors = Workspace!.Diagnostics.Where(d => d.KernelId == Workspace.KernelId && d.NodeId is not null)
            .Select(d => d.NodeId!).ToHashSet();
        foreach (var visual in _nodeVisuals.Values)
            visual.Border.BorderBrush = errors.Contains(visual.Model.Id) ? Brushes.Red :
                _selectedNodes.Contains(visual.Model.Id) ? ThemeSettingsService.EditorBrush("NodeSelectedBorder") :
                ThemeSettingsService.EditorBrush(visual.IsHovered ? "CurveAxis" : "NodeBorder");
        foreach (var wire in _wireVisuals)
            wire.Curve.Stroke = errors.Contains(wire.Target.Model.Id) ? Brushes.Red : TypeBrush(wire.Source.Model.Type);
    }
    private void ApplySavedPositions()
    {
        if (Workspace?.Kernel is not { } k || _visualKernelId != k.Id) return;
        for (var i = 0; i < k.Nodes.Count; i++)
        {
            var n = k.Nodes[i];
            if (!_nodeVisuals.TryGetValue(n.Id, out var visual)) continue;
            var p = Workspace.GetPosition(n);
            visual.Position = new(p.X, p.Y);
            visual.PreviewOffset = default;
            if (!visual.AnchorInitialized)
            {
                Canvas.SetLeft(visual.Border, p.X + _viewport.Origin.X);
                Canvas.SetTop(visual.Border, p.Y + _viewport.Origin.Y);
                visual.AnchorInitialized = true;
            }
            visual.SyncTransform();
        }
        _viewport.EnsureWorldBounds(NodeBounds(_nodeVisuals.Values));
        UpdateWireGeometry(_wireVisuals);
        UpdateStageOutputAnchors();
    }
    private void ToggleNodeSelection(NodeVisual visual)
    {
        if (!_selectedNodes.Add(visual.Model.Id)) _selectedNodes.Remove(visual.Model.Id);
        _selection = _selectedNodes.LastOrDefault();
        UpdateSelectionStyles(); BuildInspector();
    }
    private void BeginDrag(NodeVisual visual, PointerPressedEventArgs e)
    {
        if (IsInteractiveSource(e.Source as Visual, visual.Border) ||
            !e.GetCurrentPoint(visual.Border).Properties.IsLeftButtonPressed) return;
        FinishDrag(commit: false);
        CancelConnectionDrag();
        Focus();
        if (e.KeyModifiers.HasFlag(KeyModifiers.Control))
        {
            ToggleNodeSelection(visual); e.Handled = true; return;
        }
        SelectVisualNode(visual.Model.Id, preserveGroup: true);
        // Coordinates belong to the stationary canvas, never the translating captured node.
        _drag = new(visual, e.Pointer, _viewport.ToGraphPoint(e.GetPosition(NodeCanvas)), e.GetPosition(this))
        { Members = _selectedNodes.Where(_nodeVisuals.ContainsKey)
            .Select(id => (_nodeVisuals[id], _nodeVisuals[id].Position)).ToArray() };
        e.Pointer.Capture(visual.Border);
        e.Handled = true;
    }
    private void MoveDrag(NodeVisual visual, PointerEventArgs e)
    {
        if (_drag is not { } drag || drag.Visual != visual || drag.Pointer != e.Pointer) return;
        UpdateDragPoint(drag, e);
        if (drag.IsDragging) ScheduleFrame();
        e.Handled = true;
    }
    private void ReleaseDrag(NodeVisual visual, PointerReleasedEventArgs e)
    {
        if (_drag is not { } drag || drag.Visual != visual || drag.Pointer != e.Pointer) return;
        UpdateDragPoint(drag, e);
        FinishDrag(commit: true);
        e.Handled = true;
    }
    private static bool IsInteractiveSource(Visual? source, Border node)
    {
        for (var current = source; current is not null && current != node; current = current.GetVisualParent())
            if (current is Avalonia.Controls.Button or TextBox or NumericUpDown or Slider or Avalonia.Controls.Primitives.SelectingItemsControl)
                return true;
        return false;
    }
    private void UpdateDragPoint(NodeDrag drag, PointerEventArgs e)
    {
        drag.Latest = _viewport.ToGraphPoint(e.GetPosition(NodeCanvas));
        var cursor = e.GetPosition(this);
        var dx = cursor.X - drag.StartView.X;
        var dy = cursor.Y - drag.StartView.Y;
        drag.IsDragging |= dx * dx + dy * dy >= 9;
    }
    private void ScheduleFrame()
    {
        if (_framePending) return;
        var top = TopLevel.GetTopLevel(this);
        if (top is null) { OnRenderFrame(default); return; }
        _framePending = true;
        top.RequestAnimationFrame(_renderFrame);
    }
    private void OnRenderFrame(TimeSpan time)
    {
        _framePending = false;
        if (_anchorsDirty) UpdatePortAnchors();
        if (_drag is { } drag) ApplyDrag(drag);
        if (_connectionDrag is { } connection)
        {
            var target = FindConnectionTarget(connection, connection.Latest);
            var stageTarget = target is null ? FindStageOutputTarget(connection, connection.Latest) : null;
            _connectionFeedback.Show(target?.Node.Inputs[target.Value.Input] ?? stageTarget?.Pin);
            var end = target is { } snap
                ? snap.Node.CanvasPosition + (Vector)snap.Node.InputAnchors[snap.Input]
                : stageTarget is { } stageSnap && _stageOutput is not null
                    ? _stageOutput.CanvasPosition + (Vector)stageSnap.Anchor
                    : connection.Latest;
            connection.Preview.SetEndpoints(connection.Source.CanvasPosition + (Vector)connection.Source.OutputAnchor, end);
        }
        UpdateInputConnectionDragFrame();
        if (_stageInputDrag is { } inputDrag && FindStageInputCard(inputDrag.Key) is { } inputCard &&
            inputCard.Anchors.TryGetValue(inputDrag.Key, out var startAnchor))
        {
            var target = FindStageInputConnectionTarget(inputDrag.Type, inputDrag.Latest);
            _connectionFeedback.Show(target?.Node.Inputs[target.Value.Input]);
            var end = target is { } snap
                ? snap.Node.CanvasPosition + (Vector)snap.Node.InputAnchors[snap.Input]
                : inputDrag.Latest;
            inputDrag.Preview.SetEndpoints(inputCard.CanvasPosition + (Vector)startAnchor, end);
        }
    }
    private void UpdatePortAnchors()
    {
        _anchorsDirty = false;
        foreach (var visual in _nodeVisuals.Values)
        {
            visual.SyncTransform();
            visual.OutputAnchor = visual.Output.TranslatePoint(
                new Point(visual.Output.Bounds.Width / 2, visual.Output.Bounds.Height / 2), visual.Border) ?? new(230, 45);
            for (var i = 0; i < visual.Inputs.Length; i++)
                visual.InputAnchors[i] = visual.Inputs[i].TranslatePoint(
                    new Point(visual.Inputs[i].Bounds.Width / 2, visual.Inputs[i].Bounds.Height / 2), visual.Border) ?? new(0, 70 + i * 27);
        }
        foreach (var pin in _groupOutputs.Values)
            pin.OutputAnchor = pin.Output.TranslatePoint(new Point(pin.Output.Bounds.Width / 2, pin.Output.Bounds.Height / 2), pin.Border) ?? new(230, 45);
        UpdateWireGeometry(_wireVisuals);
        UpdateStageOutputAnchors();
    }
    private static void UpdateWireGeometry(List<WireVisual> wires)
    {
        foreach (var wire in wires)
        {
            wire.Curve.SetEndpoints(wire.Source.CanvasPosition + (Vector)wire.Source.OutputAnchor,
                wire.Target.CanvasPosition + (Vector)wire.Target.InputAnchors[wire.Input]);
        }
    }
    private void ApplyDrag(NodeDrag drag)
    {
        if (!drag.IsDragging) return;
        var delta = (Vector)(drag.Latest - drag.Start);
        foreach (var (visual, _) in drag.Members)
        {
            visual.PreviewOffset = delta;
            visual.SyncTransform();
            UpdateWireGeometry(visual.Wires);
        }
        UpdateOutputWireGeometry();
        _viewport.EnsureWorldBounds(NodeBounds(drag.Members.Select(m => m.Visual)));
    }
    private void FinishDrag(bool commit)
    {
        if (_drag is not { } drag) return;
        ApplyDrag(drag);
        var position = drag.Visual.Origin;
        _drag = null;
        drag.Pointer.Capture(null);
        if (commit && position != drag.Original && Workspace?.KernelId is { } kernel)
        {
            var edits = drag.Members.Select(m => new GpuEdit { Action = "move", KernelId = kernel,
                NodeId = m.Visual.Model.Id, Position = new(m.Visual.Origin.X, m.Visual.Origin.Y) }).ToArray();
            Run(() => Workspace.Edit(edits[0], edits[1..]));
            ApplySavedPositions();
        }
        else
        {
            foreach (var (visual, _) in drag.Members)
            {
                visual.PreviewOffset = default;
                visual.SyncTransform();
                UpdateWireGeometry(visual.Wires);
            }
        }
    }
    private void BeginConnectionDrag(NodeVisual source, PointerPressedEventArgs e)
    {
        if (!e.GetCurrentPoint(source.Output).Properties.IsLeftButtonPressed) return;
        // The dot of a reroute covers its middle: Ctrl selects there as on any other card.
        if (source.Model.Op == GpuOp.Reroute && e.KeyModifiers.HasFlag(KeyModifiers.Control))
        {
            ToggleNodeSelection(source);
            e.Handled = true;
            return;
        }
        FinishDrag(commit: false);
        CancelConnectionDrag();
        SelectVisualNode((source.Card ?? source).Model.Id);
        _wireSource = null;
        var preview = new GpuConnectionCurve
        {
            Width = NodeCanvas.Width, Height = NodeCanvas.Height,
            Stroke = TypeBrush(source.Model.Type), StrokeThickness = 2, StrokeDashArray = new Avalonia.Collections.AvaloniaList<double> { 4, 4 },
            IsHitTestVisible = false
        };
        _connectionDrag = new(source, e.Pointer, preview, e.GetPosition(NodeCanvas))
        { Compatible = Workspace!.CompatibleInputs(source.Model.Id) };
        NodeCanvas.Children.Insert(1, preview);
        e.Pointer.Capture(source.Output);
        ScheduleFrame();
        e.Handled = true;
    }
    private void ReleaseConnectionDrag(NodeVisual source, PointerReleasedEventArgs e)
    {
        if (_connectionDrag is not { } connection || connection.Source != source || connection.Pointer != e.Pointer) return;
        var point = e.GetPosition(NodeCanvas);
        var target = FindConnectionTarget(connection, point);
        var stageTarget = target is null ? FindStageOutputTarget(connection, point) : null;
        var clicked = Math.Abs(point.X - connection.Start.X) < 4 && Math.Abs(point.Y - connection.Start.Y) < 4;
        CancelConnectionDrag();
        if (target is { } snap && Workspace?.KernelId is { } kernel)
        {
            Run(() => Workspace.Edit(new() { Action = "connect", KernelId = kernel,
                NodeId = snap.Node.Model.Id, SourceId = source.Model.Id, Input = snap.Input }));
            _wireSource = null;
        }
        else if (stageTarget is { } stageSnap && Workspace?.KernelId is { } writeKernel && Workspace.Kernel is { } currentKernel)
        {
            var existing = currentKernel.Writes.FirstOrDefault(w => w.Attribute == stageSnap.Attribute);
            Run(() => Workspace.Edit(new GpuEdit
            {
                Action = "write",
                KernelId = writeKernel,
                Write = new(existing?.Id ?? "w_" + Guid.NewGuid().ToString("N"), stageSnap.Attribute, source.Model.Id)
            }));
            _wireSource = null;
        }
        else if (clicked)
        {
            _wireSource = source.Model.Id;
            Status.Text = LocalizationService.Shared.Get("Gpu.SelectTargetInput");
        }
        else
        {
            _wireSource = null;
            OpenQuickSearchCore(_viewport.ToGraphPoint(point), source.Model.Id, source.Model.Type);
        }
        e.Handled = true;
    }
    private void CancelConnectionDrag()
    {
        _connectionFeedback.Dispose();
        if (_connectionDrag is not { } connection) return;
        _connectionDrag = null;
        NodeCanvas.Children.Remove(connection.Preview);
        connection.Pointer.Capture(null);
    }
    private (NodeVisual Node, int Input)? FindConnectionTarget(ConnectionDrag connection, Point point)
    {
        var root = TopLevel.GetTopLevel(this);
        if (root is null || NodeCanvas.TranslatePoint(point, root) is not { } pointer) return null;
        (NodeVisual Node, int Input)? best = null;
        var distance = PortSnapFeedback.AcquireRadius;
        foreach (var (id, input) in connection.Compatible)
        {
            if (!_nodeVisuals.TryGetValue(id, out var visual) || input >= visual.Inputs.Length) continue;
            var pin = visual.Inputs[input];
            if (!pin.IsEffectivelyVisible || pin.TranslatePoint(new Point(pin.Bounds.Width / 2, pin.Bounds.Height / 2), root) is not { } center) continue;
            var next = ((Vector)(center - pointer)).Length;
            if (next <= distance || best is null && ReferenceEquals(pin, _connectionFeedback.Pin) && next <= PortSnapFeedback.ReleaseRadius)
            { best = (visual, input); distance = next; }
        }
        return best;
    }
}
