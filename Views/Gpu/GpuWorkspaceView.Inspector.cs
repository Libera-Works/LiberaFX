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
using LibraGpu.Core;
using LibraGpu.Core.Fields;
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
        _selectedRenderFlow = flow; _selection = null; BuildInspector();
    }

    private void InspectTopology()
    {
        _selectedRenderFlow = "__topology__"; _selection = null; BuildInspector();
    }

    private void BuildInspector()
    {
        NodeInspector.Children.Clear();
        var vm = Workspace!;
        if (vm.Kernel is not null) _selectedRenderFlow = null;
        if (_selectedRenderFlow == "__topology__")
        {
            SelectionLabel.Text = LocalizationService.Shared.Get("SpawnableRibbon.TopologyTitle");
            WritesSeparator.IsVisible = WritesHeading.IsVisible = WritesPanel.IsVisible = BindingsPanel.IsVisible = false;
            var ownerNode = vm.Graph.Nodes.FirstOrDefault(node => node.Id == vm.ContainerId);
            var draft = ownerNode is null ? null : LiberaFx.Models.Graph.ParticleTopology.Read(ownerNode.Parameters);
            var hasRibbon = vm.State.Program.Flow.Any(f => f.Kind == FlowKind.RenderRibbon && f.RendererId is not null);
            var isTrail = vm.State.RibbonTrail is not null ||
                draft?.Topology == LiberaFx.Models.Graph.ParticleTopologyMode.Trail;
            var typeCombo = new ComboBox
            {
                ItemsSource = new[]
                {
                    LocalizationService.Shared.Get("Particle.RibbonTopology.Chain"),
                    LocalizationService.Shared.Get("Particle.RibbonTopology.Trail")
                },
                SelectedIndex = isTrail ? 1 : 0,
                IsEnabled = !vm.Graph.IsReadOnly && (draft is not null || hasRibbon) &&
                    (isTrail || vm.State.Program.Capacity <= 1_000_000)
            };
            typeCombo.SelectionChanged += (_, _) =>
            {
                var wantTrail = typeCombo.SelectedIndex == 1;
                if (wantTrail == isTrail) return;
                if (draft is not null && ownerNode is not null)
                {
                    Run(() => vm.Graph.SetParticleTopology(ownerNode,
                        LiberaFx.Models.Graph.ParticleTopology.Encode(draft with
                        {
                            Topology = wantTrail
                                ? LiberaFx.Models.Graph.ParticleTopologyMode.Trail
                                : LiberaFx.Models.Graph.ParticleTopologyMode.Chain
                        })));
                }
                else if (hasRibbon)
                {
                    Run(() => GpuParticleEditorService.SetRibbonTrail(vm.Graph, vm.ContainerId,
                        wantTrail ? new((int)vm.State.Program.Capacity, 8, 0.1) : null));
                }
            };
            NodeInspector.Children.Add(typeCombo);
            if (isTrail && hasRibbon && vm.State.RibbonTrail is { } trailSettings)
            {
                NodeInspector.Children.Add(new TextBlock { Text = LocalizationService.Shared.GetOrDefault("Particle.TrailMaxPoints", "Trail Max Points") });
                var pointsBox = new TextBox
                {
                    Text = trailSettings.MaxPoints.ToString(CultureInfo.InvariantCulture),
                    IsEnabled = !vm.Graph.IsReadOnly
                };
                NodeInspector.Children.Add(pointsBox);
                NodeInspector.Children.Add(new TextBlock { Text = LocalizationService.Shared.GetOrDefault("Particle.TrailMinDistance", "Trail Min Distance") });
                var distBox = new TextBox
                {
                    Text = trailSettings.MinDistance.ToString(CultureInfo.InvariantCulture),
                    IsEnabled = !vm.Graph.IsReadOnly
                };
                NodeInspector.Children.Add(distBox);
                var applyTrail = Button(LocalizationService.Shared.Get("Fluid.Apply"), () => Run(() =>
                {
                    if (!int.TryParse(pointsBox.Text, NumberStyles.Integer, CultureInfo.InvariantCulture, out var pts) ||
                        !double.TryParse(distBox.Text, NumberStyles.Float, CultureInfo.InvariantCulture, out var dist))
                        throw new ArgumentException("Invalid Trail settings.");
                    GpuParticleEditorService.SetRibbonTrail(vm.Graph, vm.ContainerId,
                        new((int)vm.State.Program.Capacity, pts, dist));
                }));
                applyTrail.IsEnabled = !vm.Graph.IsReadOnly;
                NodeInspector.Children.Add(applyTrail);
            }
            var editDag = Button(LocalizationService.Shared.GetOrDefault("Particle.EditTopologyDag", "Edit Topology DAG"), () =>
                this.FindAncestorOfType<LiberaFx.Views.Graph.GraphEditorView>()?.OpenTopologyWorkspace(vm.Graph, vm.ContainerId));
            editDag.IsEnabled = !vm.Graph.IsReadOnly;
            NodeInspector.Children.Add(editDag);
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
            vm.State.Program.Flow.FirstOrDefault(f => f.Id == flow && f.Kind is FlowKind.RenderSprite or FlowKind.RenderRibbon) is { } flowStep)
        {
            SelectionLabel.Text = GpuParticleEditorService.RendererDisplayName(vm.State, flowStep);
            NodeInspector.Children.Add(RendererNameEditor(vm, flowStep));
            WritesSeparator.IsVisible = WritesHeading.IsVisible = WritesPanel.IsVisible = BindingsPanel.IsVisible = false;
            var ownerNode = vm.Graph.Nodes.FirstOrDefault(node => node.Id == vm.ContainerId);
            var draft = ownerNode is null ? null : LiberaFx.Models.Graph.ParticleTopology.Read(ownerNode.Parameters);
            var topologyLabel = vm.State.Program.SharedTopology?.Name
                ?? draft?.TopologyName
                ?? (vm.State.RibbonTrail is not null || draft is { Topology: LiberaFx.Models.Graph.ParticleTopologyMode.Trail } ? "Trail Topology" : null)
                ?? (vm.State.Program.SharedTopology is not null || draft is not null || flowStep.Kind == FlowKind.RenderRibbon ? "Topology" : null);
            NodeInspector.Children.Add(new TextBlock
            {
                Text = LocalizationService.Shared.Get("SpawnableRibbon.TopologyTitle")
            });
            var options = topologyLabel is not null ? new[] { "(None)", topologyLabel } : new[] { "(None)" };
            var currentIndex = topologyLabel is not null &&
                (flowStep.Kind == FlowKind.RenderRibbon || flowStep.TopologyId is not null) ? 1 : 0;
            var topologyCombo = new ComboBox
            {
                ItemsSource = options,
                SelectedIndex = currentIndex,
                IsEnabled = !vm.Graph.IsReadOnly && topologyLabel is not null
            };
            topologyCombo.SelectionChanged += (_, _) =>
            {
                if (topologyCombo.SelectedIndex == currentIndex) return;
                if (topologyCombo.SelectedIndex == 1 && flowStep.Kind == FlowKind.RenderSprite &&
                    vm.State.Program.SharedTopology is null)
                {
                    Run(() => GpuParticleEditorService.AddSharedRibbonToBillboard(vm.Graph, vm.ContainerId));
                }
                else if (topologyCombo.SelectedIndex == 0 && flowStep.Kind == FlowKind.RenderRibbon &&
                         vm.State.Program.SharedTopology is not null)
                {
                    Run(() => GpuParticleEditorService.RemoveSharedRibbonSprite(vm.Graph, vm.ContainerId));
                }
            };
            NodeInspector.Children.Add(topologyCombo);
            if (flowStep.Kind == FlowKind.RenderRibbon)
            {
                var modeCombo = new ComboBox
                {
                    ItemsSource = new[]
                    {
                        LocalizationService.Shared.Get("Particle.RibbonModeSingle"),
                        LocalizationService.Shared.Get("Particle.RibbonModeCross")
                    },
                    SelectedIndex = vm.State.RibbonMode == "Cross" ? 1 : 0,
                    IsEnabled = !vm.Graph.IsReadOnly
                };
                modeCombo.SelectionChanged += (_, _) =>
                {
                    var mode = modeCombo.SelectedIndex == 1 ? "Cross" : "Single";
                    if (mode == (vm.State.RibbonMode ?? "Single")) return;
                    Run(() => GpuParticleEditorService.SetRibbonMode(vm.Graph, vm.ContainerId, mode));
                };
                NodeInspector.Children.Add(modeCombo);
            }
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
        BindingsPanel.IsVisible = n is null && vm.Kernel is null;
        if (n is null) return;
        var type = new ComboBox
        {
            ItemsSource = Enum.GetValues<GpuType>().Where(t => t != GpuType.Quaternion).ToArray(),
            ItemTemplate = new Avalonia.Controls.Templates.FuncDataTemplate<GpuType>((t, _) => new TextBlock { Text = GpuTypeLabel(t) }),
            SelectedItem = n.Type
        };
        if (n.Op == GpuOp.SampleFlowMap)
            NodeInspector.Children.Add(new TextBlock { Text = LocalizationService.Shared.Get("Gpu.FlowMapTypeFromInput") });
        else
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
        // W6-1: World Field reads a Field of the effect's Field graph; the output decides the type.
        var worldOutputs = GpuWorldFields.Outputs.OrderBy(pair => pair.Value).Select(pair => pair.Key).ToArray();
        var worldFieldBox = new ComboBox { ItemsSource = vm.Graph.WorldFieldNames(), SelectedItem = n.Resource, IsEnabled = !vm.Graph.IsReadOnly };
        var worldOutputBox = new ComboBox
        {
            ItemsSource = worldOutputs,
            SelectedItem = GpuWorldFields.Outputs.FirstOrDefault(pair => pair.Value == (n.ComponentIndex ?? 0)).Key,
            IsEnabled = !vm.Graph.IsReadOnly
        };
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
                ? GpuWorldFields.Outputs[output] : n.ComponentIndex;
            var nextType = n.Op == GpuOp.SampleFlowMap
                ? n.Type
                : n.Op == GpuOp.WorldField ? GpuWorldFields.Type(nextSelector ?? 0)
                : n.Op == GpuOp.FieldInside ? GpuType.Bool
                : n.Op == GpuOp.SampleField
                    ? fields.FirstOrDefault(field => field.Name == nextField) is { } chosen ? GpuFieldSlots.ValueType(chosen) : n.Type
                : n.Op == GpuOp.ReadAttributeById && nextAttr is not null
                    ? vm.State.Program.Attributes.FirstOrDefault(a => a.Id == nextAttr)?.Type ?? n.Type
                    : (GpuType)type.SelectedItem!;
            var updated = n with
            {
                Type = nextType,
                Value = n.Op == GpuOp.Constant ? ReadConstantValues(nextType) : n.Value,
                Attribute = nextAttr,
                Uniform = n.Op == GpuOp.ReadUniform ? uniform.SelectedItem as string : n.Uniform,
                ComponentIndex = n.Op == GpuOp.Component ? Math.Clamp(component.SelectedIndex, 0, 3) : nextSelector,
                Resource = n.Op == GpuOp.SampleFlowMap ? flowMap.SelectedItem as string
                    : n.Op == GpuOp.WorldField ? worldFieldBox.SelectedItem as string ?? n.Resource : nextField ?? n.Resource,
                SourceSpan = null
            };
            if (updated != n)
                vm.Edit(new() { Action = "update", KernelId = vm.KernelId, Node = updated });
        });

        if (n.Op == GpuOp.Constant)
            RebuildConstantInputs(n.Type, n.Value, CommitInspector);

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
        worldOutputBox.SelectionChanged += (_, _) => CommitInspector();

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
    private void BuildBindings()
    {
        BindingsPanel.Children.Clear();
        var vm = Workspace!;
        var customNameInput = new TextBox { PlaceholderText = "Custom attribute name", IsEnabled = !vm.Graph.IsReadOnly };
        var customTypeInput = new ComboBox
        {
            ItemsSource = new[] { GpuType.Float, GpuType.Float2, GpuType.Float3, GpuType.Float4 },
            SelectedItem = GpuType.Float,
            IsEnabled = !vm.Graph.IsReadOnly
        };
        BindingsPanel.Children.Add(customNameInput);
        BindingsPanel.Children.Add(customTypeInput);
        BindingsPanel.Children.Add(Button(LocalizationService.Shared.Get("Gpu.AddCustomAttribute"), () => Run(() =>
        {
            var rawName = customNameInput.Text?.Trim();
            var attrName = !string.IsNullOrEmpty(rawName)
                ? rawName
                : Enumerable.Range(0, 10000)
                    .Select(i => $"Custom{i}")
                    .First(candidate => !vm.State.Program.Attributes.Any(a => a.Id == candidate));
            var attrType = customTypeInput.SelectedItem is GpuType selected ? selected : GpuType.Float;
            vm.Edit(new GpuEdit { Action = "attribute-add", Attribute = new AttributeDeclaration(attrName, attrType) });
        })));

        BindingsPanel.Children.Add(Button(LocalizationService.Shared.Get("Gpu.AddFlowMap"), () =>
        {
            var resource = new ResourceDeclaration
            {
                Id = "flowmap_" + Guid.NewGuid().ToString("N"),
                Kind = ResourceKind.FlowMap2D,
                FlowMap = new()
            };
            vm.Edit(new() { Action = "resource", Resource = resource });
        }));
        foreach (var flow in vm.State.Program.Flow.Where(f => f.Kind == FlowKind.RenderSprite))
        {
            var settings = vm.State.RendererSettings.GetValueOrDefault(flow.Id) ?? new GpuRendererSettings();
            BindingsPanel.Children.Add(new TextBlock
            {
                Text = GpuParticleEditorService.RendererDisplayName(vm.State, flow),
                TextWrapping = TextWrapping.Wrap
            });
            var presets = new[] { "builtin:unlit-alpha", "builtin:unlit-additive" };
            var material = new ComboBox
            {
                ItemsSource = new[] { LocalizationService.Shared.Get("Gpu.MaterialAlpha"),
                    LocalizationService.Shared.Get("Gpu.MaterialAdditive") },
                SelectedIndex = Array.IndexOf(presets, settings.Material)
            };
            BindingsPanel.Children.Add(material);
            BindingsPanel.Children.Add(new TextBlock { Text = LocalizationService.Shared.Get("Gpu.DrawSizeMultiplier") });
            var scale = new TextBox { Text = settings.SizeScale.ToString("G", CultureInfo.InvariantCulture) };
            BindingsPanel.Children.Add(scale);
            BindingsPanel.Children.Add(Button(LocalizationService.Shared.Get("Gpu.ApplyRenderer"), () =>
                vm.Edit(new()
                {
                    Action = "renderer", NodeId = flow.Id, Material = presets[material.SelectedIndex],
                    SizeScale = double.Parse(scale.Text!, CultureInfo.InvariantCulture)
                })));
        }
        foreach (var resource in vm.State.Program.Resources)
        {
            BindingsPanel.Children.Add(new TextBlock { Text = LocalizationService.Shared.Get("Gpu.TextureBinding") + " : " + resource.Id,
                TextWrapping = TextWrapping.Wrap });
            if (resource.Kind == ResourceKind.FlowMap2D && resource.FlowMap is { } settings)
            {
                BindingsPanel.Children.Add(new TextBlock
                {
                    Text = LocalizationService.Shared.Get("Gpu.FlowMapLinearHint"),
                    TextWrapping = TextWrapping.Wrap
                });
                var axes = Enum.GetValues<GpuAxis>();
                var axisU = new ComboBox { ItemsSource = axes, SelectedItem = settings.AxisU };
                var axisV = new ComboBox { ItemsSource = axes, SelectedItem = settings.AxisV };
                BindingsPanel.Children.Add(new TextBlock { Text = LocalizationService.Shared.Get("Gpu.FlowMapAxisU") });
                BindingsPanel.Children.Add(axisU);
                BindingsPanel.Children.Add(new TextBlock { Text = LocalizationService.Shared.Get("Gpu.FlowMapAxisV") });
                BindingsPanel.Children.Add(axisV);
                var minimumU = new TextBox { Text = settings.WorldMinimumU.ToString("G", CultureInfo.InvariantCulture) };
                var maximumU = new TextBox { Text = settings.WorldMaximumU.ToString("G", CultureInfo.InvariantCulture) };
                var minimumV = new TextBox { Text = settings.WorldMinimumV.ToString("G", CultureInfo.InvariantCulture) };
                var maximumV = new TextBox { Text = settings.WorldMaximumV.ToString("G", CultureInfo.InvariantCulture) };
                foreach (var (label, field) in new[]
                {
                    (LocalizationService.Shared.Get("Gpu.FlowMapMinimumU"), minimumU),
                    (LocalizationService.Shared.Get("Gpu.FlowMapMaximumU"), maximumU),
                    (LocalizationService.Shared.Get("Gpu.FlowMapMinimumV"), minimumV),
                    (LocalizationService.Shared.Get("Gpu.FlowMapMaximumV"), maximumV)
                })
                {
                    BindingsPanel.Children.Add(new TextBlock { Text = label });
                    BindingsPanel.Children.Add(field);
                }
                BindingsPanel.Children.Add(Button(LocalizationService.Shared.Get("Gpu.ApplyFlowMap"), () =>
                    vm.Edit(new()
                    {
                        Action = "resource",
                        Resource = resource with
                        {
                            FlowMap = settings with
                            {
                                AxisU = (GpuAxis)axisU.SelectedItem!,
                                AxisV = (GpuAxis)axisV.SelectedItem!,
                                WorldMinimumU = double.Parse(minimumU.Text!, CultureInfo.InvariantCulture),
                                WorldMaximumU = double.Parse(maximumU.Text!, CultureInfo.InvariantCulture),
                                WorldMinimumV = double.Parse(minimumV.Text!, CultureInfo.InvariantCulture),
                                WorldMaximumV = double.Parse(maximumV.Text!, CultureInfo.InvariantCulture)
                            }
                        },
                        AssetPath = vm.State.ResourceAssetPaths.GetValueOrDefault(resource.Id)
                    })));
            }
            if (resource.Kind == ResourceKind.Texture2D)
            {
                var producers = GpuProgramDeliveryService.Containers(vm.Graph.CreateCurrentSnapshot())
                    .Where(node => node.Id != vm.ContainerId && GpuParticleEditorService.ReadState(node).Fluid2D is not null).ToArray();
                if (producers.Length != 0)
                {
                    BindingsPanel.Children.Add(new TextBlock { Text = LocalizationService.Shared.Get("Fluid.GeneratedSource") });
                    var current = vm.State.GeneratedResources?.GetValueOrDefault(resource.Id);
                    var selection = new ComboBox
                    {
                        ItemsSource = producers.Select(node => node.Name + " · DyeOutput").ToArray(),
                        SelectedIndex = Math.Max(0, Array.FindIndex(producers, node => node.Id == current?.ProducerNodeId)),
                        IsEnabled = !vm.Graph.IsReadOnly
                    };
                    BindingsPanel.Children.Add(selection);
                    var outputs = new[] { "DyeOutput", "ColorOutput", "FieldOutput" };
                    var output = new ComboBox { ItemsSource = outputs, SelectedIndex = Math.Max(0, Array.IndexOf(outputs, current?.OutputId)), IsEnabled = !vm.Graph.IsReadOnly };
                    BindingsPanel.Children.Add(output);
                    BindingsPanel.Children.Add(Button(LocalizationService.Shared.Get("Fluid.BindGeneratedSource"), () =>
                        vm.Edit(new()
                        {
                            Action = "resource", Resource = resource,
                            GeneratedResource = new(producers[selection.SelectedIndex].Id, outputs[output.SelectedIndex])
                        })));
                }
            }
            var path = new TextBox { Text = vm.State.ResourceAssetPaths.GetValueOrDefault(resource.Id) ?? "",
                PlaceholderText = LocalizationService.Shared.Get("Gpu.TexturePathHint") };
            BindingsPanel.Children.Add(path);
            BindingsPanel.Children.Add(Button(LocalizationService.Shared.Get("Gpu.BindTexture"), () => vm.Edit(new()
            {
                Action = "resource", Resource = resource, AssetPath = path.Text ?? ""
            })));
        }
        if (vm.State.Fluid2D is null) BuildFieldBindings(vm);
    }

    private static string FieldSummary(FieldDescriptor field) =>
        $"{LocalizationService.Shared.Get("Field.Semantic." + field.Semantic)} · {field.ValueType} · " +
        $"{LocalizationService.Shared.Get("Field.Unit." + field.Unit)} · {LocalizationService.Shared.Get("Field.OutOfBounds." + field.OutOfBounds)}";

    // Fields this GPU Particle reads (#82): pick a Fluid 2D in the same scope and one of its field outputs.
    private void BuildFieldBindings(GpuWorkspaceViewModel vm)
    {
        BindingsPanel.Children.Add(new TextBlock
        {
            Text = LocalizationService.Shared.Get("Field.Title"), FontWeight = FontWeight.SemiBold, Margin = new(0, 12, 0, 0)
        });
        BindingsPanel.Children.Add(new TextBlock { Text = LocalizationService.Shared.Get("Field.Hint"), TextWrapping = TextWrapping.Wrap });
        var snapshot = vm.Graph.CreateCurrentSnapshot();
        var providers = GpuProgramDeliveryService.Containers(snapshot)
            .Where(node => node.Id != vm.ContainerId && GpuParticleEditorService.ReadState(node).Fluid2D is not null).ToArray();
        var policies = Enum.GetValues<FieldOutOfBounds>().Where(policy => policy != FieldOutOfBounds.Default).ToArray();
        foreach (var field in vm.State.Program.Fields ?? [])
        {
            var provider = providers.FirstOrDefault(node => node.Id == field.Provider?.ProducerNodeId);
            BindingsPanel.Children.Add(new TextBlock
            {
                Text = $"{field.Name} ← {(provider?.Name ?? LocalizationService.Shared.Get("Field.ProviderMissing"))} · " +
                    LocalizationService.Shared.Get("Field.Output." + field.Provider?.OutputId),
                TextWrapping = TextWrapping.Wrap, Margin = new(0, 6, 0, 0)
            });
            BindingsPanel.Children.Add(new TextBlock { Text = FieldSummary(field), TextWrapping = TextWrapping.Wrap, Opacity = .75 });
            var policy = new ComboBox
            {
                ItemsSource = policies.Select(value => LocalizationService.Shared.Get("Field.OutOfBounds." + value)).ToArray(),
                SelectedIndex = Math.Max(0, Array.IndexOf(policies, field.OutOfBounds)), IsEnabled = !vm.Graph.IsReadOnly
            };
            policy.SelectionChanged += (_, _) =>
            {
                if (policy.SelectedIndex >= 0 && policies[policy.SelectedIndex] != field.OutOfBounds)
                    Run(() => vm.Edit(new() { Action = "field-update", Field = field with { OutOfBounds = policies[policy.SelectedIndex] } }));
            };
            BindingsPanel.Children.Add(new TextBlock { Text = LocalizationService.Shared.Get("Field.OutOfBoundsLabel") });
            BindingsPanel.Children.Add(policy);
            BindingsPanel.Children.Add(Button(LocalizationService.Shared.Get("Field.Remove"), () =>
                vm.Edit(new() { Action = "field-remove", Field = field })));
        }
        if (vm.Graph.IsReadOnly) return;
        if (providers.Length == 0)
        {
            BindingsPanel.Children.Add(new TextBlock { Text = LocalizationService.Shared.Get("Field.NoProvider"), TextWrapping = TextWrapping.Wrap });
            return;
        }
        var outputs = FieldProviders.Fluid2D;
        var source = new ComboBox { ItemsSource = providers.Select(node => node.Name).ToArray(), SelectedIndex = 0 };
        var output = new ComboBox
        {
            ItemsSource = outputs.Select(item => LocalizationService.Shared.Get("Field.Output." + item.OutputId)).ToArray(), SelectedIndex = 0
        };
        var name = new TextBox { Text = "velocity", PlaceholderText = LocalizationService.Shared.Get("Field.NameHint") };
        output.SelectionChanged += (_, _) =>
        {
            if (output.SelectedIndex >= 0) name.Text = outputs[output.SelectedIndex].OutputId.ToLowerInvariant();
        };
        BindingsPanel.Children.Add(new TextBlock { Text = LocalizationService.Shared.Get("Field.Provider"), Margin = new(0, 8, 0, 0) });
        BindingsPanel.Children.Add(source);
        BindingsPanel.Children.Add(new TextBlock { Text = LocalizationService.Shared.Get("Field.OutputLabel") });
        BindingsPanel.Children.Add(output);
        BindingsPanel.Children.Add(new TextBlock { Text = LocalizationService.Shared.Get("Field.Name") });
        BindingsPanel.Children.Add(name);
        BindingsPanel.Children.Add(Button(LocalizationService.Shared.Get("Field.Add"), () => vm.Edit(new()
        {
            Action = "field-add",
            Field = FieldProviders.Describe(outputs[output.SelectedIndex], providers[source.SelectedIndex].Id, (name.Text ?? "").Trim())
        })));
    }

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
            if (Workspace?.State.Fluid2D is not null &&
                !shortcuts.Matches("undo", e) && !shortcuts.Matches("redo", e))
            {
                return;
            }
            if (shortcuts.Matches("undo", e)) Workspace?.Graph.History.Undo();
            else if (shortcuts.Matches("redo", e)) Workspace?.Graph.History.Redo();
            else if (shortcuts.Matches("graph.delete", e)) DeleteSelection();
            else if (shortcuts.Matches("graph.copy", e)) await CopySelectionAsync(false);
            else if (shortcuts.Matches("graph.cut", e)) await CopySelectionAsync(true);
            else if (shortcuts.Matches("graph.paste", e)) await PasteAsync();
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
            var file = await top.StorageProvider.SaveFilePickerAsync(new()
            {
                Title = "GPU source export (not runtime execution)",
                SuggestedFileName = GpuParticleEditorService.SafeFileName(vm.State.Program.Id) + "." + format,
                DefaultExtension = format,
                FileTypeChoices = [new FilePickerFileType(format) { Patterns = ["*." + format] }]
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
}
