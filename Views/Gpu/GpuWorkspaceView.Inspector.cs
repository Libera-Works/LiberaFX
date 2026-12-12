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
using LiberaGpu.Core;
using LiberaGpu.Core.Fields;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Panels;

namespace LiberaFx.Views.Gpu;

public partial class GpuWorkspaceView : UserControl
{
    private Control RendererNameEditor(LiberaFx.ViewModels.Panels.GpuWorkspaceViewModel vm, FlowStep flow)
    {
        var label = LocalizationService.Shared.Get("Gpu.RendererName");
        var original = GpuParticleEditorService.RendererName(vm.State, flow);
        var name = new TextBox
        {
            Name = "GpuRendererNameEditor", Text = original ?? "", MaxLength = 128,
            PlaceholderText = GpuParticleEditorService.RendererTypeName(vm.State, flow),
            IsEnabled = !vm.Graph.IsReadOnly && vm.Graph.Nodes.FirstOrDefault(node => node.Id == vm.ContainerId) is
                { IsLocked: false } owner && !owner.IsParameterLocked(GpuParticleEditorService.ParameterId)
        };
        Avalonia.Automation.AutomationProperties.SetName(name, label);
        void Commit()
        {
            var node = vm.Graph.Nodes.FirstOrDefault(node => node.Id == vm.ContainerId);
            if (node is null) return;
            var current = GpuParticleEditorService.ReadState(node);
            var target = current.Program.Flow.FirstOrDefault(item => item.Id == flow.Id);
            if (target is null || GpuParticleEditorService.RendererName(current, target) != original) return;
            var next = string.IsNullOrWhiteSpace(name.Text) ? null : name.Text.Trim();
            GpuParticleEditorService.SetRendererName(vm.Graph, vm.ContainerId, flow.Id, next);
        }
        name.LostFocus += (_, _) => Run(Commit);
        name.KeyDown += (_, e) => { if (e.Key == Key.Enter) { Run(Commit); e.Handled = true; } };
        var panel = new StackPanel { Spacing = 4 };
        panel.Children.Add(new TextBlock { Text = label });
        panel.Children.Add(name);
        return panel;
    }

    private void InspectRenderFlow(string flow)
    {
        _selectedRenderFlow = flow; _selectedLocalFields = false; _selectedConstraints = false; _selectedRibbonId = null; _selection = null; BuildInspector(); BuildFlow();
    }

    private void BuildInspector()
    {
        BuildInspectorContent();
        SyncExternalInspector(true);
    }

