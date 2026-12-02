using System.Globalization;
using Avalonia;
using Avalonia.Automation;
using Avalonia.Controls;
using Avalonia.Input;
using Avalonia.Input.Platform;
using Avalonia.Interactivity;
using Avalonia.Media;
using Avalonia.Platform.Storage;
using Avalonia.Threading;
using Avalonia.VisualTree;
using LibraGpu.Core;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Panels;
using LiberaFx.Views.Graph;

namespace LiberaFx.Views.Gpu;

public partial class GpuWorkspaceView : UserControl
{
    private void BuildFlow()
    {
        var vm = Workspace!;
        FlowPanel.Children.Clear();
        var topologyDraft = ParticleTopology.Read(vm.Graph.Nodes.FirstOrDefault(node => node.Id == vm.ContainerId)?.Parameters);
        var map = GpuFlowVisualization.Create(vm.State, allowSourceCompilation: topologyDraft is null);
        var resourceText = LocalizationService.Shared;
        var resources = new StackPanel { Spacing = 6 };
        resources.Children.Add(new TextBlock { Text = resourceText.Get("Gpu.ResourcesTargets"), FontWeight = FontWeight.SemiBold });
        resources.Children.Add(new TextBlock { Text = resourceText.Get("Gpu.ParticleStorage", vm.State.Program.Capacity), TextWrapping = TextWrapping.Wrap });
        foreach (var resource in vm.State.Program.Resources)
        {
            var reference = vm.State.GeneratedResources?.GetValueOrDefault(resource.Id);
            resources.Children.Add(new TextBlock
            {
                Text = $"{resource.Id} · {resource.Kind} · " + (reference is null
                    ? resourceText.Get("Gpu.ExternalResource", vm.State.ResourceAssetPaths.GetValueOrDefault(resource.Id) ?? "")
                    : resourceText.Get("Gpu.GeneratedResource", reference.ProducerNodeId, reference.OutputId)),
                TextWrapping = TextWrapping.Wrap
            });
        }
        resources.Children.Add(new TextBlock { Text = resourceText.Get("Gpu.ResourcePassAccess"), TextWrapping = TextWrapping.Wrap });
        resources.Children.Add(BuildResourcePlanEditor());
        FlowPanel.Children.Add(FluidCard(resources));
        FlowPanel.Children.Add(new TextBlock
        {
            Text = map.Summary,
            TextWrapping = TextWrapping.Wrap,
            MaxWidth = 640,
            Foreground = ThemeSettingsService.EditorBrush("GraphParameter")
        });
        if (!ParticleAuthoringCapabilities.TrailChainAvailable)
            FlowPanel.Children.Add(new TextBlock
            {
                Name = "TrailChainUnavailable",
                Text = resourceText.Get("Particle.TrailChainUnavailable"),
                TextWrapping = TextWrapping.Wrap,
                MaxWidth = 640,
                Foreground = ThemeSettingsService.EditorBrush("GraphParameter")
            });
        else
            FlowPanel.Children.Add(new ParticleTopologyEditorView(vm.Graph, vm.ContainerId));
        AddTopologyDraftNotice(vm);
        var owner = vm.Graph.Nodes.FirstOrDefault(node => node.Id == vm.ContainerId);
        var canEditShared = vm.Graph.IsRibbonAuthoringScope && !vm.Graph.IsReadOnly &&
            owner is { IsLocked: false } && !owner.IsParameterLocked(GpuParticleEditorService.ParameterId) &&
            !owner.IsParameterLocked(ParticleTopology.ParameterId);
        var topologyShown = false;
        for (var i = 0; i < map.Steps.Count; i++)
        {
            var step = map.Steps[i];
            var index = step.Index;
            var flow = step.Flow;
            if (!topologyShown && flow.Kind is (FlowKind.RenderBillboard or FlowKind.RenderRibbon))
            {
                topologyShown = true;
                var topology = new StackPanel { Spacing = 6 };
                topology.Children.Add(new TextBlock
                {
                    Text = resourceText.Get("SpawnableRibbon.TopologyTitle"),
                    FontWeight = FontWeight.SemiBold
                });
                topology.Children.Add(new TextBlock
                {
                    Text = resourceText.Get(topologyDraft is not null ? "SharedRibbon.DraftHelp" :
                        vm.State.Program.SharedTopology is null ? "SpawnableRibbon.TopologyHelp" : "Gpu.SharedSpritePending"),
                    TextWrapping = TextWrapping.Wrap
                });
                if (vm.State.Program.SharedTopology is { } sharedTopology)
                {
                    var label = resourceText.Get("Gpu.SharedTopologyName");
                    topology.Children.Add(new TextBlock { Text = label });
                    var name = new TextBox { Text = sharedTopology.Name, MaxLength = 128, IsEnabled = canEditShared };
                    AutomationProperties.SetName(name, label);
                    name.LostFocus += (_, _) => Run(() =>
                    {
                        var current = vm.Graph.Nodes.FirstOrDefault(node => node.Id == vm.ContainerId);
                        var topologyNow = current is null ? null : GpuParticleEditorService.ReadState(current).Program.SharedTopology;
                        if (topologyNow?.Id == sharedTopology.Id && topologyNow.Name == sharedTopology.Name)
                            GpuParticleEditorService.SetSharedTopologyName(vm.Graph, vm.ContainerId, name.Text ?? "");
                    });
                    topology.Children.Add(name);
                    topology.Children.Add(new TextBlock { Text = resourceText.Get("Gpu.SharedTopologyId", sharedTopology.Id) });
                }
                else if (topologyDraft is { Version: ParticleTopology.CurrentVersion } draft)
                {
                    var label = resourceText.Get("SharedRibbon.TopologyName");
                    topology.Children.Add(new TextBlock { Text = label });
                    var name = new TextBox { Text = draft.TopologyName ?? "", MaxLength = 128,
                        PlaceholderText = resourceText.Get("SharedRibbon.TopologyNameDefault"), IsEnabled = canEditShared };
                    AutomationProperties.SetName(name, label);
                    name.LostFocus += (_, _) => Run(() =>
                    {
                        var current = vm.Graph.Nodes.FirstOrDefault(node => node.Id == vm.ContainerId);
                        var now = current is null ? null : ParticleTopology.Read(current.Parameters);
                        if (current is not null && now?.TopologyId == draft.TopologyId && now.TopologyName == draft.TopologyName)
                            vm.Graph.SetParticleTopologyDraftName(current, string.IsNullOrEmpty(name.Text) ? null : name.Text);
                    });
                    topology.Children.Add(name);
                    if (draft.TopologyId != Guid.Empty)
                        topology.Children.Add(new TextBlock { Text = resourceText.Get("SharedRibbon.TopologyId", draft.TopologyId) });
                    topology.Children.Add(new TextBlock
                    {
                        Text = resourceText.Get(draft.Topology == ParticleTopologyMode.Trail
                            ? "SpawnableRibbon.TopologyTrail" : "SpawnableRibbon.TopologyChain"),
                        TextWrapping = TextWrapping.Wrap
                    });
                }
                else if (flow.Kind == FlowKind.RenderRibbon && flow.RendererId is not null)
                {
                    topology.Children.Add(new TextBlock
                    {
                        Text = resourceText.Get(vm.State.RibbonTrail is null
                            ? "SpawnableRibbon.TopologyChain" : "SpawnableRibbon.TopologyTrail"),
                        TextWrapping = TextWrapping.Wrap
                    });
                }
                var topologyActions = new WrapPanel { Orientation = Avalonia.Layout.Orientation.Horizontal };
                void AddTopologyAction(Control control)
                {
                    control.Margin = new Avalonia.Thickness(0, 0, 8, 6);
                    topologyActions.Children.Add(control);
                }
                if (vm.State.Program.SharedTopology is null && topologyDraft is { Version: ParticleTopology.CurrentVersion } activeDraft)
                {
                    var delete = Button(resourceText.Get("SharedRibbon.DeleteDraft"), () => Run(() =>
                    {
                        var current = vm.Graph.GetNode(vm.ContainerId);
                        var now = ParticleTopology.Read(current.Parameters);
                        if (now?.Version != ParticleTopology.CurrentVersion || now.TopologyId != activeDraft.TopologyId)
                            throw new InvalidOperationException(resourceText.Get("SharedRibbon.DraftUnavailable"));
                        vm.Graph.SetParticleTopology(current, ParticleTopology.Encode(null));
                    }));
                    delete.IsEnabled = canEditShared;
                    AddTopologyAction(delete);
                    var toggleDraft = Button(resourceText.Get("SpawnableRibbon.ToggleTopology"), () => Run(() =>
                    {
                        var current = vm.Graph.GetNode(vm.ContainerId);
                        var now = ParticleTopology.Read(current.Parameters);
                        if (now?.Version != ParticleTopology.CurrentVersion || now.TopologyId != activeDraft.TopologyId)
                            throw new InvalidOperationException(resourceText.Get("SharedRibbon.DraftUnavailable"));
                        var nextMode = now.Topology == ParticleTopologyMode.Trail
                            ? ParticleTopologyMode.Chain : ParticleTopologyMode.Trail;
                        if (nextMode == ParticleTopologyMode.Trail && vm.State.Program.Capacity > 64)
                            throw new InvalidOperationException("GPU Trail topology requires capacity 1..64.");
                        vm.Graph.SetParticleTopology(current, ParticleTopology.Encode(now with { Topology = nextMode }));
                    }));
                    toggleDraft.IsEnabled = canEditShared &&
                        (activeDraft.Topology == ParticleTopologyMode.Trail || vm.State.Program.Capacity <= 64);
                    ToolTip.SetTip(toggleDraft, resourceText.Get("SpawnableRibbon.ToggleTopologyHelp"));
                    AddTopologyAction(toggleDraft);
                }
                else if (vm.State.Program.SharedTopology is null && topologyDraft is null)
                {
                    var create = Button(resourceText.Get("SharedRibbon.CreateTopology"), () => Run(() =>
                        vm.Graph.CreateParticleTopologyDraft(vm.Graph.GetNode(vm.ContainerId))));
                    create.IsEnabled = canEditShared;
                    AddTopologyAction(create);
                }
                if (vm.State.Program.SharedTopology is null && topologyDraft is not null &&
                    flow.Kind is FlowKind.RenderRibbon or FlowKind.RenderBillboard)
                {
                    var add = Button(resourceText.Get(flow.Kind == FlowKind.RenderRibbon
                        ? "SharedRibbon.AddSpriteRenderer" : "SharedRibbon.AddRenderer"), () => Run(() =>
                    {
                        if (flow.Kind == FlowKind.RenderRibbon)
                            GpuParticleEditorService.AddSharedRibbonSprite(vm.Graph, vm.ContainerId);
                        else GpuParticleEditorService.AddSharedRibbonToBillboard(vm.Graph, vm.ContainerId);
                    }));
                    add.IsEnabled = canEditShared;
                    ToolTip.SetTip(add, resourceText.Get("Gpu.SharedSpritePending"));
                    AddTopologyAction(add);
                }
                if (flow.Kind == FlowKind.RenderRibbon && flow.RendererId is not null)
                {
                    var toggle = Button(resourceText.Get("SpawnableRibbon.ToggleTopology"), () => Run(() =>
                        GpuParticleEditorService.SetRibbonTrail(vm.Graph, vm.ContainerId,
                            vm.State.RibbonTrail is null
                                ? new((int)vm.State.Program.Capacity, 8, 0.1) : null)));
                    toggle.IsEnabled = !vm.Graph.IsReadOnly &&
                        topologyDraft is null && (vm.State.RibbonTrail is not null || vm.State.Program.Capacity <= 64);
                    ToolTip.SetTip(toggle, resourceText.Get("SpawnableRibbon.ToggleTopologyHelp"));
                    AddTopologyAction(toggle);
                }
                AddTopologyAction(Button(resourceText.Get("SpawnableRibbon.TopologyAction"), () =>
                {
                    var document = vm.Graph.Document;
                    document.NavigateToNode(vm.Graph.CurrentGraphPath, vm.ContainerId);
                    document.ActivateEditingWorkspace();
                }));
                topology.Children.Add(topologyActions);
                FlowPanel.Children.Add(FluidCard(topology));
            }
            if (i != 0)
                FlowPanel.Children.Add(new TextBlock
                {
                    Text = LocalizationService.Shared.Get("Gpu.FlowOrderHint"),
                    TextWrapping = TextWrapping.Wrap,
                    HorizontalAlignment = Avalonia.Layout.HorizontalAlignment.Center,
                    Foreground = ThemeSettingsService.EditorBrush("CurveAxis")
                });
            var panel = new StackPanel { Spacing = 6 };
            var sharedSprite = vm.State.Program.SharedTopology is not null && flow.Kind == FlowKind.RenderBillboard;
            panel.Children.Add(new TextBlock
            {
                Text = flow.Kind == FlowKind.RenderRibbon
                    ? LocalizationService.Shared.Get("SpawnableRibbon.RendererFlow", index + 1,
                        vm.State.RibbonRendererName ??
                        vm.Graph.Nodes.FirstOrDefault(node => node.Id == vm.ContainerId)?.DisplayName ?? "")
                    : sharedSprite
                    ? resourceText.Get("SpawnableRibbon.RendererFlow", index + 1,
                        vm.State.SharedSpriteRendererName ?? resourceText.Get("Gpu.SharedSpriteDefault"))
                    : $"{index + 1}. {flow.Kind}  ·  {flow.Id}",
                TextWrapping = TextWrapping.Wrap,
                FontWeight = FontWeight.SemiBold
            });
            if (flow.Kind == FlowKind.RenderRibbon && flow.RendererId is not null)
            {
                var nameLabel = resourceText.Get("SpawnableRibbon.RendererName");
                panel.Children.Add(new TextBlock { Text = nameLabel });
                var name = new TextBox
                {
                    Text = vm.State.RibbonRendererName ?? "",
                    PlaceholderText = resourceText.Get("SpawnableRibbon.RendererNameDefault"),
                    MaxLength = 128,
                    IsEnabled = !vm.Graph.IsReadOnly
                };
                AutomationProperties.SetName(name, nameLabel);
                ToolTip.SetTip(name, resourceText.Get("SpawnableRibbon.RendererNameHelp"));
                name.LostFocus += (_, _) => Run(() =>
                    GpuParticleEditorService.SetRibbonRendererName(vm.Graph, vm.ContainerId,
                        string.IsNullOrEmpty(name.Text) ? null : name.Text));
                panel.Children.Add(name);
            }
            if (sharedSprite)
            {
                var label = resourceText.Get("Gpu.SharedSpriteName");
                panel.Children.Add(new TextBlock { Text = label });
                var name = new TextBox
                {
                    Text = vm.State.SharedSpriteRendererName ?? "", MaxLength = 128,
                    PlaceholderText = resourceText.Get("Gpu.SharedSpriteDefault"), IsEnabled = canEditShared
                };
                AutomationProperties.SetName(name, label);
                var originalName = vm.State.SharedSpriteRendererName;
                var originalRenderer = flow.RendererId;
                name.LostFocus += (_, _) => Run(() =>
                {
                    var current = vm.Graph.Nodes.FirstOrDefault(node => node.Id == vm.ContainerId);
                    if (current is null) return;
                    var stateNow = GpuParticleEditorService.ReadState(current);
                    if (stateNow.Program.SharedTopology is not null &&
                        stateNow.Program.Flow.Count == 4 && stateNow.Program.Flow[3].RendererId == originalRenderer &&
                        stateNow.SharedSpriteRendererName == originalName)
                        GpuParticleEditorService.SetSharedSpriteRendererName(vm.Graph, vm.ContainerId,
                            string.IsNullOrEmpty(name.Text) ? null : name.Text);
                });
                panel.Children.Add(name);
                panel.Children.Add(new TextBlock { Text = resourceText.Get("Gpu.SharedSpriteId", flow.RendererId) });
                panel.Children.Add(new TextBlock { Text = resourceText.Get("Gpu.SharedSpritePending"), TextWrapping = TextWrapping.Wrap });
                var removeSprite = Button(resourceText.Get("Gpu.SharedSpriteRemove"), () => Run(() =>
                    GpuParticleEditorService.RemoveSharedRibbonSprite(vm.Graph, vm.ContainerId)));
                removeSprite.IsEnabled = canEditShared;
                panel.Children.Add(removeSprite);
            }
            if (vm.State.Program.SharedTopology is { } linkedTopology && flow.TopologyId == linkedTopology.Id)
                panel.Children.Add(new TextBlock { Text = resourceText.Get("SharedRibbon.RendererTopology", linkedTopology.Id) });
            if (step.CompiledMetadata is not null)
                panel.Children.Add(new TextBlock
                {
                    Text = LocalizationService.Shared.Get("Gpu.CompiledSourceRef", step.CompiledMetadata.Kind),
                    TextWrapping = TextWrapping.Wrap,
                    Foreground = ThemeSettingsService.EditorBrush("GraphSignal")
                });
            if ((flow.Kind is FlowKind.Spawn or FlowKind.Update) && step.Kernel is { } kernel)
            {
                panel.Children.Add(new TextBlock
                {
                    Text = LocalizationService.Shared.Get("Gpu.KernelLabel", kernel.Id, kernel.Stage),
                    TextWrapping = TextWrapping.Wrap
                });
                panel.Children.Add(Button(LocalizationService.Shared.Get("Gpu.OpenKernel"), () =>
                {
                    _selection = null;
                    vm.EnterKernel(kernel.Id);
                }));
                if (flow.Kind == FlowKind.Spawn)
                    AddEmitterShapeControls(panel, vm, flow);
            }
            else if (flow.Kind == FlowKind.Spawn)
                AddEmitterShapeControls(panel, vm, flow);
            else if (flow.Kind == FlowKind.RenderBillboard && !sharedSprite)
            {
                var inspect = Button(LocalizationService.Shared.Get("Cpu.Flow.InspectDraw"), () => InspectRenderFlow(flow.Id));
                inspect.Name = "InspectParticleMaterial"; inspect.Tag = flow.Id;
                panel.Children.Add(inspect);
                if (flow.Kernel is not null)
                {
                    panel.Children.Add(new TextBlock
                    {
                        Text = LocalizationService.Shared.Get("Gpu.UnexpectedKernelRef", flow.Kernel),
                        TextWrapping = TextWrapping.Wrap,
                        Foreground = ThemeSettingsService.EditorBrush("GraphSignal")
                    });
                    if (step.Kernel is { } referencedKernel)
                        panel.Children.Add(Button(LocalizationService.Shared.Get("Gpu.InspectReferencedKernel"), () =>
                        {
                            _selection = null;
                            vm.EnterKernel(referencedKernel.Id);
                        }));
                }
                panel.Children.Add(new TextBlock
                {
                    Text = LocalizationService.Shared.Get("Gpu.BillboardSourceBindingPending"),
                    TextWrapping = TextWrapping.Wrap
                });
                var texture = new ComboBox
                {
                    ItemsSource = vm.State.Program.Resources.Where(r => r.Kind == ResourceKind.Texture2D).Select(r => r.Id).ToArray(),
                    SelectedItem = flow.Resource
                };
                Avalonia.Automation.AutomationProperties.SetName(
                    texture, LocalizationService.Shared.Get("Gpu.BillboardTextureResource"));
                texture.SelectionChanged += (_, _) =>
                {
                    if (texture.SelectedItem is string resource && resource != flow.Resource)
                        Run(() => vm.Edit(new() { Action = "flow-update", Flow = flow with { Resource = resource } }));
                };
                panel.Children.Add(texture);
            }
            else if (flow.Kernel is { } kernelId)
            {
                panel.Children.Add(new TextBlock
                {
                    Text = LocalizationService.Shared.Get("Gpu.KernelRef", kernelId),
                    TextWrapping = TextWrapping.Wrap
                });
                if (step.Kernel is { } referencedKernel)
                    panel.Children.Add(Button(LocalizationService.Shared.Get("Gpu.InspectReferencedKernelUnsupported"), () =>
                    {
                        _selection = null;
                        vm.EnterKernel(referencedKernel.Id);
                    }));
            }

            AddFlowPorts(panel, LocalizationService.Shared.Get("Gpu.Inputs"), step.Inputs);
            AddFlowPorts(panel, LocalizationService.Shared.Get("Gpu.Outputs"), step.Outputs);
            foreach (var reason in step.UnsupportedReasons)
                panel.Children.Add(new TextBlock
                {
                    Text = LocalizationService.Shared.Get("Gpu.UnsupportedRelationship", reason),
                    TextWrapping = TextWrapping.Wrap,
                    Foreground = ThemeSettingsService.EditorBrush("GraphSignal")
                });

            var actions = new StackPanel { Orientation = Avalonia.Layout.Orientation.Horizontal, Spacing = 5 };
            var up = Button("↑", () => vm.Edit(new() { Action = "flow-move", NodeId = flow.Id, Input = index - 1 }));
            Avalonia.Automation.AutomationProperties.SetName(up, LocalizationService.Shared.Get("Gpu.MoveFlowEarlier"));
            ToolTip.SetTip(up, LocalizationService.Shared.Get("Gpu.MoveFlowEarlierTip"));
            up.IsEnabled = vm.State.Program.SharedTopology is null && i > 0;
            var down = Button("↓", () => vm.Edit(new() { Action = "flow-move", NodeId = flow.Id, Input = index + 1 }));
            Avalonia.Automation.AutomationProperties.SetName(down, LocalizationService.Shared.Get("Gpu.MoveFlowLater"));
            ToolTip.SetTip(down, LocalizationService.Shared.Get("Gpu.MoveFlowLaterTip"));
            down.IsEnabled = vm.State.Program.SharedTopology is null && i + 1 < vm.State.Program.Flow.Count;
            actions.Children.Add(up); actions.Children.Add(down);
            if (vm.State.Program.SharedTopology is null)
                actions.Children.Add(Button(LocalizationService.Shared.Get("Gpu.Remove"), () => vm.Edit(new() { Action = "flow-remove", NodeId = flow.Id })));
            panel.Children.Add(actions);
            var border = new Border
            {
                Child = panel, Padding = new Thickness(14), CornerRadius = new CornerRadius(6),
                BorderThickness = new Thickness(1), BorderBrush = ThemeSettingsService.EditorBrush("NodeBorder"),
                Background = this.FindResource("EffectSurfaceBrush") as IBrush ?? Brushes.DimGray
            };
            border.PointerPressed += (_, e) =>
            {
                if (flow.Kind == FlowKind.RenderBillboard && !sharedSprite) InspectRenderFlow(flow.Id);
                if (e.ClickCount >= 2 && (flow.Kind is FlowKind.Spawn or FlowKind.Update) &&
                    step.Kernel is { } kernel)
                {
                    _selection = null;
                    vm.EnterKernel(kernel.Id);
                    e.Handled = true;
                }
            };
            FlowPanel.Children.Add(border);
        }

        if (canEditShared)
        {
            var hasRibbon = vm.State.Program.Flow.Any(f => f.Kind == FlowKind.RenderRibbon);
            var hasBillboard = vm.State.Program.Flow.Any(f => f.Kind == FlowKind.RenderBillboard);
            var addRendererFlyout = new MenuFlyout();
            if (hasBillboard && !hasRibbon)
            {
                var ribbonItem = new MenuItem { Header = resourceText.Get("Gpu.SharedRibbonAdd") };
                ribbonItem.Click += (_, _) => Run(() =>
                    GpuParticleEditorService.AddSharedRibbonToBillboard(vm.Graph, vm.ContainerId));
                addRendererFlyout.Items.Add(ribbonItem);
            }
            if (hasRibbon && !hasBillboard && vm.State.Program.SharedTopology is null)
            {
                var spriteItem = new MenuItem { Header = resourceText.Get("Gpu.SharedSpriteAdd") };
                spriteItem.Click += (_, _) => Run(() =>
                    GpuParticleEditorService.AddSharedRibbonSprite(vm.Graph, vm.ContainerId));
                addRendererFlyout.Items.Add(spriteItem);
            }
            if (addRendererFlyout.Items.Count > 0)
            {
                var addRendererButton = new Button
                {
                    Content = resourceText.Get("Cpu.Flow.AddRenderer"),
                    HorizontalAlignment = Avalonia.Layout.HorizontalAlignment.Stretch,
                    Flyout = addRendererFlyout
                };
                FlowPanel.Children.Add(addRendererButton);
            }
        }

        var relationTitle = new TextBlock
        {
            Text = LocalizationService.Shared.Get("Gpu.CrossFlowRelations"),
            TextWrapping = TextWrapping.Wrap,
            FontWeight = FontWeight.SemiBold,
            Margin = new Thickness(0, 10, 0, 2)
        };
        FlowPanel.Children.Add(relationTitle);
        if (map.Transfers.Count == 0)
            FlowPanel.Children.Add(new TextBlock
            {
                Text = LocalizationService.Shared.Get("Gpu.NoCrossFlowMatch"),
                TextWrapping = TextWrapping.Wrap,
                MaxWidth = 640,
                Foreground = ThemeSettingsService.EditorBrush("CurveAxis")
            });
        foreach (var transfer in map.Transfers)
        {
            var producer = map.Steps[transfer.ProducerIndex];
            var consumer = map.Steps[transfer.ConsumerIndex];
            var transferText =
                $"{producer.Index + 1}. {producer.Flow.Kind} ({transfer.ProducerFlowId}) → " +
                $"{consumer.Index + 1}. {consumer.Flow.Kind} ({transfer.ConsumerFlowId})\n" +
                $"{transfer.Attribute} : {transfer.TypeLabel} · write {string.Join(", ", transfer.ProducerWriteIds)} " +
                $"(value node {string.Join(", ", transfer.ProducerValueNodeIds)}) → " +
                $"read {string.Join(", ", transfer.ConsumerIds)}\n" +
                LocalizationService.Shared.Get(transfer.IsTypeCompatible ? "Gpu.StaticDependency" : "Gpu.TypeMismatchOrUnresolved") +
                (transfer.ProducerPrecedesConsumer
                    ? ""
                    : LocalizationService.Shared.Get("Gpu.InvalidTransferOrder"));
            FlowPanel.Children.Add(new Border
            {
                Child = new TextBlock { Text = transferText, TextWrapping = TextWrapping.Wrap, MaxWidth = 640 },
                Padding = new Thickness(10),
                BorderThickness = new Thickness(1),
                BorderBrush = transfer.IsTypeCompatible
                    ? ThemeSettingsService.EditorBrush("GraphParameter")
                    : ThemeSettingsService.EditorBrush("GraphSignal"),
                Background = this.FindResource("EffectSurfaceBrush") as IBrush ?? Brushes.DimGray
            });
        }

        if (map.Diagnostics.Count > 0)
        {
            FlowPanel.Children.Add(new TextBlock
            {
                Text = "Source validation / compilation diagnostics · no runtime execution is implied",
                TextWrapping = TextWrapping.Wrap,
                FontWeight = FontWeight.SemiBold,
                Margin = new Thickness(0, 8, 0, 0)
            });
            foreach (var diagnostic in map.Diagnostics.Take(8))
                FlowPanel.Children.Add(new TextBlock
                {
                    Text = $"{diagnostic.Code}: {diagnostic.Message}",
                    TextWrapping = TextWrapping.Wrap,
                    MaxWidth = 640,
                    Foreground = ThemeSettingsService.EditorBrush("GraphSignal")
                });
            if (map.Diagnostics.Count > 8)
                FlowPanel.Children.Add(new TextBlock { Text = $"… {map.Diagnostics.Count - 8} more diagnostics" });
        }
    }

