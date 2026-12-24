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
using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;
using LiberaFx.ViewModels.Panels;
using LiberaFx.Views.Graph;

namespace LiberaFx.Views.Gpu;

public partial class GpuWorkspaceView : UserControl
{
    private void BuildFlow()
    {
        BuildFlowCards();
        FadeWithOwner();
    }

    // #391: a particle or fluid that is off at the checked quality levels takes its stages with it.
    private void FadeWithOwner()
    {
        var vm = Workspace!;
        if (!vm.Graph.FadedNodes.Contains(vm.ContainerId)) return;
        foreach (var card in FlowPanel.Children.OfType<Border>().Where(card => card.Classes.Contains("flow-card")))
            LiberaFx.Views.Controls.NotDrawnSurface.SetIsFaded(card, true);
    }

    private void BuildFlowCards()
    {
        var vm = Workspace!;
        FlowPanel.Children.Clear();
        var topologyDraft = ParticleTopology.Read(vm.Graph.Nodes.FirstOrDefault(node => node.Id == vm.ContainerId)?.Parameters);
        var map = GpuFlowVisualization.Create(vm.ExpandedState, allowSourceCompilation: topologyDraft is null);
        var resourceText = LocalizationService.Shared;
        if (!vm.State.IsFluid)
        {
            AddLocalFieldCard(vm);
            var emission = new StackPanel { Spacing = 6 };
            emission.Children.Add(new TextBlock { Text = resourceText.Get("Emission.Node.ParticleEmission"), FontWeight = FontWeight.SemiBold });
            var emissionDetail = new TextBlock { Text = resourceText.Get("Emission.Detail"), TextWrapping = TextWrapping.Wrap, MaxWidth = 640 };
            emissionDetail.Bind(TextBlock.ForegroundProperty, new Avalonia.Markup.Xaml.MarkupExtensions.DynamicResourceExtension("EffectMutedForegroundBrush"));
            emission.Children.Add(emissionDetail);
            var editEmission = Button(resourceText.Get("Cpu.Flow.OpenStage"), () =>
                this.FindAncestorOfType<GraphEditorView>()?.OpenEmissionWorkspace(vm.Graph, vm.ContainerId));
            editEmission.HorizontalAlignment = Avalonia.Layout.HorizontalAlignment.Left;
            emission.Children.Add(editEmission);
            var emissionCard = new Border { Child = emission, HorizontalAlignment = Avalonia.Layout.HorizontalAlignment.Stretch };
            emissionCard.Classes.Add("flow-card");
            FlowPanel.Children.Add(emissionCard);
            if (map.Steps.Count > 0) FlowPanel.Children.Add(MutedArrow());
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
        var rendererCards = new List<(string? Slot, int SortOrder, Guid? NodeId, string? FlowId, Border Card)>();
        for (var i = 0; i < map.Steps.Count; i++)
        {
            var step = map.Steps[i];
            var index = step.Index;
            var flow = step.Flow;
            if (!topologyShown && flow.Kind == FlowKind.RenderSprite)
            {
                // #108: the constraint solver runs after Update, before rendering.
                if (!vm.State.IsFluid)
                {
                    if (FlowPanel.Children.Count > 0) FlowPanel.Children.Add(MutedArrow());
                    AddConstraintsCard(vm);
                }
                topologyShown = true;
                if (FlowPanel.Children.Count > 0) FlowPanel.Children.Add(MutedArrow());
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
                var topologyCard = new Border
                {
                    Child = topology,
                    HorizontalAlignment = Avalonia.Layout.HorizontalAlignment.Stretch
                };
                topologyCard.Classes.Add("flow-card");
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
                // #181: the renderer's own Material pin on the GPU Particle.
                var rendererCard = GpuRenderGraph.Renderer(particleChild, flow.Id);
                var materialPin = rendererCard is not null
                    ? RendererInputs.OuterPin(particleChild, rendererCard.Id, RendererInputs.MaterialPort) : null;
                var boundMaterialName = materialPin is null ? null : vm.Graph.CreateCurrentSnapshot().Connections
                    .Where(e => e.TargetNodeId == vm.ContainerId && e.TargetPortId == materialPin)
                    .Select(e => vm.Graph.Nodes.FirstOrDefault(n => n.Id == e.SourceNodeId)?.DisplayName)
                    .FirstOrDefault(name => !string.IsNullOrEmpty(name));
                var customBindingCount = ParticleMaterialBindings.Read(rendererCard?.Parameters).Count;
                var materialSummary = boundMaterialName is not null
                    ? $"Material: {boundMaterialName}" + (customBindingCount > 0 ? $" ({customBindingCount} bindings)" : "")
                    : customBindingCount > 0
                        ? $"Material ({customBindingCount} bindings)"
                        : "Material Pin — connect an Engine or Procedural Material";
                var summaryText = new TextBlock
                {
                    Text = materialSummary,
                    TextWrapping = TextWrapping.Wrap
                };
                summaryText.Bind(TextBlock.ForegroundProperty, new Avalonia.Markup.Xaml.MarkupExtensions.DynamicResourceExtension("EffectMutedForegroundBrush"));
                panel.Children.Add(summaryText);
                // #285: a decal that reads the camera follows one camera.
                if (rendererCard is not null && GraphWorkspaceViewModel.OneCameraNote(rendererCard) is { Length: > 0 } note)
                {
                    var noteText = new TextBlock { Name = "CardNote", Text = note, TextWrapping = TextWrapping.Wrap };
                    noteText.Bind(TextBlock.ForegroundProperty, new Avalonia.Markup.Xaml.MarkupExtensions.DynamicResourceExtension("EffectMutedForegroundBrush"));
                    panel.Children.Add(noteText);
                }
                if (rendererCard is not null) panel.Children.Add(new RendererBoxNote { Place = BoxPlace(vm, rendererCard.Id) }); // #413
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

            var border = new Border
            {
                Child = panel,
                HorizontalAlignment = Avalonia.Layout.HorizontalAlignment.Stretch
            };
            border.Classes.Add("flow-card");
            if (flow.Kind == FlowKind.RenderSprite) MarkNotDrawn(vm, GpuRenderGraph.Renderer(particleChild, flow.Id), border, panel);
            if (flow.Kind is FlowKind.Spawn or FlowKind.RenderSprite)
                border.Classes.Add("clickable");
            if (_selectedRenderFlow == flow.Id)
                border.Classes.Add("selected");
            border.PointerPressed += (_, e) =>
            {
                if (!e.GetCurrentPoint(border).Properties.IsLeftButtonPressed) return;
                if (flow.Kind is FlowKind.Spawn or FlowKind.RenderSprite)
                {
                    _selectedLocalFields = false;
                    _selectedConstraints = false;
                    InspectRenderFlow(flow.Id);
                    e.Handled = true;
                }
                if (e.ClickCount >= 2 && (flow.Kind is FlowKind.Spawn or FlowKind.Update) &&
                    step.Kernel is { } kernel)
                {
                    _selection = null;
                    _selectedLocalFields = false;
                    vm.EnterKernel(kernel.Id);
                    e.Handled = true;
                }
            };
            if (flow.Kind == FlowKind.RenderSprite)
            {
                var rendererNode = GpuRenderGraph.Renderer(particleChild, flow.Id);
                var sortOrder = DrawOrder.Order(rendererNode?.Parameters);
                rendererCards.Add((RenderTargets.Slot(rendererNode?.Parameters), sortOrder, rendererNode?.Id, flow.Id, border));
            }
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
            var children = rendererCards.Where(item => item.Slot == slot)
                .OrderBy(item => item.SortOrder)
                .Select(item => (item.NodeId, item.FlowId, item.Card))
                .ToArray();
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
                    OfferedRenderers, RendererLabel, (def, slot) => Run(() => AddRenderer(vm, def, slot)), vm.Graph.NotDrawnKind);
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

    // The GPU particle's graph as an editing workspace: its GPU Ribbon Renderers are nodes there.
    private static LiberaFx.ViewModels.Graph.GraphWorkspaceViewModel ParticleGraph(GpuWorkspaceViewModel vm) =>
        vm.Graph.Document.WorkspaceAtPath([.. vm.Graph.GraphPath, vm.ContainerId]);

    private static RendererBoxPlace BoxPlace(GpuWorkspaceViewModel vm, Guid renderer) =>
        new(vm.Graph.Document, [.. vm.Graph.GraphPath, vm.ContainerId], renderer);

    private void AddRibbon(GpuWorkspaceViewModel vm, string? slot = null)
    {
        var graph = ParticleGraph(vm);
        var count = graph.Nodes.Count(node => RibbonRendererSchema.Is(node.Definition.Kind));
        var ribbon = graph.CreateGpuRibbonRenderer(720, 80 + count * 180);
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
    private List<(string? Slot, int SortOrder, Guid? NodeId, string? FlowId, Border Card)> RibbonCards(GpuWorkspaceViewModel vm, bool canEdit, int firstNumber)
    {
        var text = LocalizationService.Shared;
        var cards = new List<(string? Slot, int SortOrder, Guid? NodeId, string? FlowId, Border Card)>();
        var ribbons = vm.Graph.Nodes.FirstOrDefault(node => node.Id == vm.ContainerId)?.ChildGraph?.Nodes
            .Where(node => RibbonRendererSchema.Is(node.Kind)).ToArray() ?? [];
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
            panel.Children.Add(new RendererBoxNote { Place = BoxPlace(vm, id) }); // #413
            var border = new Border
            {
                Child = panel,
                HorizontalAlignment = Avalonia.Layout.HorizontalAlignment.Stretch
            };
            border.Classes.Add("flow-card");
            MarkNotDrawn(vm, ribbon, border, panel);
            border.Classes.Add("clickable");
            if (_selectedRibbonId == id)
                border.Classes.Add("selected");
            border.PointerPressed += (_, e) =>
            {
                if (!e.GetCurrentPoint(border).Properties.IsLeftButtonPressed) return;
                _selectedRibbonId = id;
                _selectedRenderFlow = null;
                _selectedLocalFields = false;
                _selectedConstraints = false;
                InspectRibbon(vm, id);
                BuildFlow();
                e.Handled = true;
            };
            cards.Add((RenderTargets.Slot(ribbon), DrawOrder.Order(ribbon.Parameters), id, null, border));
        }
        return cards;
    }

    // #391: the card of a renderer that a checked renderer of the engine does not draw: grey, with the mark before its title. Half transparent when it is drawn at none of the
    // checked quality levels.
    private static void MarkNotDrawn(GpuWorkspaceViewModel vm, GraphNodeSnapshot? renderer, Border card, StackPanel panel)
    {
        if (renderer is null) return;
        LiberaFx.Views.Controls.NotDrawnSurface.SetIsFaded(card, vm.Graph.FadedNodes.Contains(renderer.Id));
        if (vm.Graph.Nodes.FirstOrDefault(node => node.Id == vm.ContainerId) is not { } owner || vm.Graph.NotDrawnRenderer(owner, renderer) is not { IsNotDrawn: true } state) return;
        LiberaFx.Views.Controls.NotDrawnSurface.SetIsGrey(card, true);
        var title = panel.Children[0];
        panel.Children.RemoveAt(0);
        var mark = new LiberaFx.Views.Controls.NotDrawnMark { State = state };
        DockPanel.SetDock(mark, Avalonia.Controls.Dock.Left);
        panel.Children.Insert(0, new DockPanel { Children = { mark, title } });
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

    // A Target card (post-process.md §1.2) enclosing its Renderers and + Add Renderer at the bottom.
    private void AddTargetCard(
        GpuWorkspaceViewModel vm,
        string? slot,
        IReadOnlyList<(Guid? NodeId, string? FlowId, Border Card)> children,
        bool canEdit)
    {
        var text = LocalizationService.Shared;
        var stage = LiberaFx.Views.Graph.CpuParticleFlowView.TargetStage(text, slot, false, canEdit);
        var panel = new StackPanel { Spacing = 10 };
        var header = new StackPanel { Spacing = 6 };
        header.Children.Add(new TextBlock { Text = stage.Title, FontSize = 16, FontWeight = FontWeight.SemiBold, TextWrapping = TextWrapping.Wrap });
        var detail = new TextBlock { Text = stage.Detail, TextWrapping = TextWrapping.Wrap, MaxWidth = 640 };
        detail.Bind(TextBlock.ForegroundProperty, new Avalonia.Markup.Xaml.MarkupExtensions.DynamicResourceExtension("EffectMutedForegroundBrush"));
        header.Children.Add(detail);
        panel.Children.Add(header);

        if (children.Count > 0)
        {
            var childStack = new StackPanel { Spacing = 8 };
            for (var i = 0; i < children.Count; i++)
            {
                if (i > 0) childStack.Children.Add(MutedArrow());
                var entry = children[i];
                var index = i;
                var card = entry.Card;
                AttachGpuRendererInteractions(vm, slot, children, index, card, childStack, canEdit);
                childStack.Children.Add(card);
            }
            panel.Children.Add(childStack);
        }

        if (canEdit)
        {
            var add = new Button
            {
                Name = slot is null ? "AddRendererFramebuffer" : "AddRenderer_" + slot,
                Content = stage.AddRendererText,
                HorizontalAlignment = Avalonia.Layout.HorizontalAlignment.Left
            };
            add.Click += (_, _) =>
            {
                var menu = new MenuFlyout();
                foreach (var def in OfferedRenderers(RenderTargets.Kind(slot)))
                {
                    var item = new MenuItem { Header = RendererLabel(def), Tag = def };
                    LiberaFx.Views.Controls.NotDrawnMark.Put(item, vm.Graph.NotDrawnKind(def, slot));
                    item.Click += (_, _) => Run(() => AddRenderer(vm, def, slot));
                    menu.Items.Add(item);
                }
                add.Flyout = menu;
                menu.ShowAt(add);
            };
            panel.Children.Add(add);
        }

        var targetBorder = new Border
        {
            Child = panel,
            HorizontalAlignment = Avalonia.Layout.HorizontalAlignment.Stretch,
            Tag = stage
        };
        targetBorder.Classes.Add("flow-target-group");
        if (stage.CanRemove)
        {
            var targetMenu = new ContextMenu();
            var removeTarget = new MenuItem { Header = stage.RemoveText };
            removeTarget.Click += (_, _) => Run(() => RemoveTarget(vm, slot));
            targetMenu.Items.Add(removeTarget);
            targetBorder.ContextMenu = targetMenu;
        }
        FlowPanel.Children.Add(targetBorder);
    }

    private void AttachGpuRendererInteractions(
        GpuWorkspaceViewModel vm,
        string? slot,
        IReadOnlyList<(Guid? NodeId, string? FlowId, Border Card)> entries,
        int index,
        Border card,
        StackPanel childStack,
        bool canEdit)
    {
        var entry = entries[index];
        if (canEdit)
        {
            var text = LocalizationService.Shared;
            var menu = new ContextMenu();
            var moveUp = new MenuItem { Header = text.Get("DrawOrder.MoveUp"), IsEnabled = index > 0 };
            moveUp.Click += (_, _) => Run(() => MoveGpuRenderer(vm, slot, entries, index, index - 1));
            var moveDown = new MenuItem { Header = text.Get("DrawOrder.MoveDown"), IsEnabled = index + 1 < entries.Count };
            moveDown.Click += (_, _) => Run(() => MoveGpuRenderer(vm, slot, entries, index, index + 1));
            var remove = new MenuItem { Header = text.Get("Gpu.Remove") };
            remove.Click += (_, _) => Run(() => RemoveGpuRenderer(vm, entry));
            menu.Items.Add(moveUp);
            menu.Items.Add(moveDown);
            menu.Items.Add(new Separator());
            menu.Items.Add(remove);
            card.ContextMenu = menu;

            if (entries.Count > 1)
            {
                Point? dragOrigin = null;
                var dragging = false;
                card.PointerPressed += (_, e) =>
                {
                    if (!e.GetCurrentPoint(card).Properties.IsLeftButtonPressed) return;
                    if (e.Source is Visual v && v.GetSelfAndVisualAncestors().OfType<Button>().Any()) return;
                    dragOrigin = e.GetPosition(childStack);
                    dragging = false;
                };
                card.PointerMoved += (_, e) =>
                {
                    if (dragOrigin is not { } origin) return;
                    if (!e.GetCurrentPoint(childStack).Properties.IsLeftButtonPressed)
                    {
                        dragOrigin = null;
                        if (dragging) { LiberaFx.Views.Controls.CardDrag.End(card); dragging = false; }
                        return;
                    }
                    var current = e.GetPosition(childStack);
                    if (!dragging && (Math.Abs(current.X - origin.X) > 6 || Math.Abs(current.Y - origin.Y) > 6))
                    {
                        dragging = true;
                        LiberaFx.Views.Controls.CardDrag.Begin(card);
                        e.Pointer.Capture(card);
                    }
                };
                card.PointerReleased += (_, e) =>
                {
                    if (!dragging) { dragOrigin = null; return; }
                    var dropY = e.GetPosition(childStack).Y;
                    LiberaFx.Views.Controls.CardDrag.End(card);
                    dragging = false;
                    dragOrigin = null;
                    e.Pointer.Capture(null);
                    var targetIndex = index;
                    for (var i = 0; i < entries.Count; i++)
                    {
                        var bounds = entries[i].Card.Bounds;
                        if (dropY >= bounds.Top && dropY <= bounds.Bottom) { targetIndex = i; break; }
                        if (dropY < bounds.Top) { targetIndex = i; break; }
                        targetIndex = i;
                    }
                    if (targetIndex != index)
                    {
                        Run(() => MoveGpuRenderer(vm, slot, entries, index, targetIndex));
                        e.Handled = true;
                    }
                };
                card.PointerCaptureLost += (_, _) =>
                {
                    dragOrigin = null;
                    if (dragging) { LiberaFx.Views.Controls.CardDrag.End(card); dragging = false; }
                };
            }
        }
    }

    private void RemoveGpuRenderer(GpuWorkspaceViewModel vm, (Guid? NodeId, string? FlowId, Border Card) entry)
    {
        if (entry.FlowId is { } flowId)
        {
            vm.Edit(new() { Action = "flow-remove", NodeId = flowId });
            return;
        }
        if (entry.NodeId is { } ribbonId)
        {
            var graph = ParticleGraph(vm);
            if (graph.Nodes.FirstOrDefault(node => node.Id == ribbonId) is { } node) graph.DeleteRendererCard(node);
            BuildFlow();
        }
    }

    private void MoveGpuRenderer(
        GpuWorkspaceViewModel vm,
        string? slot,
        IReadOnlyList<(Guid? NodeId, string? FlowId, Border Card)> entries,
        int fromIndex,
        int toIndex)
    {
        if (fromIndex == toIndex || toIndex < 0 || toIndex >= entries.Count) return;
        var moving = entries[fromIndex];
        var target = entries[toIndex];
        var graph = ParticleGraph(vm);
        var drawOrderIndex = toIndex;
        if (slot is null && moving.NodeId is { } movingId)
        {
            var scopes = graph.DrawOrderScopes();
            if (DrawOrder.Find(scopes, movingId) is var (scope, movingEntry))
            {
                var section = scope.Section(null, movingEntry.GroupIndex);
                var currentInGroup = section.ToList().FindIndex(e => e.Renderer.Id == movingId);
                if (currentInGroup >= 0)
                    drawOrderIndex = Math.Clamp(currentInGroup + (toIndex - fromIndex), 0, Math.Max(0, section.Count - 1));
            }
        }
        graph.Document.History.RunCompound(LocalizationService.Shared.Get("Messages.History.DrawOrderMove"), () =>
        {
            if (moving.FlowId is { } movingFlow && target.FlowId is { } targetFlow)
            {
                var targetFlowIndex = vm.State.Program.Flow.FindIndex(f => f.Id == targetFlow);
                if (targetFlowIndex >= 0)
                    vm.Edit(new() { Action = "flow-move", NodeId = movingFlow, Input = targetFlowIndex });
            }
            if (moving.NodeId is { } nodeId)
                graph.MoveDrawOrderEntry(nodeId, slot, null, drawOrderIndex);
        });
        BuildFlow();
    }

    private void RemoveTarget(GpuWorkspaceViewModel vm, string? slot)
    {
        var graph = ParticleGraph(vm);
        var renderers = graph.Nodes.Where(node => RenderTargets.Slot(node.Parameters) == slot &&
            (GpuRenderGraph.IsRenderer(node.Definition.Kind) || RibbonRendererSchema.Is(node.Definition.Kind))).ToArray();
        foreach (var flowId in renderers.Where(node => GpuRenderGraph.IsRenderer(node.Definition.Kind))
                     .Select(node => node.Parameters?.FirstOrDefault(p => p.Id == GpuRenderGraph.FlowIdParameter)?.Value.ToString())
                     .OfType<string>().ToArray())
            if (vm.State.Program.Flow.Any(flow => flow.Id == flowId)) vm.Edit(new() { Action = "flow-remove", NodeId = flowId });
        graph = ParticleGraph(vm);
        foreach (var ribbon in graph.Nodes.Where(node => RibbonRendererSchema.Is(node.Definition.Kind) &&
                     RenderTargets.Slot(node.Parameters) == slot).ToArray())
            graph.DeleteRendererCard(ribbon);
        BuildFlow();
    }

    // The GPU renderers a Target can take, from their gpuParticle cards (#121): Sprite, Model, Metaball, Ribbon.
    internal static IReadOnlyList<GraphNodeDefinition> OfferedRenderers(string targetKind) =>
        RendererCardContext.Offered(GraphNodeDefinition.All, RendererCardContext.GpuParticle, RendererCardLabel, targetKind)
            .Where(def => def.Kind == RibbonRendererSchema.GpuKind || GpuRendererOf(def) is not null).ToArray();

    private static string RendererCardLabel(RendererCard card) =>
        string.IsNullOrEmpty(card.DisplayNameKey) ? card.Name : LocalizationService.Shared.Get(card.DisplayNameKey);

    private static string RendererLabel(GraphNodeDefinition def) => RendererCardLabel(def.Card(RendererCardContext.GpuParticle)!);

    private static GpuSpriteRenderer? GpuRendererOf(GraphNodeDefinition def) =>
        def.Kind == GpuRenderGraph.SpriteRendererKind ? GpuSpriteRenderer.Sprite
        : def.Kind == GpuRenderGraph.ModelRendererKind ? GpuSpriteRenderer.Model
        : def.Kind == GpuRenderGraph.MetaballRendererKind ? GpuSpriteRenderer.Metaball
        : def.Kind == GpuRenderGraph.DecalRendererKind ? GpuSpriteRenderer.Decal : null;

    /// <summary>Adds a GPU renderer under a Target: a render step (Sprite / Model / Metaball) or a GPU Ribbon Renderer.</summary>
    internal void AddRenderer(GpuWorkspaceViewModel vm, GraphNodeDefinition def, string? slot)
    {
        if (def.Kind == RibbonRendererSchema.GpuKind)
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
        void Set(GpuSpawnShapeSettings shape) => vm.Edit(new() { Action = "flow-update", Flow = flow with { SpawnShape = shape } });
        // #192: one point, or a shape of the Attribute Graph.
        IReadOnlyList<(string Name, bool Current, Action Choose)> Others() =>
            [(LocalizationService.Shared.Get("Gpu.EmitterShape.Point"), current.PointSet is null && current.Kind == GpuSpawnShapeKind.Point, () => Set(new()))];
        var target = new LiberaFx.Views.Graph.EmitShapeTarget(() => (current.PointSet ?? "", current.Pick),
            name => Set(new() { PointSet = name, Picked = current.Pick }), pick => Set(new() { PointSet = current.PointSet, Picked = pick }),
            (root, name, pick) => vm.WithSpawnShape(root, flow.Id, new() { PointSet = name, Picked = pick ?? current.Pick }), () => !vm.Graph.IsReadOnly, Others);
        panel.Children.Add(new LiberaFx.Views.Graph.EmitShapeEditor(vm.Graph, target));
        if (current.PointSet is { } shape)
            panel.Children.Add(new LiberaFx.Views.Graph.PointSetPicture(() => vm.Graph.ReferencedPointSet(shape)) { HorizontalAlignment = Avalonia.Layout.HorizontalAlignment.Left });
        panel.Children.Add(new TextBlock
        {
            Text = LocalizationService.Shared.Get("Gpu.EmitterShapeHelp"),
            TextWrapping = TextWrapping.Wrap
        });
        if (current.PointSet is null && current.Kind != GpuSpawnShapeKind.Point)
            panel.Children.Add(new TextBlock { Text = LocalizationService.Shared.Get("Gpu.EmitterShapeOld"), TextWrapping = TextWrapping.Wrap });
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
