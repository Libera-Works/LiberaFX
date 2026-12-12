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
using LiberaGpu.Core;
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
        if (!vm.State.IsFluid)
        {
            AddLocalFieldCard(vm);
            var emission = new StackPanel { Spacing = 8, Margin = new Thickness(12) };
            emission.Children.Add(new TextBlock { Text = resourceText.Get("Emission.Node.ParticleEmission"), FontWeight = FontWeight.SemiBold });
            emission.Children.Add(new TextBlock { Text = resourceText.Get("Emission.Detail"), TextWrapping = TextWrapping.Wrap, MaxWidth = 640 });
            emission.Children.Add(Button(resourceText.Get("Cpu.Flow.OpenStage"), () =>
                this.FindAncestorOfType<GraphEditorView>()?.OpenEmissionWorkspace(vm.Graph, vm.ContainerId)));
            FlowPanel.Children.Add(new Border { Child = emission, BorderThickness = new Thickness(1),
                BorderBrush = ThemeSettingsService.EditorBrush("GraphParameter"), CornerRadius = new CornerRadius(6) });
        }
        if (ParticleAuthoringCapabilities.TrailChainAvailable)
            FlowPanel.Children.Add(new ParticleTopologyEditorView(vm.Graph, vm.ContainerId));
        AddTopologyDraftNotice(vm);
        var owner = vm.Graph.Nodes.FirstOrDefault(node => node.Id == vm.ContainerId);
        var canEditShared = vm.Graph.IsRibbonAuthoringScope && !vm.Graph.IsReadOnly &&
            owner is { IsLocked: false } && !owner.IsParameterLocked(GpuParticleEditorService.ParameterId) &&
            !owner.IsParameterLocked(ParticleTopology.ParameterId);
        var topologyShown = false;
        // Renderer cards go under their Target cards after the simulation steps (post-process.md §1.2).
        var particleChild = owner?.ChildGraph;
        var rendererCards = new List<(string? Slot, Control Card)>();
        for (var i = 0; i < map.Steps.Count; i++)
        {
            var step = map.Steps[i];
            var index = step.Index;
            var flow = step.Flow;
            if (!topologyShown && flow.Kind == FlowKind.RenderSprite)
            {
                // #108: the constraint solver runs after Update, before rendering.
                if (!vm.State.IsFluid) AddConstraintsCard(vm);
                topologyShown = true;
                var topology = new StackPanel { Spacing = 6 };
                // The particle's own Topology Graph (Trail / Chain / Radial from this particle).
                topology.Children.Add(new TextBlock
                {
                    Text = resourceText.Get("Particle.Topology.Title"),
                    FontWeight = FontWeight.SemiBold
                });
                var topologyNames = vm.Graph.ParticleTopologyNames(vm.ContainerId);
                topology.Children.Add(new TextBlock
                {
                    Text = topologyNames.Count == 0 ? resourceText.Get("Particle.Topology.Empty")
                        : resourceText.Get("Particle.Topology.Names", string.Join(", ", topologyNames.Select(name => "◆ " + name))),
                    TextWrapping = TextWrapping.Wrap
                });
                var topologyActions = new WrapPanel { Orientation = Avalonia.Layout.Orientation.Horizontal };
                void AddTopologyAction(Control control)
                {
                    control.Margin = new Avalonia.Thickness(0, 0, 8, 6);
                    topologyActions.Children.Add(control);
                }
                var editTopology = Button(resourceText.Get("Layers.EditGraph"), () =>
                    this.FindAncestorOfType<LiberaFx.Views.Graph.GraphEditorView>()?.OpenTopologyWorkspace(vm.Graph, vm.ContainerId));
                AddTopologyAction(editTopology);
                // A legacy Trail / Chain draft blocks compilation; it can only be removed.
                if (topologyDraft is { Kind: ParticleTopologySettingsKind.Draft } activeDraft)
                {
                    var delete = Button(resourceText.Get("SharedRibbon.DeleteDraft"), () => Run(() =>
                    {
                        var current = vm.Graph.GetNode(vm.ContainerId);
                        var now = ParticleTopology.Read(current.Parameters);
                        if (now?.Kind != ParticleTopologySettingsKind.Draft || now.TopologyId != activeDraft.TopologyId)
                            throw new InvalidOperationException(resourceText.Get("SharedRibbon.DraftUnavailable"));
                        vm.Graph.SetParticleTopology(current, ParticleTopology.Encode(null));
                    }));
                    delete.IsEnabled = canEditShared;
                    AddTopologyAction(delete);
                }
                topology.Children.Add(topologyActions);
                var topologyCard = FluidCard(topology);
                topologyCard.HorizontalAlignment = Avalonia.Layout.HorizontalAlignment.Stretch;
                FlowPanel.Children.Add(topologyCard);
            }
            if (i != 0 && flow.Kind != FlowKind.RenderSprite)
                FlowPanel.Children.Add(MutedArrow());
            var panel = new StackPanel { Spacing = 6 };
            panel.Children.Add(new TextBlock
            {
                Text = $"{index + 1}. {GpuParticleEditorService.RendererDisplayName(vm.State, flow)}",
                TextWrapping = TextWrapping.Wrap,
                FontWeight = FontWeight.SemiBold
            });
            if ((flow.Kind is FlowKind.Spawn or FlowKind.Update) && step.Kernel is { } kernel)
            {
                var detail = new TextBlock
                {
                    Text = LocalizationService.Shared.Get(flow.Kind == FlowKind.Spawn
                        ? "Cpu.Flow.SpawnDetail"
                        : "Cpu.Flow.UpdateDetail"),
                    TextWrapping = TextWrapping.Wrap
                };
                detail.Bind(TextBlock.ForegroundProperty, new Avalonia.Markup.Xaml.MarkupExtensions.DynamicResourceExtension("EffectMutedForegroundBrush"));
                panel.Children.Add(detail);
                var openKernel = Button(LocalizationService.Shared.Get("Gpu.OpenKernel"), () =>
                {
                    _selection = null;
                    vm.EnterKernel(kernel.Id);
                });
                openKernel.HorizontalAlignment = Avalonia.Layout.HorizontalAlignment.Left;
                panel.Children.Add(openKernel);
            }
            else if (flow.Kind == FlowKind.RenderSprite)
            {
                var boundMaterialName = vm.Graph.CreateCurrentSnapshot().Connections
                    .Where(e => e.TargetNodeId == vm.ContainerId && e.TargetPortId == "proceduralMaterial")
                    .Select(e => vm.Graph.Nodes.FirstOrDefault(n => n.Id == e.SourceNodeId)?.DisplayName)
                    .FirstOrDefault(name => !string.IsNullOrEmpty(name));
                var customBindingCount = ParticleMaterialBindings.Read(owner?.Parameters, flow.Id).Count;
                var materialSummary = boundMaterialName is not null
                    ? $"Material: {boundMaterialName}" + (customBindingCount > 0 ? $" ({customBindingCount} bindings)" : "")
                    : customBindingCount > 0
                        ? $"Material ({customBindingCount} bindings)"
                        : "Material Pin — Select Material in Draw Settings";
                var summaryText = new TextBlock
                {
                    Text = materialSummary,
                    TextWrapping = TextWrapping.Wrap
                };
                summaryText.Bind(TextBlock.ForegroundProperty, new Avalonia.Markup.Xaml.MarkupExtensions.DynamicResourceExtension("EffectMutedForegroundBrush"));
                panel.Children.Add(summaryText);
                if (flow.Kernel is not null)
                {
                    var unexpected = new TextBlock
                    {
                        Text = LocalizationService.Shared.Get("Gpu.UnexpectedKernelRef", flow.Kernel),
                        TextWrapping = TextWrapping.Wrap
                    };
                    unexpected.Bind(TextBlock.ForegroundProperty, new Avalonia.Markup.Xaml.MarkupExtensions.DynamicResourceExtension("EffectErrorBrush"));
                    panel.Children.Add(unexpected);
                    if (step.Kernel is { } referencedKernel)
                        panel.Children.Add(Button(LocalizationService.Shared.Get("Gpu.InspectReferencedKernel"), () =>
                        {
                            _selection = null;
                            vm.EnterKernel(referencedKernel.Id);
                        }));
                }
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

            if (GpuRenderGraph.SpriteFlows(vm.State).Any(sprite => sprite.Id == flow.Id))
            {
                var openRenderGraph = Button(resourceText.Get("RenderGraph.Open"), () =>
                {
                    OpenRenderGraph(flow.Id);
                });
                openRenderGraph.Name = "OpenRenderGraph";
                openRenderGraph.Tag = flow.Id;
                openRenderGraph.HorizontalAlignment = Avalonia.Layout.HorizontalAlignment.Left;
                panel.Children.Add(openRenderGraph);
                // Renderer settings (bounds, slot blend, render target, sort order) live on its renderer node in the Inspector.
                var stepRenderer = vm.State.RendererSettings.GetValueOrDefault(flow.Id)?.Renderer;
                if (stepRenderer is GpuSpriteRenderer.Sprite or GpuSpriteRenderer.Model or GpuSpriteRenderer.Metaball)
                {
                    var flowId = flow.Id;
                    var inspectRenderer = Button(resourceText.Get("Gpu.ModelInspect"), () =>
                    {
                        _selectedRenderFlow = flowId;
                        _selectedRibbonId = null;
                        InspectRenderer(vm, flowId);
                    });
                    inspectRenderer.HorizontalAlignment = Avalonia.Layout.HorizontalAlignment.Left;
                    panel.Children.Add(inspectRenderer);
                }
            }

            foreach (var reason in step.UnsupportedReasons)
            {
                var reasonText = new TextBlock
                {
                    Text = LocalizationService.Shared.Get("Gpu.UnsupportedRelationship", reason),
                    TextWrapping = TextWrapping.Wrap
                };
                reasonText.Bind(TextBlock.ForegroundProperty, new Avalonia.Markup.Xaml.MarkupExtensions.DynamicResourceExtension("EffectErrorBrush"));
                panel.Children.Add(reasonText);
            }

            if (flow.Kind == FlowKind.RenderSprite)
            {
                var remove = Button(LocalizationService.Shared.Get("Gpu.Remove"), () => vm.Edit(new() { Action = "flow-remove", NodeId = flow.Id }));
                remove.HorizontalAlignment = Avalonia.Layout.HorizontalAlignment.Left;
                panel.Children.Add(remove);
            }
            var border = new Border
            {
                Child = panel,
                HorizontalAlignment = Avalonia.Layout.HorizontalAlignment.Stretch
            };
            border.Classes.Add("flow-card");
            if (flow.Kind is FlowKind.Spawn or FlowKind.RenderSprite)
                border.Classes.Add("clickable");
            if (_selectedRenderFlow == flow.Id)
                border.Classes.Add("selected");
            border.PointerPressed += (_, e) =>
            {
                if (flow.Kind is FlowKind.Spawn or FlowKind.RenderSprite)
                {
                    InspectRenderFlow(flow.Id);
                    e.Handled = true;
                }
                if (e.ClickCount >= 2 && (flow.Kind is FlowKind.Spawn or FlowKind.Update) &&
                    step.Kernel is { } kernel)
                {
                    _selection = null;
                    vm.EnterKernel(kernel.Id);
                    e.Handled = true;
                }
            };
            if (flow.Kind == FlowKind.RenderSprite)
                rendererCards.Add((RenderTargets.Slot(GpuRenderGraph.Renderer(particleChild, flow.Id)?.Parameters), border));
            else
                FlowPanel.Children.Add(border);
        }

        rendererCards.AddRange(RibbonCards(vm, canEditShared, vm.State.Program.Flow.Count + 1));
        var targets = vm.State.IsFluid ? [] : RenderTargets.TargetOrder(rendererCards.Select(item => item.Slot));
        if (targets.Count == 0 && !vm.State.IsFluid)
            FlowPanel.Children.Add(new TextBlock
            {
                Text = resourceText.Get("RenderTarget.Flow.Empty"), TextWrapping = TextWrapping.Wrap, Margin = new Thickness(0, 8, 0, 0)
            });
        for (var t = 0; t < targets.Count; t++)
        {
            var slot = targets[t];
            if (t == 0 && FlowPanel.Children.Count > 0)
                FlowPanel.Children.Add(MutedArrow());
            var children = rendererCards.Where(item => item.Slot == slot).Select(item => item.Card).ToArray();
            AddTargetCard(vm, slot, children, canEditShared);
        }
        if (canEditShared && !vm.State.IsFluid)
        {
            var addTarget = new Button
            {
                Name = "AddTargetButton",
                Content = resourceText.Get("RenderTarget.Flow.AddTarget"),
                HorizontalAlignment = Avalonia.Layout.HorizontalAlignment.Left
            };
            addTarget.Click += (_, _) =>
            {
                var menu = LiberaFx.Views.Graph.CpuParticleFlowView.BuildAddTargetMenu(rendererCards.Select(item => item.Slot),
                    OfferedRenderers, RendererLabel, (def, slot) => Run(() => AddRenderer(vm, def, slot)));
                addTarget.Flyout = menu;
                menu.ShowAt(addTarget);
            };
            FlowPanel.Children.Add(addTarget);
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
            {
                var diagText = new TextBlock
                {
                    Text = $"{diagnostic.Code}: {diagnostic.Message}",
                    TextWrapping = TextWrapping.Wrap,
                    MaxWidth = 640
                };
                diagText.Bind(TextBlock.ForegroundProperty, new Avalonia.Markup.Xaml.MarkupExtensions.DynamicResourceExtension("EffectErrorBrush"));
                FlowPanel.Children.Add(diagText);
            }
            if (map.Diagnostics.Count > 8)
                FlowPanel.Children.Add(new TextBlock { Text = $"… {map.Diagnostics.Count - 8} more diagnostics" });
        }
    }

    // The GPU particle's graph as an editing workspace: its Ribbon renderers are ordinary Ribbon Draw nodes there.
    private static LiberaFx.ViewModels.Graph.GraphWorkspaceViewModel ParticleGraph(GpuWorkspaceViewModel vm) =>
        vm.Graph.Document.WorkspaceAtPath([.. vm.Graph.GraphPath, vm.ContainerId]);

    private void AddRibbon(GpuWorkspaceViewModel vm, string? slot = null)
    {
        var graph = ParticleGraph(vm);
        var count = graph.Nodes.Count(node => CpuParticleSchema.IsRibbonRenderer(node.Definition.Kind));
        var ribbon = graph.CreateNode(TopologyLayer.DrawKind, 720, 80 + count * 180);
        ribbon.Name = GraphNodeDefinition.Find(TopologyLayer.DrawKind)?.Card(RendererCardContext.GpuParticle)?.Name ?? ribbon.Name;
        // #133: GPU particles' positions stay on the GPU, so their Ribbon is a Fixed box (bounds.md §1).
        foreach (var (id, value) in RendererBounds.GpuDefaults) graph.SetParameter(ribbon, id, value);
        if (slot is not null)
        {
            graph.SetParameter(ribbon, RenderTargets.ParameterId, System.Text.Json.JsonSerializer.SerializeToElement(slot));
            graph.AppendToDrawOrder(ribbon); // #130: the end of the slot's Draw Stack section
        }
        InspectRibbon(vm, ribbon.Id);
        BuildFlow();
    }

    private static void InspectRenderer(GpuWorkspaceViewModel vm, string flowId)
    {
        var graph = ParticleGraph(vm);
        graph.SelectNode(graph.Nodes.FirstOrDefault(node => GpuRenderGraph.IsRenderer(node.Definition.Kind) &&
            node.Parameters?.FirstOrDefault(p => p.Id == GpuRenderGraph.FlowIdParameter)?.Value is { } value && value.ToString() == flowId));
        graph.ActivateEditingWorkspace();
    }

    private static void InspectRibbon(GpuWorkspaceViewModel vm, Guid ribbonId)
    {
        var graph = ParticleGraph(vm);
        graph.SelectNode(graph.Nodes.FirstOrDefault(node => node.Id == ribbonId));
        graph.ActivateEditingWorkspace();
    }

    // One card per Ribbon renderer: the ◆ topology it draws (none until the user picks one in the Inspector).
    private List<(string? Slot, Control Card)> RibbonCards(GpuWorkspaceViewModel vm, bool canEdit, int firstNumber)
    {
        var text = LocalizationService.Shared;
        var cards = new List<(string? Slot, Control Card)>();
        var ribbons = vm.Graph.Nodes.FirstOrDefault(node => node.Id == vm.ContainerId)?.ChildGraph?.Nodes
            .Where(node => CpuParticleSchema.IsRibbonRenderer(node.Kind)).ToArray() ?? [];
        for (var i = 0; i < ribbons.Length; i++)
        {
            var ribbon = ribbons[i];
            var name = TopologyLayer.Text(ribbon, TopologyLayer.DrawParameter);
            var panel = new StackPanel { Spacing = 6 };
            panel.Children.Add(new TextBlock { Text = $"{firstNumber + i}. {ribbon.Name}", FontWeight = FontWeight.SemiBold });
            panel.Children.Add(new TextBlock
            {
                Text = name.Length == 0 ? text.Get("Particle.Ribbon.NoTopology") : text.Get("Particle.Ribbon.Draws", "◆ " + name),
                TextWrapping = TextWrapping.Wrap, MaxWidth = 640
            });
            var id = ribbon.Id;
            var inspect = Button(text.Get("Particle.Ribbon.Select"), () => InspectRibbon(vm, id));
            inspect.HorizontalAlignment = Avalonia.Layout.HorizontalAlignment.Left;
            panel.Children.Add(inspect);
            if (canEdit)
            {
                var remove = Button(text.Get("Gpu.Remove"), () =>
                {
                    var graph = ParticleGraph(vm);
                    if (graph.Nodes.FirstOrDefault(node => node.Id == id) is { } node) graph.DeleteNode(node);
                    BuildFlow();
                });
                remove.HorizontalAlignment = Avalonia.Layout.HorizontalAlignment.Left;
                panel.Children.Add(remove);
            }
            var border = new Border
            {
                Child = panel,
                HorizontalAlignment = Avalonia.Layout.HorizontalAlignment.Stretch
            };
            border.Classes.Add("flow-card");
            border.Classes.Add("clickable");
            if (_selectedRibbonId == id)
                border.Classes.Add("selected");
            border.PointerPressed += (_, e) =>
            {
                _selectedRibbonId = id;
                _selectedRenderFlow = null;
                InspectRibbon(vm, id);
                BuildFlow();
                e.Handled = true;
            };
            cards.Add((RenderTargets.Slot(ribbon), border));
        }
        return cards;
    }

    private static TextBlock MutedArrow()
    {
        var arrow = new TextBlock
        {
            Text = "↓",
            FontSize = 20,
            HorizontalAlignment = Avalonia.Layout.HorizontalAlignment.Center
        };
        arrow.Bind(TextBlock.ForegroundProperty, new Avalonia.Markup.Xaml.MarkupExtensions.DynamicResourceExtension("EffectMutedForegroundBrush"));
        return arrow;
    }

    // A Target card (post-process.md §1.2) enclosing its Renderers and + Add Renderer.
    private void AddTargetCard(GpuWorkspaceViewModel vm, string? slot, IReadOnlyList<Control> children, bool canEdit)
    {
        var stage = LiberaFx.Views.Graph.CpuParticleFlowView.TargetStage(LocalizationService.Shared, slot, false, canEdit);
        var panel = new StackPanel { Spacing = 10 };
        var header = new StackPanel { Spacing = 6 };
        header.Children.Add(new TextBlock { Text = stage.Title, FontSize = 16, FontWeight = FontWeight.SemiBold, TextWrapping = TextWrapping.Wrap });
        var detail = new TextBlock { Text = stage.Detail, TextWrapping = TextWrapping.Wrap, MaxWidth = 640 };
        detail.Bind(TextBlock.ForegroundProperty, new Avalonia.Markup.Xaml.MarkupExtensions.DynamicResourceExtension("EffectMutedForegroundBrush"));
        header.Children.Add(detail);
        var actions = new WrapPanel { Orientation = Avalonia.Layout.Orientation.Horizontal };
        if (canEdit)
        {
            var add = new Button
            {
                Name = slot is null ? "AddRendererFramebuffer" : "AddRenderer_" + slot,
                Content = stage.AddRendererText,
                Margin = new Thickness(0, 0, 8, 0)
            };
            add.Click += (_, _) =>
            {
                var menu = new MenuFlyout();
                foreach (var def in OfferedRenderers(RenderTargets.Kind(slot)))
                {
                    var item = new MenuItem { Header = RendererLabel(def), Tag = def };
                    item.Click += (_, _) => Run(() => AddRenderer(vm, def, slot));
                    menu.Items.Add(item);
                }
                add.Flyout = menu;
                menu.ShowAt(add);
            };
            actions.Children.Add(add);
        }
        if (stage.CanRemove)
        {
            // Remove target: removes its renderers (render steps and Ribbon Draws), the Framebuffer's included.
            var remove = new Button
            {
                Name = slot is null ? "RemoveTargetFramebuffer" : "RemoveTarget_" + slot,
                Content = stage.RemoveText,
                Margin = new Thickness(0, 0, 8, 0)
            };
            remove.Click += (_, _) => Run(() => RemoveTarget(vm, slot));
            actions.Children.Add(remove);
        }
        if (actions.Children.Count > 0) header.Children.Add(actions);
        panel.Children.Add(header);
        if (children.Count > 0)
        {
            var childStack = new StackPanel { Spacing = 8 };
            foreach (var child in children) childStack.Children.Add(child);
            panel.Children.Add(childStack);
        }
        var targetBorder = new Border
        {
            Child = panel,
            HorizontalAlignment = Avalonia.Layout.HorizontalAlignment.Stretch,
            Tag = stage
        };
        targetBorder.Classes.Add("flow-target-group");
        FlowPanel.Children.Add(targetBorder);
    }

    private void RemoveTarget(GpuWorkspaceViewModel vm, string? slot)
    {
        var graph = ParticleGraph(vm);
        var renderers = graph.Nodes.Where(node => RenderTargets.Slot(node.Parameters) == slot &&
            (GpuRenderGraph.IsRenderer(node.Definition.Kind) || CpuParticleSchema.IsRibbonRenderer(node.Definition.Kind))).ToArray();
        foreach (var flowId in renderers.Where(node => GpuRenderGraph.IsRenderer(node.Definition.Kind))
                     .Select(node => node.Parameters?.FirstOrDefault(p => p.Id == GpuRenderGraph.FlowIdParameter)?.Value.ToString())
                     .OfType<string>().ToArray())
            if (vm.State.Program.Flow.Any(flow => flow.Id == flowId)) vm.Edit(new() { Action = "flow-remove", NodeId = flowId });
        graph = ParticleGraph(vm);
        foreach (var ribbon in graph.Nodes.Where(node => CpuParticleSchema.IsRibbonRenderer(node.Definition.Kind) &&
                     RenderTargets.Slot(node.Parameters) == slot).ToArray())
            graph.DeleteNode(ribbon);
        BuildFlow();
    }

    // The GPU renderers a Target can take, from their gpuParticle cards (#121): Sprite, Model, Metaball, Ribbon.
    internal static IReadOnlyList<GraphNodeDefinition> OfferedRenderers(string targetKind) =>
        RendererCardContext.Offered(GraphNodeDefinition.All, RendererCardContext.GpuParticle, RendererCardLabel, targetKind)
            .Where(def => def.Kind == TopologyLayer.DrawKind || GpuRendererOf(def) is not null).ToArray();

    private static string RendererCardLabel(RendererCard card) =>
        string.IsNullOrEmpty(card.DisplayNameKey) ? card.Name : LocalizationService.Shared.Get(card.DisplayNameKey);

    private static string RendererLabel(GraphNodeDefinition def) => RendererCardLabel(def.Card(RendererCardContext.GpuParticle)!);

    private static GpuSpriteRenderer? GpuRendererOf(GraphNodeDefinition def) =>
        def.Kind == GpuRenderGraph.SpriteRendererKind ? GpuSpriteRenderer.Sprite
        : def.Kind == GpuRenderGraph.ModelRendererKind ? GpuSpriteRenderer.Model
        : def.Kind == GpuRenderGraph.MetaballRendererKind ? GpuSpriteRenderer.Metaball : null;

    /// <summary>Adds a GPU renderer under a Target: a render step (Sprite / Model / Metaball) or a Ribbon Draw.</summary>
    internal void AddRenderer(GpuWorkspaceViewModel vm, GraphNodeDefinition def, string? slot)
    {
        if (def.Kind == TopologyLayer.DrawKind)
        {
            AddRibbon(vm, slot);
            return;
        }
        var flowId = vm.AddFlow(FlowKind.RenderSprite, GpuRendererOf(def));
        if (slot is not null)
        {
            var graph = ParticleGraph(vm);
            if (graph.Nodes.FirstOrDefault(node => GpuRenderGraph.IsRenderer(node.Definition.Kind) &&
                    node.Parameters?.FirstOrDefault(p => p.Id == GpuRenderGraph.FlowIdParameter)?.Value is { } value &&
                    value.ToString() == flowId) is { } renderer)
            {
                graph.SetParameter(renderer, RenderTargets.ParameterId, System.Text.Json.JsonSerializer.SerializeToElement(slot));
                graph.AppendToDrawOrder(renderer); // #130: the end of the slot's Draw Stack section
            }
        }
        BuildFlow();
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