    private void BuildInspectorContent()
    {
        NodeInspector.Children.Clear();
        var vm = Workspace!;
        if (vm.Kernel is not null) { _selectedRenderFlow = null; _selectedLocalFields = false; _selectedConstraints = false; }
        if (_selectedLocalFields && !vm.State.IsFluid)
        {
            InspectLocalFields(vm);
            return;
        }
        if (_selectedConstraints && !vm.State.IsFluid)
        {
            InspectConstraints(vm);
            return;
        }
        if (_selectedRenderFlow is { } spawnFlowId &&
            vm.State.Program.Flow.FirstOrDefault(f => f.Id == spawnFlowId && f.Kind == FlowKind.Spawn) is { } spawnFlow)
        {
            SelectionLabel.Text = "Spawn";
            WritesSeparator.IsVisible = WritesHeading.IsVisible = WritesPanel.IsVisible = BindingsPanel.IsVisible = false;
            AddEmitterShapeControls(NodeInspector, vm, spawnFlow);
            return;
        }
        if (_selectedRenderFlow is { } flow &&
            vm.State.Program.Flow.FirstOrDefault(f => f.Id == flow && f.Kind == FlowKind.RenderSprite) is { } flowStep)
        {
            SelectionLabel.Text = GpuParticleEditorService.RendererDisplayName(vm.State, flowStep);
            NodeInspector.Children.Add(RendererNameEditor(vm, flowStep));
            WritesSeparator.IsVisible = WritesHeading.IsVisible = WritesPanel.IsVisible = BindingsPanel.IsVisible = false;
            if (flowStep.Kind == FlowKind.RenderSprite)
            {
                NodeInspector.Children.Add(new LiberaFx.Views.Graph.ParticleMaterialBindingsView(vm.Graph, vm.ContainerId, flow));
            }
            return;
        }
        var n = vm.Kernel?.Nodes.FirstOrDefault(n => n.Id == _selection);
        SelectionLabel.Text = n is null ? LocalizationService.Shared.Get("Gpu.SelectVisualNode") : NodeDisplayName(n);
        ToolTip.SetTip(SelectionLabel, n?.Id);
        WritesSeparator.IsVisible = WritesHeading.IsVisible = WritesPanel.IsVisible = false;
        BindingsPanel.IsVisible = false;
        if (n is null) return;
        var type = new ComboBox
        {
            ItemsSource = Enum.GetValues<GpuType>().Where(t => t != GpuType.Quaternion).ToArray(),
            ItemTemplate = new Avalonia.Controls.Templates.FuncDataTemplate<GpuType>((t, _) => new TextBlock { Text = GpuTypeLabel(t) }),
            SelectedItem = n.Type
        };
        if (n.Op == GpuOp.SampleFlowMap)
            NodeInspector.Children.Add(new TextBlock { Text = LocalizationService.Shared.Get("Gpu.FlowMapTypeFromInput") });
        else if (n.Op != GpuOp.Scalability) // #109: always Float
        {
            NodeInspector.Children.Add(new TextBlock { Text = LocalizationService.Shared.Get("Gpu.ResultType") });
            NodeInspector.Children.Add(type);
        }
        var constantPanel = new StackPanel { Spacing = 4 };
        var componentBoxes = new List<TextBox>();
        CheckBox? boolBox = null;
        static int ConstantComponentCount(GpuType gpuType) => gpuType switch
        {
            GpuType.Float2 => 2,
            GpuType.Float3 => 3,
            GpuType.Float4 => 4,
            _ => 1
        };
        static string[] ConstantComponentLabels(GpuType gpuType) => gpuType switch
        {
            GpuType.Float2 => ["X", "Y"],
            GpuType.Float3 => ["X", "Y", "Z"],
            GpuType.Float4 => ["X", "Y", "Z", "W"],
            _ => ["Value"]
        };
        List<double> ReadConstantValues(GpuType gpuType)
        {
            if (gpuType == GpuType.Bool)
                return [boolBox?.IsChecked == true ? 1d : 0d];
            var count = ConstantComponentCount(gpuType);
            var list = new List<double>(count);
            for (var i = 0; i < count; i++)
            {
                var raw = i < componentBoxes.Count ? componentBoxes[i].Text : null;
                var fallback = i < n.Value.Count ? n.Value[i] : 0d;
                list.Add(double.TryParse(raw, NumberStyles.Float, CultureInfo.InvariantCulture, out var parsed) ? parsed : fallback);
            }
            return list;
        }
        void RebuildConstantInputs(GpuType gpuType, IReadOnlyList<double> values, Action onCommit)
        {
            constantPanel.Children.Clear();
            componentBoxes.Clear();
            boolBox = null;
            if (gpuType == GpuType.Bool)
            {
                boolBox = new CheckBox
                {
                    Content = "True",
                    IsChecked = values.Count > 0 && values[0] != 0d
                };
                boolBox.IsCheckedChanged += (_, _) => onCommit();
                constantPanel.Children.Add(boolBox);
                return;
            }
            var labels = ConstantComponentLabels(gpuType);
            for (var i = 0; i < labels.Length; i++)
            {
                var box = new TextBox
                {
                    Text = (i < values.Count ? values[i] : 0d).ToString("G", CultureInfo.InvariantCulture),
                    HorizontalAlignment = Avalonia.Layout.HorizontalAlignment.Stretch
                };
                box.LostFocus += (_, _) => onCommit();
                box.KeyDown += (_, e) => { if (e.Key == Key.Enter) { onCommit(); e.Handled = true; } };
                componentBoxes.Add(box);
                if (labels.Length == 1)
                {
                    constantPanel.Children.Add(box);
                }
                else
                {
                    var row = new Grid { ColumnDefinitions = new ColumnDefinitions("20,*"), ColumnSpacing = 6 };
                    row.Children.Add(new TextBlock
                    {
                        Text = labels[i],
                        VerticalAlignment = Avalonia.Layout.VerticalAlignment.Center,
                        FontWeight = FontWeight.SemiBold
                    });
                    Grid.SetColumn(box, 1);
                    row.Children.Add(box);
                    constantPanel.Children.Add(row);
                }
            }
        }
        if (n.Op == GpuOp.Constant)
        {
            NodeInspector.Children.Add(new TextBlock { Text = LocalizationService.Shared.Get("Gpu.ConstantComponents") });
            NodeInspector.Children.Add(constantPanel);
        }
        // Scalability (#109): one value per quality tier, Low .. Cinematic.
        var tierBoxes = new List<TextBox>();
        if (n.Op == GpuOp.Scalability)
        {
            for (var tier = 0; tier < GpuScalabilityLowering.TierCount; tier++)
            {
                var box = new TextBox
                {
                    Text = (tier < n.Value.Count ? n.Value[tier] : 0d).ToString("G", CultureInfo.InvariantCulture),
                    IsEnabled = !vm.Graph.IsReadOnly
                };
                tierBoxes.Add(box);
                var row = new Grid { ColumnDefinitions = new ColumnDefinitions("80,*"), ColumnSpacing = 6 };
                row.Children.Add(new TextBlock { Text = GpuScalabilityLowering.TierNames[tier], VerticalAlignment = Avalonia.Layout.VerticalAlignment.Center });
                Grid.SetColumn(box, 1);
                row.Children.Add(box);
                NodeInspector.Children.Add(row);
            }
        }
        List<double> ReadTierValues() => tierBoxes.Select((box, tier) =>
            double.TryParse(box.Text, NumberStyles.Float, CultureInfo.InvariantCulture, out var parsed) && double.IsFinite(parsed)
                ? parsed : tier < n.Value.Count ? n.Value[tier] : 0d).ToList();
        var attr = new ComboBox { ItemsSource = ParticleAbi.Attributes.Select(a => a.Id).ToArray(), SelectedItem = n.Attribute };
        if (n.Op is GpuOp.ReadAttribute or GpuOp.ReadAttributeById) NodeInspector.Children.Add(attr);
        var uniform = new ComboBox { ItemsSource = ParticleAbi.Uniforms.Keys.ToArray(), SelectedItem = n.Uniform };
        if (n.Op == GpuOp.ReadUniform) NodeInspector.Children.Add(uniform);
        var flowMap = new ComboBox
        {
            ItemsSource = vm.State.Program.Resources.Where(resource => resource.Kind == ResourceKind.FlowMap2D)
                .Select(resource => resource.Id).ToArray(),
            SelectedItem = n.Resource
        };
        if (n.Op == GpuOp.SampleFlowMap)
        {
            NodeInspector.Children.Add(new TextBlock { Text = LocalizationService.Shared.Get("Gpu.FlowMapResource") });
            NodeInspector.Children.Add(flowMap);
        }
        var fields = vm.State.Program.Fields ?? [];
        var fieldBox = new ComboBox
        {
            ItemsSource = fields.Select(field => field.Name).ToArray(),
            SelectedItem = n.Resource,
            IsEnabled = !vm.Graph.IsReadOnly
        };
        if (n.Op is GpuOp.SampleField or GpuOp.FieldInside)
        {
            NodeInspector.Children.Add(new TextBlock { Text = LocalizationService.Shared.Get("Field.Sampled") });
            NodeInspector.Children.Add(fieldBox);
            if (fields.FirstOrDefault(field => field.Name == n.Resource) is { } sampled)
                NodeInspector.Children.Add(new TextBlock { Text = FieldSummary(sampled), TextWrapping = TextWrapping.Wrap });
        }
        var component = new ComboBox
        {
            ItemsSource = new[] { "0 (X)", "1 (Y)", "2 (Z)", "3 (W)" },
            SelectedIndex = Math.Clamp(n.ComponentIndex ?? 0, 0, 3)
        };
        if (n.Op == GpuOp.Component) { NodeInspector.Children.Add(new TextBlock { Text = "Component" }); NodeInspector.Children.Add(component); }
        // W6-1: World Field reads a Field of the effect's World Field graph; the output decides the type.
        var worldOutputs = GpuWorldFields.Outputs.OrderBy(pair => pair.Value).Select(pair => pair.Key).ToArray();
        var worldFieldBox = new ComboBox { ItemsSource = vm.Graph.ReadableFieldNames(vm.ContainerId), SelectedItem = n.Resource, IsEnabled = !vm.Graph.IsReadOnly };
        var worldOutputBox = new ComboBox
        {
            ItemsSource = worldOutputs,
            SelectedItem = GpuWorldFields.Outputs.FirstOrDefault(pair => pair.Value == (n.ComponentIndex ?? 0)).Key,
            IsEnabled = !vm.Graph.IsReadOnly
        };
        // W7c: Collide reads a Scene Depth Field and returns the corrected position, velocity or the hit flag.
        var collideFieldBox = new ComboBox { ItemsSource = vm.Graph.SceneDepthNames(), SelectedItem = n.Resource, IsEnabled = !vm.Graph.IsReadOnly };
        var collideOutputBox = new ComboBox
        {
            ItemsSource = GpuSceneDepth.CollideOutputs.OrderBy(pair => pair.Value).Select(pair => pair.Key).ToArray(),
            SelectedItem = GpuSceneDepth.CollideOutputs.FirstOrDefault(pair => pair.Value == (n.ComponentIndex ?? 0)).Key,
            IsEnabled = !vm.Graph.IsReadOnly
        };
        // Point Sets: Sample and Info name a Point Set of the Attribute Graph and a pick (vertex / surface, or points /
        // triangles); Read Point Attributes picks the attribute, which decides the type.
        var pointSetBox = new ComboBox { ItemsSource = vm.Graph.PointSetNames(), SelectedItem = n.Resource, IsEnabled = !vm.Graph.IsReadOnly };
        var pointSetPicks = n.Op == GpuOp.PointSetCount
            ? new[] { LocalizationService.Shared.Get("PointSet.PointCount"), LocalizationService.Shared.Get("PointSet.PrimitiveCount") }
            : new[] { "Vertex", "Surface", "Curve", "Sweep", "Uniform" }.Select(pick => LocalizationService.Shared.Get("PointSet.Domain." + pick)).ToArray();
        var pickCount = pointSetPicks.Length - 1;
        var pointSetPickBox = new ComboBox { ItemsSource = pointSetPicks, SelectedIndex = Math.Clamp(n.ComponentIndex ?? 1, 0, pickCount), IsEnabled = !vm.Graph.IsReadOnly };
        // The built-in attributes, then the user attributes (#107) the Point Attributes cards declare.
        var userColumns = vm.Graph.PointAttributeColumnList();
        var attributeItems = GpuPointSets.Attributes.Concat(userColumns.Select(column => $"{column.Name} ({column.Type})")).ToArray();
        var attributeIndex = GpuPointSets.IsUserRead(n)
            ? Math.Max(0, userColumns.ToList().FindIndex(column => column.Name == n.Resource)) + GpuPointSets.Attributes.Count
            : Math.Clamp(n.ComponentIndex ?? 0, 0, GpuPointSets.Attributes.Count - 1);
        if (GpuPointSets.IsUserRead(n) && userColumns.All(column => column.Name != n.Resource))
        {
            // A name no card declares any more stays selectable, so the node keeps it until the user picks another.
            attributeItems = [.. attributeItems, $"{n.Resource} ({GpuPointSets.UserTypeNames[GpuPointSets.UserWidth(n.Type) - 1]})"];
            attributeIndex = attributeItems.Length - 1;
        }
        var pointSetAttributeBox = new ComboBox { ItemsSource = attributeItems, SelectedIndex = attributeIndex, IsEnabled = !vm.Graph.IsReadOnly };
        // Selected user column (name, type) or null for a built-in attribute.
        (string Name, GpuType Type)? SelectedUserAttribute()
        {
            var index = pointSetAttributeBox.SelectedIndex - GpuPointSets.Attributes.Count;
            if (index < 0) return null;
            if (index < userColumns.Count) return (userColumns[index].Name, GpuPointSets.UserType(userColumns[index].Width));
            return GpuPointSets.IsUserRead(n) ? (n.Resource!, n.Type) : null;
        }
        var pointSetPick = n.ComponentIndex ?? 1;
        var pointSetStreamBox = new NumericUpDown { Minimum = 0, Maximum = 1000, Increment = 1, FormatString = "0",
            Value = (decimal)(n.Value.Count == 1 && pointSetPick <= 1 ? n.Value[0] : 0), IsEnabled = !vm.Graph.IsReadOnly };
        // A sweep's seconds (#105 curve picks).
        var pointSetDurationBox = new NumericUpDown { Minimum = 0.01m, Maximum = 100000, Increment = 0.1m, FormatString = "0.###",
            Value = (decimal)(n.Value.Count == 1 && pointSetPick == 3 ? n.Value[0] : 1), IsEnabled = !vm.Graph.IsReadOnly };
        if (n.Op is GpuOp.PointSetSample or GpuOp.PointSetCount)
        {
            NodeInspector.Children.Add(new TextBlock { Text = LocalizationService.Shared.Get("PointSet.PointSet") });
            NodeInspector.Children.Add(pointSetBox);
            NodeInspector.Children.Add(new TextBlock { Text = LocalizationService.Shared.Get(n.Op == GpuOp.PointSetCount ? "PointSet.Node.Info" : "PointSet.Domain") });
            NodeInspector.Children.Add(pointSetPickBox);
        }
        if (n.Op == GpuOp.PointSetSample)
        {
            if (pointSetPick <= 1)
            {
                NodeInspector.Children.Add(new TextBlock { Text = LocalizationService.Shared.Get("PointSet.Stream") });
                NodeInspector.Children.Add(pointSetStreamBox);
            }
            else if (pointSetPick == 3)
            {
                NodeInspector.Children.Add(new TextBlock { Text = LocalizationService.Shared.Get("PointSet.Duration") });
                NodeInspector.Children.Add(pointSetDurationBox);
            }
            NodeInspector.Children.Add(new TextBlock { Text = LocalizationService.Shared.Get("PointSet.Help.Sample"), TextWrapping = TextWrapping.Wrap });
        }
        if (n.Op == GpuOp.PointSetRead)
        {
            NodeInspector.Children.Add(new TextBlock { Text = LocalizationService.Shared.Get("PointSet.Attribute") });
            NodeInspector.Children.Add(pointSetAttributeBox);
            NodeInspector.Children.Add(new TextBlock { Text = LocalizationService.Shared.Get("PointSet.Help.Read"), TextWrapping = TextWrapping.Wrap });
        }
        if (n.Op == GpuOp.SceneCollide)
        {
            NodeInspector.Children.Add(new TextBlock { Text = LocalizationService.Shared.Get("Field.SceneDepthField") });
            NodeInspector.Children.Add(collideFieldBox);
            NodeInspector.Children.Add(new TextBlock { Text = LocalizationService.Shared.Get("Field.WorldOutput") });
            NodeInspector.Children.Add(collideOutputBox);
            NodeInspector.Children.Add(new TextBlock { Text = LocalizationService.Shared.Get("Field.CollideHelp"), TextWrapping = TextWrapping.Wrap });
        }
        if (n.Op == GpuOp.WorldField)
        {
            NodeInspector.Children.Add(new TextBlock { Text = LocalizationService.Shared.Get("Field.WorldField") });
            NodeInspector.Children.Add(worldFieldBox);
            NodeInspector.Children.Add(new TextBlock { Text = LocalizationService.Shared.Get("Field.WorldOutput") });
            NodeInspector.Children.Add(worldOutputBox);
        }

        if (n.Op == GpuOp.FCurve)
        {
            NodeInspector.Children.Add(new TextBlock { Text = "F-Curve (double-click to add, right-click/Del to remove)" });
            var curveCanvas = new GpuCurveCanvas { Curve = n.Curve ?? GpuCurveData.DefaultLinear() };
            NodeInspector.Children.Add(curveCanvas);

            var keyTimeBox = new TextBox();
            var keyValueBox = new TextBox();
            var interpBox = new ComboBox
            {
                ItemsSource = new[] { "Cubic", "Linear", "Constant" }
            };
            var syncingCurveUi = false;
            void SyncSelectedKeyUi()
            {
                syncingCurveUi = true;
                try
                {
                    var key = curveCanvas.SelectedKey;
                    keyTimeBox.Text = key?.Time.ToString("0.###", CultureInfo.InvariantCulture) ?? "0";
                    keyValueBox.Text = key?.Value.ToString("0.###", CultureInfo.InvariantCulture) ?? "0";
                    interpBox.SelectedIndex = key is null ? 0 : Math.Clamp(key.Interpolation, 0, 2);
                }
                finally { syncingCurveUi = false; }
            }
            SyncSelectedKeyUi();
            curveCanvas.SelectionChanged += SyncSelectedKeyUi;

            void CommitCurve(GpuCurveData updatedCurve) => Run(() =>
            {
                var updated = n with { Curve = updatedCurve, SourceSpan = null };
                if (updated != n)
                    vm.Edit(new() { Action = "update", KernelId = vm.KernelId, Node = updated });
            });
            curveCanvas.CurveCommitted += CommitCurve;

            void ApplySelectedKeyFields()
            {
                if (syncingCurveUi || curveCanvas.SelectedKey is not { } key) return;
                if (!double.TryParse(keyTimeBox.Text, NumberStyles.Float, CultureInfo.InvariantCulture, out var t)) t = key.Time;
                if (!double.TryParse(keyValueBox.Text, NumberStyles.Float, CultureInfo.InvariantCulture, out var v)) v = key.Value;
                var interp = Math.Clamp(interpBox.SelectedIndex, 0, 2);
                curveCanvas.UpdateSelectedKey(key with { Time = t, Value = v, Interpolation = interp });
            }
            keyTimeBox.LostFocus += (_, _) => ApplySelectedKeyFields();
            keyTimeBox.KeyDown += (_, e) => { if (e.Key == Key.Enter) { ApplySelectedKeyFields(); e.Handled = true; } };
            keyValueBox.LostFocus += (_, _) => ApplySelectedKeyFields();
            keyValueBox.KeyDown += (_, e) => { if (e.Key == Key.Enter) { ApplySelectedKeyFields(); e.Handled = true; } };
            interpBox.SelectionChanged += (_, _) => ApplySelectedKeyFields();

            var keyRow = new StackPanel { Orientation = Avalonia.Layout.Orientation.Horizontal, Spacing = 6 };
            keyRow.Children.Add(new TextBlock { Text = "T", VerticalAlignment = Avalonia.Layout.VerticalAlignment.Center });
            keyTimeBox.Width = 64;
            keyRow.Children.Add(keyTimeBox);
            keyRow.Children.Add(new TextBlock { Text = "V", VerticalAlignment = Avalonia.Layout.VerticalAlignment.Center });
            keyValueBox.Width = 64;
            keyRow.Children.Add(keyValueBox);
            keyRow.Children.Add(interpBox);
            NodeInspector.Children.Add(keyRow);

            var presetRow = new StackPanel { Orientation = Avalonia.Layout.Orientation.Horizontal, Spacing = 6 };
            presetRow.Children.Add(Button("0→1", () => curveCanvas.SetPreset([new(0, 0), new(1, 1)])));
            presetRow.Children.Add(Button("1→0", () => curveCanvas.SetPreset([new(0, 1), new(1, 0)])));
            presetRow.Children.Add(Button("0→1→0", () => curveCanvas.SetPreset([new(0, 0), new(0.5, 1), new(1, 0)])));
            NodeInspector.Children.Add(presetRow);
        }

        void CommitInspector() => Run(() =>
        {
            var nextAttr = n.Op is GpuOp.ReadAttribute or GpuOp.ReadAttributeById ? attr.SelectedItem as string : n.Attribute;
            var nextField = n.Op is GpuOp.SampleField or GpuOp.FieldInside ? fieldBox.SelectedItem as string : null;
            var nextSelector = n.Op == GpuOp.WorldField && worldOutputBox.SelectedItem is string output
                ? GpuWorldFields.Outputs[output]
                : n.Op == GpuOp.SceneCollide && collideOutputBox.SelectedItem is string collideOutput
                    ? GpuSceneDepth.CollideOutputs[collideOutput]
                : n.Op is GpuOp.PointSetSample or GpuOp.PointSetCount ? Math.Clamp(pointSetPickBox.SelectedIndex, 0, pickCount)
                : n.Op == GpuOp.PointSetRead ? SelectedUserAttribute() is null ? Math.Clamp(pointSetAttributeBox.SelectedIndex, 0, GpuPointSets.Attributes.Count - 1) : null
                : n.ComponentIndex;
            var nextType = n.Op == GpuOp.SampleFlowMap
                ? n.Type
                : n.Op == GpuOp.WorldField ? GpuWorldFields.Type(nextSelector ?? 0)
                : n.Op == GpuOp.SceneCollide ? GpuSceneDepth.Type(n.Op, nextSelector ?? 0)
                : n.Op == GpuOp.PointSetRead ? SelectedUserAttribute()?.Type ?? GpuPointSets.AttributeType(nextSelector ?? 0)
                : n.Op == GpuOp.PointSetSample ? GpuType.Float4
                : n.Op == GpuOp.PointSetCount ? GpuType.Float
                : n.Op == GpuOp.FieldInside ? GpuType.Bool
                : n.Op == GpuOp.SampleField
                    ? fields.FirstOrDefault(field => field.Name == nextField) is { } chosen ? GpuFieldSlots.ValueType(chosen) : n.Type
                : n.Op == GpuOp.ReadAttributeById && nextAttr is not null
                    ? vm.State.Program.Attributes.FirstOrDefault(a => a.Id == nextAttr)?.Type ?? n.Type
                    : (GpuType)type.SelectedItem!;
            var updated = n with
            {
                Type = nextType,
                Value = n.Op == GpuOp.Constant ? ReadConstantValues(nextType)
                    : n.Op == GpuOp.Scalability ? ReadTierValues()
                    : n.Op == GpuOp.PointSetSample ? nextSelector switch
                    {
                        <= 1 => pointSetStreamBox.Value is { } stream && stream > 0 ? [(double)stream] : [],
                        3 => [(double)(pointSetDurationBox.Value ?? 1)],
                        _ => []
                    } : n.Value,
                Attribute = nextAttr,
                Uniform = n.Op == GpuOp.ReadUniform ? uniform.SelectedItem as string : n.Uniform,
                ComponentIndex = n.Op == GpuOp.Component ? Math.Clamp(component.SelectedIndex, 0, 3) : nextSelector,
                Resource = n.Op == GpuOp.SampleFlowMap ? flowMap.SelectedItem as string
                    : n.Op == GpuOp.WorldField ? worldFieldBox.SelectedItem as string ?? n.Resource
                    : n.Op == GpuOp.SceneCollide ? collideFieldBox.SelectedItem as string ?? n.Resource
                    : n.Op is GpuOp.PointSetSample or GpuOp.PointSetCount ? pointSetBox.SelectedItem as string ?? n.Resource
                    : n.Op == GpuOp.PointSetRead ? SelectedUserAttribute()?.Name
                    : nextField ?? n.Resource,
                SourceSpan = null
            };
            if (updated != n)
                vm.Edit(new() { Action = "update", KernelId = vm.KernelId, Node = updated });
        });

        if (n.Op == GpuOp.Constant)
            RebuildConstantInputs(n.Type, n.Value, CommitInspector);
        foreach (var box in tierBoxes)
        {
            box.LostFocus += (_, _) => CommitInspector();
            box.KeyDown += (_, e) => { if (e.Key == Key.Enter) { CommitInspector(); e.Handled = true; } };
        }

        type.SelectionChanged += (_, _) =>
        {
            if (n.Op == GpuOp.Constant && type.SelectedItem is GpuType nextType)
                RebuildConstantInputs(nextType, ReadConstantValues(nextType), CommitInspector);
            CommitInspector();
        };
        attr.SelectionChanged += (_, _) => CommitInspector();
        uniform.SelectionChanged += (_, _) => CommitInspector();
        flowMap.SelectionChanged += (_, _) => CommitInspector();
        fieldBox.SelectionChanged += (_, _) => CommitInspector();
        component.SelectionChanged += (_, _) => CommitInspector();
        worldFieldBox.SelectionChanged += (_, _) => CommitInspector();
        pointSetBox.SelectionChanged += (_, _) => CommitInspector();
        pointSetPickBox.SelectionChanged += (_, _) => CommitInspector();
        pointSetAttributeBox.SelectionChanged += (_, _) => CommitInspector();
        pointSetStreamBox.ValueChanged += (_, _) => CommitInspector();
        pointSetDurationBox.ValueChanged += (_, _) => CommitInspector();
        worldOutputBox.SelectionChanged += (_, _) => CommitInspector();
        collideFieldBox.SelectionChanged += (_, _) => CommitInspector();
        collideOutputBox.SelectionChanged += (_, _) => CommitInspector();

        for (var i = 0; i < n.Inputs.Count; i++)
        {
            var input = i;
            NodeInspector.Children.Add(Button("Disconnect input " + input, () =>
                vm.Edit(new() { Action = "disconnect", KernelId = vm.KernelId, NodeId = n.Id, Input = input })));
        }
        NodeInspector.Children.Add(Button(LocalizationService.Shared.Get("Gpu.RemoveNode"), () =>
            vm.Edit(new() { Action = "remove", KernelId = vm.KernelId, NodeId = n.Id })));
    }
    private void BuildWrites()
    {
        WritesPanel.Children.Clear();
        var vm = Workspace!;
        if (vm.Kernel is not { } k) return;
        if (k.Stage == KernelStage.Update)
        {
            var customAge = k.Writes.Any(w => w.Attribute == "Age");
            WritesPanel.Children.Add(new TextBlock
            {
                Text = LocalizationService.Shared.Get(customAge ? "Gpu.AgeMode.Custom" : "Gpu.AgeMode.Auto"),
                TextWrapping = TextWrapping.Wrap
            });
            if (!customAge)
            {
                var customize = Button(LocalizationService.Shared.Get("Gpu.CustomizeAgeUpdate"), () =>
                {
                    var ageId = "n_" + Guid.NewGuid().ToString("N");
                    var dtId = "n_" + Guid.NewGuid().ToString("N");
                    var addId = "n_" + Guid.NewGuid().ToString("N");
                    vm.Edit(
                        new GpuEdit { Action = "add", KernelId = k.Id, Position = new(60, 40), Node = new() { Id = ageId, Op = GpuOp.ReadAttribute, Type = GpuType.Float, Attribute = "Age" } },
                        new GpuEdit { Action = "add", KernelId = k.Id, Position = new(60, 120), Node = new() { Id = dtId, Op = GpuOp.ReadUniform, Type = GpuType.Float, Uniform = "deltaTime" } },
                        new GpuEdit { Action = "add", KernelId = k.Id, Position = new(280, 80), Node = new() { Id = addId, Op = GpuOp.Add, Type = GpuType.Float, Inputs = [ageId, dtId] } },
                        new GpuEdit { Action = "write", KernelId = k.Id, Write = new("w_" + Guid.NewGuid().ToString("N"), "Age", addId) }
                    );
                });
                customize.IsEnabled = !vm.Graph.IsReadOnly;
                WritesPanel.Children.Add(customize);
            }
        }
        WritesPanel.Children.Add(new TextBlock
        {
            Text = LocalizationService.Shared.Get("Gpu.CustomAttributes"),
            Margin = new Thickness(0, 6, 0, 2),
            FontWeight = FontWeight.SemiBold
        });
        var customSlots = new[] { "Custom0", "Custom1", "Custom2" };
        foreach (var slot in customSlots)
        {
            var slotId = slot;
            var isActive = _visibleOutputAttributes.Contains(slotId) ||
                           k.Writes.Any(w => w.Attribute == slotId) ||
                           k.Nodes.Any(n => n.Op == GpuOp.ReadAttribute && n.Attribute == slotId);
            if (!isActive) continue;
            var row = new Grid { ColumnDefinitions = new ColumnDefinitions("*,Auto,Auto"), ColumnSpacing = 6 };
            var labelBox = new TextBox
            {
                Text = _customAttributeLabels.TryGetValue(slotId, out var customLabel) ? customLabel : "",
                PlaceholderText = slotId,
                IsEnabled = !vm.Graph.IsReadOnly
            };
            labelBox.LostFocus += (_, _) =>
            {
                var trimmed = labelBox.Text?.Trim() ?? "";
                if (string.IsNullOrEmpty(trimmed)) _customAttributeLabels.Remove(slotId);
                else _customAttributeLabels[slotId] = trimmed;
                if (Workspace?.Kernel is { } current)
                {
                    RebuildStageOutput(Workspace, current);
                    _anchorsDirty = true;
                    ScheduleFrame();
                }
            };
            Grid.SetColumn(labelBox, 0);
            row.Children.Add(labelBox);
            var typeLabel = new TextBlock
            {
                Text = $"({slotId} : {GpuTypeLabel(GpuType.Float)})",
                VerticalAlignment = Avalonia.Layout.VerticalAlignment.Center
            };
            Grid.SetColumn(typeLabel, 1);
            row.Children.Add(typeLabel);
            var removeCustom = Button("×", () =>
            {
                _visibleOutputAttributes.Remove(slotId);
                _customAttributeLabels.Remove(slotId);
                var write = k.Writes.FirstOrDefault(w => w.Attribute == slotId);
                if (write is not null)
                {
                    vm.Edit(new GpuEdit { Action = "write-remove", KernelId = k.Id, NodeId = write.Id });
                }
                else if (Workspace?.Kernel is { } current)
                {
                    RebuildStageOutput(Workspace, current);
                    _anchorsDirty = true;
                    ScheduleFrame();
                    BuildWrites();
                }
            });
            removeCustom.IsEnabled = !vm.Graph.IsReadOnly;
            Grid.SetColumn(removeCustom, 2);
            row.Children.Add(removeCustom);
            WritesPanel.Children.Add(row);
        }
        foreach (var customAttr in vm.State.Program.Attributes.Where(a => !ParticleAbi.IsBuiltinAttribute(a.Id)))
        {
            var attrId = customAttr.Id;
            var row = new Grid { ColumnDefinitions = new ColumnDefinitions("*,Auto,Auto"), ColumnSpacing = 6 };
            var renameBox = new TextBox
            {
                Text = attrId,
                PlaceholderText = attrId,
                IsEnabled = !vm.Graph.IsReadOnly
            };
            renameBox.LostFocus += (_, _) =>
            {
                var nextId = renameBox.Text?.Trim() ?? "";
                if (string.IsNullOrEmpty(nextId) || string.Equals(nextId, attrId, StringComparison.Ordinal))
                {
                    renameBox.Text = attrId;
                    return;
                }
                Run(() => vm.Edit(new GpuEdit { Action = "attribute-rename", NodeId = attrId, Text = nextId }));
            };
            Grid.SetColumn(renameBox, 0);
            row.Children.Add(renameBox);
            var typeLabel = new TextBlock
            {
                Text = $"({GpuTypeLabel(customAttr.Type)})",
                VerticalAlignment = Avalonia.Layout.VerticalAlignment.Center
            };
            Grid.SetColumn(typeLabel, 1);
            row.Children.Add(typeLabel);
            var removeCustom = Button("×", () => Run(() =>
                vm.Edit(new GpuEdit { Action = "attribute-remove", NodeId = attrId })));
            removeCustom.IsEnabled = !vm.Graph.IsReadOnly;
            Grid.SetColumn(removeCustom, 2);
            row.Children.Add(removeCustom);
            WritesPanel.Children.Add(row);
        }
        var customNameBox = new TextBox
        {
            PlaceholderText = LocalizationService.Shared.Get("Gpu.CustomAttributeName"),
            IsEnabled = !vm.Graph.IsReadOnly
        };
        var customTypeBox = new ComboBox
        {
            ItemsSource = Enum.GetValues<GpuType>().Where(t => t != GpuType.Quaternion).ToArray(),
            ItemTemplate = new Avalonia.Controls.Templates.FuncDataTemplate<GpuType>((t, _) => new TextBlock { Text = GpuTypeLabel(t) }),
            SelectedItem = GpuType.Float,
            IsEnabled = !vm.Graph.IsReadOnly
        };
        WritesPanel.Children.Add(customNameBox);
        WritesPanel.Children.Add(customTypeBox);
        var addCustom = Button(LocalizationService.Shared.Get("Gpu.AddCustomAttribute"), () => Run(() =>
        {
            var rawName = customNameBox.Text?.Trim();
            var attrName = !string.IsNullOrEmpty(rawName)
                ? rawName
                : Enumerable.Range(0, 10000)
                    .Select(i => $"Custom{i}")
                    .First(candidate => !vm.State.Program.Attributes.Any(a => a.Id == candidate));
            var attrType = customTypeBox.SelectedItem is GpuType selected ? selected : GpuType.Float;
            vm.Edit(new GpuEdit { Action = "attribute-add", Attribute = new AttributeDeclaration(attrName, attrType) });
        }));
        addCustom.IsEnabled = !vm.Graph.IsReadOnly;
        WritesPanel.Children.Add(addCustom);
        var aliveToggle = new CheckBox
        {
            Content = LocalizationService.Shared.GetOrDefault("Gpu.Attribute.Alive", "Alive"),
            IsChecked = _visibleOutputAttributes.Contains("Alive") || k.Writes.Any(w => w.Attribute == "Alive")
        };
        aliveToggle.IsCheckedChanged += (_, _) =>
        {
            if (aliveToggle.IsChecked == true) _visibleOutputAttributes.Add("Alive");
            else _visibleOutputAttributes.Remove("Alive");
            if (Workspace?.Kernel is { } current)
            {
                RebuildStageOutput(Workspace, current);
                _anchorsDirty = true;
                ScheduleFrame();
            }
        };
        WritesPanel.Children.Add(aliveToggle);
    }
    private void RefreshDiagnostics()
    {
        if (Workspace is not { } vm) return;
        DiagnosticText.Text = string.Join("\n", vm.Diagnostics.Select(d =>
            $"{d.Code} · {d.KernelId}/{d.NodeId}/{d.PinId}\n{d.Message}" +
            (d.Span is { } span ? $" [text {span.Start}:{span.Length}]" : "")));
        if (LiberaFx.Models.Graph.ParticleTopology.Read(vm.Graph.Nodes.FirstOrDefault(node => node.Id == vm.ContainerId)?.Parameters) is not null)
            DiagnosticText.Text += (DiagnosticText.Text.Length == 0 ? "" : "\n") +
               LocalizationService.Shared.Get("Particle.TopologyDraftWarning");
        var hasDiagnostics = !string.IsNullOrWhiteSpace(DiagnosticText.Text);
        DiagnosticsSeparator.IsVisible = DiagnosticsHeading.IsVisible = DiagnosticText.IsVisible = hasDiagnostics;
    }
    private static string FieldSummary(FieldDescriptor field) =>
        $"{LocalizationService.Shared.Get("Field.Semantic." + field.Semantic)} · {field.ValueType} · " +
        $"{LocalizationService.Shared.Get("Field.Unit." + field.Unit)} · {LocalizationService.Shared.Get("Field.OutOfBounds." + field.OutOfBounds)}";