    private void AddTopologyDraftNotice(GpuWorkspaceViewModel vm)
    {
        if (ParticleAuthoringCapabilities.TrailChainAvailable ||
            vm.TopologyStatus != GpuTopologyStatus.DraftUnsupported) return;
        var text = LocalizationService.Shared;
        FlowPanel.Children.Add(new TextBlock
        {
            Name = "TopologyDraftWarning",
            Text = text.Get("Particle.TopologyDraftWarning"),
            TextWrapping = TextWrapping.Wrap,
            MaxWidth = 640
        });
        var remove = new Button
        {
            Name = "RemoveParticleTopologyDraft", Content = text.Get("Particle.TopologyRemoveDraft"),
            IsEnabled = vm.CanRemoveTopologyDraft, HorizontalAlignment = Avalonia.Layout.HorizontalAlignment.Left
        };
        var hint = text.Get(vm.CanRemoveTopologyDraft ? "Particle.TopologyRemoveHelp" : "Particle.TopologyRemoveUnavailable");
        ToolTip.SetTip(remove, hint);
        AutomationProperties.SetName(remove, text.Get("Particle.TopologyRemoveDraft"));
        AutomationProperties.SetHelpText(remove, hint);
        remove.Click += (_, _) =>
        {
            if (!ReferenceEquals(Workspace, vm) || !vm.CanRemoveTopologyDraft) return;
            try { vm.Graph.SetParticleTopology(vm.Graph.GetNode(vm.ContainerId), ParticleTopology.Encode(null)); }
            catch (Exception ex) when (ex is InvalidOperationException or ArgumentException or InvalidDataException)
            { Status.Text = LocalizationService.Shared.Get("Particle.TopologyEditUnavailable"); }
        };
        FlowPanel.Children.Add(remove);
        if (!vm.CanRemoveTopologyDraft)
            FlowPanel.Children.Add(new TextBlock
            {
                Text = text.Get("Particle.TopologyRemoveUnavailable"),
                TextWrapping = TextWrapping.Wrap, MaxWidth = 640
            });
    }

    private void AddEmitterShapeControls(StackPanel panel, GpuWorkspaceViewModel vm, FlowStep flow)
    {
        var current = flow.SpawnShape ?? new GpuSpawnShapeSettings();
        panel.Children.Add(new TextBlock
        {
            Text = LocalizationService.Shared.Get("Gpu.EmitterShape"),
            FontWeight = FontWeight.SemiBold
        });
        var shapeChoice = new ComboBox();
        foreach (var kind in Enum.GetValues<GpuSpawnShapeKind>())
            shapeChoice.Items.Add(new ComboBoxItem
            {
                Content = LocalizationService.Shared.Get("Gpu.EmitterShape." + kind),
                Tag = kind
            });
        shapeChoice.SelectedItem = shapeChoice.Items
            .OfType<ComboBoxItem>().Single(item => item.Tag is GpuSpawnShapeKind kind && kind == current.Kind);
        Avalonia.Automation.AutomationProperties.SetName(
            shapeChoice, LocalizationService.Shared.Get("Gpu.EmitterShape"));
        shapeChoice.SelectionChanged += (_, _) =>
        {
            if (shapeChoice.SelectedItem is ComboBoxItem { Tag: GpuSpawnShapeKind kind } &&
                kind != current.Kind)
                Run(() => vm.Edit(new()
                {
                    Action = "flow-update",
                    Flow = flow with { SpawnShape = current with { Kind = kind } }
                }));
        };
        panel.Children.Add(shapeChoice);
        panel.Children.Add(new TextBlock
        {
            Text = LocalizationService.Shared.Get("Gpu.EmitterShapeHelp"),
            TextWrapping = TextWrapping.Wrap
        });
        if (current.Kind == GpuSpawnShapeKind.Box)
        {
            var halfExtents = current.HalfExtents;
            var x = AddEmitterShapeNumber(panel, "Gpu.EmitterHalfExtentX", halfExtents[0]);
            var y = AddEmitterShapeNumber(panel, "Gpu.EmitterHalfExtentY", halfExtents[1]);
            var z = AddEmitterShapeNumber(panel, "Gpu.EmitterHalfExtentZ", halfExtents[2]);
            panel.Children.Add(Button(LocalizationService.Shared.Get("Gpu.ApplyEmitterShape"), () => Run(() =>
            {
                var values = new[] { ParseEmitterShapeNumber(x), ParseEmitterShapeNumber(y), ParseEmitterShapeNumber(z) };
                vm.Edit(new()
                {
                    Action = "flow-update",
                    Flow = flow with { SpawnShape = current with { HalfExtents = values.ToList() } }
                });
            })));
        }
        else if (current.Kind is GpuSpawnShapeKind.Sphere or GpuSpawnShapeKind.Circle)
        {
            var radius = AddEmitterShapeNumber(panel, "Gpu.EmitterRadius", current.Radius);
            panel.Children.Add(Button(LocalizationService.Shared.Get("Gpu.ApplyEmitterShape"), () => Run(() =>
                vm.Edit(new()
                {
                    Action = "flow-update",
                    Flow = flow with { SpawnShape = current with { Radius = ParseEmitterShapeNumber(radius) } }
                }))));
        }
    }
    private static TextBox AddEmitterShapeNumber(StackPanel panel, string labelKey, double value)
    {
        panel.Children.Add(new TextBlock { Text = LocalizationService.Shared.Get(labelKey) });
        var input = new TextBox { Text = value.ToString("R", CultureInfo.InvariantCulture) };
        Avalonia.Automation.AutomationProperties.SetName(input, LocalizationService.Shared.Get(labelKey));
        panel.Children.Add(input);
        return input;
    }
    private static double ParseEmitterShapeNumber(TextBox input)
    {
        if (!double.TryParse(input.Text, NumberStyles.Float, CultureInfo.InvariantCulture, out var value) ||
            !double.IsFinite(value) || value < 0)
            throw new ArgumentException(LocalizationService.Shared.Get("Gpu.EmitterShapeInvalid"));
        return value;
    }
    private static void AddFlowPorts(StackPanel panel, string heading, IReadOnlyList<GpuFlowPort> ports)
    {
        if (ports.Count == 0)
        {
            panel.Children.Add(new TextBlock
            {
                Text = $"{heading}: {LocalizationService.Shared.Get("Gpu.NoAuthoredPorts")}",
                Foreground = ThemeSettingsService.EditorBrush("CurveAxis")
            });
            return;
        }
        var content = new StackPanel { Spacing = 4 };
        foreach (var port in ports)
        {
            var prefix = port.Direction == GpuFlowPortDirection.Input ? "IN" : "OUT";
            var row = new TextBlock
            {
                Text = $"{prefix} · {port.Name} : {port.TypeLabel}\n{port.Detail}",
                TextWrapping = TextWrapping.Wrap,
                Foreground = port.IsTypeCompatible
                    ? ThemeSettingsService.EditorBrush("GraphParameter")
                    : ThemeSettingsService.EditorBrush("GraphSignal")
            };
            ToolTip.SetTip(row, port.Detail);
            content.Children.Add(row);
        }
        panel.Children.Add(new Expander
        {
            Header = LocalizationService.Shared.Get("Gpu.PortsSummary", heading, ports.Count),
            IsExpanded = false,
            Content = content
        });
    }
}