    private void OnTextChanged(object? sender, TextChangedEventArgs e)
    {
        if (_refreshing || Workspace is not { Kernel: { } k } vm) return;
        var text = KernelText.Text ?? "";
        // TextChanged can arrive after the refresh guard has ended.
        if (text == _displayedText) return;
        _displayedText = text;
        _drafting = true;
        try { Run(() => vm.Edit(new() { Action = "draft", KernelId = k.Id, Text = text })); }
        finally { _drafting = false; }
    }
    private void OnApplyText(object? sender, RoutedEventArgs e) => Run(() =>
        Workspace!.Edit(new() { Action = "text", KernelId = Workspace.KernelId, Text = KernelText.Text ?? "" }));
    private void OnEmitText(object? sender, RoutedEventArgs e) => Run(() =>
        Workspace!.Edit(new() { Action = "discard-draft", KernelId = Workspace.KernelId }));
    private void OnCapacity(object? sender, RoutedEventArgs e) => Run(() =>
        Workspace!.Edit(new() { Action = "capacity", Capacity = uint.Parse(Capacity.Text!, CultureInfo.InvariantCulture) }));
    private void OnCompile(object? sender, RoutedEventArgs e) => Workspace?.ValidateSources();
    private void OnUndo(object? sender, RoutedEventArgs e) => Workspace?.Graph.History.Undo();
    private void OnRedo(object? sender, RoutedEventArgs e) => Workspace?.Graph.History.Redo();
    private void OnClose(object? sender, RoutedEventArgs e) => CloseWorkspace();
    private void OnBack(object? sender, RoutedEventArgs e)
    {
        if (Workspace?.Kernel is null) CloseWorkspace();
        else { _selection = _wireSource = null; _selectedNodes.Clear(); Workspace.Back(); }
    }
    private async void OnKeyDown(object? sender, KeyEventArgs e)
    {
        try { await HandleKeyDownAsync(sender, e); }
        catch (Exception error) { Status.Text = HandlerFailure.Report(this, error, "GPU"); }
    }
    private async Task HandleKeyDownAsync(object? sender, KeyEventArgs e)
    {
        if (e.Key == Key.Escape)
        {
            if (_drag is not null) FinishDrag(commit: false);
            else if (_connectionDrag is not null) CancelConnectionDrag();
            else if (_marquee is not null) CancelMarquee();
            else OnBack(sender, new());
            e.Handled = true;
        }
        else if (!IsEditingSource(e.Source as Visual))
        {
            var shortcuts = ShortcutService.Shared;
            if (Workspace?.State.IsFluid == true &&
                !shortcuts.Matches("undo", e) && !shortcuts.Matches("redo", e))
            {
                return;
            }
            if (shortcuts.Matches("undo", e)) Workspace?.Graph.History.Undo();
            else if (shortcuts.Matches("redo", e)) Workspace?.Graph.History.Redo();
            else if (shortcuts.Matches("graph.delete", e)) DeleteSelection();
            // Handled before the await: routing has finished by the time the clipboard answers.
            else if (shortcuts.Matches("graph.copy", e)) { e.Handled = true; await CopySelectionAsync(false); }
            else if (shortcuts.Matches("graph.cut", e)) { e.Handled = true; await CopySelectionAsync(true); }
            else if (shortcuts.Matches("graph.paste", e)) { e.Handled = true; await PasteAsync(); }
            else if (shortcuts.Matches("graph.all", e))
            {
                _selectedNodes.UnionWith(_nodeVisuals.Keys); _selection = _selectedNodes.LastOrDefault();
                UpdateSelectionStyles(); BuildInspector();
            }
            else if (shortcuts.Matches("graph.search", e)) OpenQuickSearch(_viewport.LastPointer ?? _pastePosition);
            else if (e.KeyModifiers == KeyModifiers.None && Workspace?.Kernel is not null &&
                e.Key is Key.Add or Key.Subtract or Key.Multiply or Key.Divide)
            {
                var op = e.Key switch
                {
                    Key.Add => GpuOp.Add,
                    Key.Subtract => GpuOp.Sub,
                    Key.Multiply => GpuOp.Mul,
                    _ => GpuOp.Div
                };
                var pos = _viewport.LastPointer ?? _pastePosition;
                Run(() => SelectVisualNode(Workspace.Add(op, GpuType.Float, new(pos.X, pos.Y)).Id));
            }
            else if (shortcuts.Matches("graph.frame", e)) OnFrame(sender, new());
            else if (shortcuts.Matches("graph.zoomIn", e)) OnZoomIn(sender, new());
            else if (shortcuts.Matches("graph.zoomOut", e)) OnZoomOut(sender, new());
            else return;
            e.Handled = true;
        }
    }
    private static bool IsEditingSource(Visual? source)
    {
        for (var current = source; current is not null; current = current.GetVisualParent())
            if (current is TextBox or NumericUpDown or ComboBox) return true;
        return false;
    }
    private async void OnExport(object? sender, RoutedEventArgs e)
    {
        if (Workspace is not { } vm || TopLevel.GetTopLevel(this) is not { } top) return;
        try
        {
            var format = (string)ExportFormat.SelectedItem!;
            if (vm.TopologyErrorMessage is { } topologyError)
            {
                Status.Text = topologyError;
                return;
            }
            var source = GpuParticleEditorService.Export(vm.State, format);
            var extension = format == "packets" ? "packets.json" : format;
            var file = await top.StorageProvider.SaveFilePickerAsync(new()
            {
                Title = "GPU source export (not runtime execution)",
                SuggestedFileName = GpuParticleEditorService.SafeFileName(vm.State.Program.Id) + "." + extension,
                DefaultExtension = extension,
                FileTypeChoices = [new FilePickerFileType(format) { Patterns = ["*." + extension] }]
            });
            if (file is null) return;
            var destination = file.TryGetLocalPath() ?? throw new IOException("Atomic GPU export requires a local destination.");
            await GpuParticleEditorService.WriteAtomicAsync(destination, source);
            if (format != "json")
            {
                var metadata = System.Text.Json.JsonSerializer.Serialize(
                    GpuParticleEditorService.ExportMetadata(vm.State, format), GpuParticleEditorService.Json);
                await GpuParticleEditorService.WriteAtomicAsync(Path.ChangeExtension(destination, ".metadata.json"), metadata);
            }
            Status.Text = LocalizationService.Shared.Get("Gpu.ExportedSource");
        }
        catch (Exception error) when (error is IOException or InvalidDataException or UnauthorizedAccessException or GpuValidationException or ArgumentException)
        { Status.Text = error is GpuValidationException gpu ? string.Join("\n", gpu.Diagnostics.Select(d => d.Message)) : error.Message; }
    }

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
                samplingRow.Children.Add(new TextBlock { Text = "Sampling", VerticalAlignment = Avalonia.Layout.VerticalAlignment.Center });
                var samplingBox = new ComboBox
                {
                    ItemsSource = Enum.GetValues<FieldSampling>(),
                    SelectedItem = bound.Sampling,
                    IsEnabled = editable,
                    HorizontalAlignment = Avalonia.Layout.HorizontalAlignment.Stretch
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
                oobRow.Children.Add(new TextBlock { Text = "Out of Bounds", VerticalAlignment = Avalonia.Layout.VerticalAlignment.Center });
                var oobBox = new ComboBox
                {
                    ItemsSource = Enum.GetValues<FieldOutOfBounds>(),
                    SelectedItem = bound.OutOfBounds,
                    IsEnabled = editable,
                    HorizontalAlignment = Avalonia.Layout.HorizontalAlignment.Stretch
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
                timeRow.Children.Add(new TextBlock { Text = "Time", VerticalAlignment = Avalonia.Layout.VerticalAlignment.Center });
                var timeBox = new ComboBox
                {
                    ItemsSource = Enum.GetValues<FieldTime>(),
                    SelectedItem = bound.Time,
                    IsEnabled = editable,
                    HorizontalAlignment = Avalonia.Layout.HorizontalAlignment.Stretch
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
