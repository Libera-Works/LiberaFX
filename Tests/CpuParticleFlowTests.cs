using System.Text.Json;
using System.Text.Json.Nodes;
using Avalonia;
using Avalonia.Automation.Peers;
using Avalonia.Automation.Provider;
using Avalonia.Controls;
using Avalonia.Input;
using Avalonia.Threading;
using Avalonia.VisualTree;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Converter.Cpu;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.Mcp;
using LiberaFx.Services.Project;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;
using LiberaFx.Views.Graph;

namespace LiberaFx.Tests;

internal static class CpuParticleFlowTests
{
    private static void CheckMaterialConnectionPreservedAcrossOverview()
    {
        var history = new UndoRedoManager();
        var graph = new GraphWorkspaceViewModel(history);
        var mat = graph.CreateNode(GraphNodeDefinition.Core.Single(n => n.TypeName == "ProceduralMaterial").Kind, 80, 80);
        var cpu = graph.CreateNode(GraphNodeDefinition.Core.Single(n => n.TypeName == "CpuParticle").Kind, 320, 80);
        var matPort = cpu.InputPorts.Single(p => p.PortType is "Material" or "ProceduralMaterial").Id;
        Require(graph.TryConnectNodes(mat, cpu, out var err, matPort, "value"), $"Connect failed: {err}");
        Require(graph.Connections.Count == 1, "Expected 1 connection before EnterGraph.");
        var editor = new GraphEditorView { DataContext = graph };
        var window = new Window { Width = 1000, Height = 800, Content = editor };
        window.Show();
        try
        {
            Avalonia.Threading.Dispatcher.UIThread.RunJobs();
            Require(graph.EnterGraph(cpu), "EnterGraph failed.");
            Avalonia.Threading.Dispatcher.UIThread.RunJobs();
            graph.NavigateToGraph(0);
            Avalonia.Threading.Dispatcher.UIThread.RunJobs();
            Require(graph.Connections.Count == 1, $"Expected 1 connection after NavigateToGraph(0), got {graph.Connections.Count}.");
        }
        finally { window.Close(); }
    }

    // #469: the stage Connect in the Flow of a CPU and a GPU particle: "+", dragging, the menu, the way out of an error, Undo.
    private static void CheckConnect()
    {
        var text = LocalizationService.Shared;
        foreach (var kind in new[] { "CpuParticle", "GpuParticle" })
        {
            var history = new UndoRedoManager();
            var graph = new GraphWorkspaceViewModel(history);
            var particle = kind == "CpuParticle" ? graph.CreateNode(new GraphNodeKind(kind), 80, 80).Id : GpuParticleEditorService.Create(graph).Id;
            var editor = new GraphEditorView { DataContext = graph };
            var window = new Window { Width = 1000, Height = 1600, Content = editor };
            window.Show();
            try
            {
                Pump();
                void Enter()
                {
                    if (kind == "CpuParticle") Require(graph.EnterGraph(graph.GetNode(particle)), "The particle opens.");
                    else graph.OpenGpuEditor(graph.GetNode(particle));
                    Pump();
                }
                Enter();
                ConnectStageView View() => editor.GetVisualDescendants().OfType<ConnectStageView>().Single(view => view.IsEffectivelyVisible);
                Border[] Cards() => View().GetVisualDescendants().OfType<Border>().Where(card => card.Classes.Contains("flow-card")).ToArray();
                Button Named(string name) => View().GetVisualDescendants().OfType<Button>().Single(button => button.Name == name);
                string Order() => string.Concat(graph.ConnectCards(particle).Select(item => item.Card.Kind == GraphLayers.ParticleTopologyKind ? "T" : "C"));
                void Add(GraphNodeKind card)
                {
                    var button = Named("AddConnectCard");
                    Invoke(button);
                    Pump();
                    var menu = (MenuFlyout)button.Flyout!;
                    menu.Items.OfType<MenuItem>().Single(item => Equals(item.Tag, card)).RaiseEvent(new Avalonia.Interactivity.RoutedEventArgs(MenuItem.ClickEvent));
                    menu.Hide();
                    Pump();
                }
                void Drag(Border card, double y)
                {
                    var from = card.TranslatePoint(new Avalonia.Point(120, 16), window)!.Value;
                    var to = View().TranslatePoint(new Avalonia.Point(130, y), window)!.Value;
                    var pointer = new Pointer(Pointer.GetNextFreeId(), PointerType.Mouse, true);
                    var held = new PointerPointProperties(RawInputModifiers.LeftMouseButton, PointerUpdateKind.Other);
                    card.RaiseEvent(new PointerPressedEventArgs(card, pointer, window, from, 0, new(RawInputModifiers.LeftMouseButton, PointerUpdateKind.LeftButtonPressed), KeyModifiers.None));
                    foreach (var at in new[] { from + new Avalonia.Point(0, 12), to })
                        card.RaiseEvent(new PointerEventArgs(InputElement.PointerMovedEvent, card, pointer, window, at, 1, held, KeyModifiers.None));
                    card.RaiseEvent(new PointerReleasedEventArgs(card, pointer, window, to, 2, new(RawInputModifiers.None, PointerUpdateKind.LeftButtonReleased), KeyModifiers.None, MouseButton.Left));
                    Pump();
                }
                Require(Cards().Length == 0, $"A new {kind} joins nothing.");
                Add(GraphLayers.ParticleTopologyKind);
                Require(Order() == "T" && Cards().Length == 1, $"{kind}: + adds a Topology and the Flow shows it.");
                Add(kind == "CpuParticle" ? GraphLayers.ParticleConstraintKind : GraphLayers.ParticleTopologyKind);
                Require(Cards().Length == 2, $"{kind}: + adds the second card below.");
                var before = graph.ConnectCards(particle).Select(item => item.Card.Id).ToArray();
                Drag(Cards()[1], 40);
                Require(graph.ConnectCards(particle).Select(item => item.Card.Id).SequenceEqual(before.Reverse()), $"{kind}: dragging a card up moves it.");
                Require(history.Undo(), "A move is one undo step.");
                Pump();
                Require(graph.ConnectCards(particle).Select(item => item.Card.Id).SequenceEqual(before) &&
                    View().GetVisualDescendants().OfType<Button>().Where(button => button.Name == "OpenConnectCard").Select(button => (Guid)button.Tag!).SequenceEqual(before),
                    $"{kind}: Undo puts the card back, also in the Flow.");
                if (kind == "CpuParticle")
                {
                    // The Topology of a new card has no ◆ yet: the Constraint says so, and its button adds a Topology that has one.
                    Require(graph.ConnectCards(particle)[1].Problem == ParticleConnect.Problem.NoTopology &&
                        View().GetVisualDescendants().OfType<TextBlock>().Single(block => block.Name == "ConnectProblem").Text == text.Get("Particle.Connect.Problem.NoTopology"),
                        "The Constraint says that it has no links.");
                    Invoke(Named("RepairConstraint"));
                    Pump();
                    Require(Order() == "TTC" && View().GetVisualDescendants().OfType<TextBlock>().All(block => block.Name != "ConnectProblem"), "The button adds a Topology above it.");
                    Require(history.Undo(), "That is one undo step.");
                    Pump();
                    Require(Order() == "TC", "Undo takes the Topology away.");
                    // The other way out: the Topology of the links is below, and a click moves it up.
                    Invoke(Named("RepairConstraint"));
                    Pump();
                    Drag(Cards()[1], 5000);
                    Require(Order() == "TCT" && graph.ConnectCards(particle)[1].Problem == ParticleConnect.Problem.Below, "The Topology of the links is below the Constraint.");
                    Invoke(Named("RepairConstraint"));
                    Pump();
                    Require(Order() == "TTC" && View().GetVisualDescendants().OfType<TextBlock>().All(block => block.Name != "ConnectProblem"), "The button moves the Topology up.");
                    while (Order() != "TC") { Require(history.Undo(), "Each click is one undo step."); Pump(); }
                }
                var last = Cards()[1];
                last.RaiseEvent(new Avalonia.Input.ContextRequestedEventArgs());
                Pump();
                var items = last.ContextMenu!.Items.OfType<MenuItem>().ToArray();
                Require(items[0].IsEnabled && !items[1].IsEnabled, "The last card can only move up.");
                items[2].RaiseEvent(new Avalonia.Interactivity.RoutedEventArgs(MenuItem.ClickEvent));
                last.ContextMenu?.Close();
                Pump();
                Require(Order() == "T" && Cards().Length == 1, $"{kind}: Remove takes the card away.");
                Invoke(Named("OpenConnectCard"));
                Pump();
                Require(graph.IsParticleTopologyGraph && graph.CurrentGraphPath.Count == 3, $"{kind}: Edit Graph opens the card's graph.");
            }
            finally { window.Close(); }

            void Pump()
            {
                Dispatcher.UIThread.RunJobs();
                window.UpdateLayout();
                Dispatcher.UIThread.RunJobs();
            }
        }
    }

    public static void Run()
    {
        CheckMaterialConnectionPreservedAcrossOverview();
        CheckConnect();
        var text = LocalizationService.Shared;
        var language = text.SelectedLanguage;
        var history = new UndoRedoManager();
        var source = new GraphWorkspaceViewModel(new UndoRedoManager());
        var cpu = source.CreateNode(GraphNodeDefinition.Core.Single(node => node.TypeName == "CpuParticle").Kind, 80, 80);
        var saved = source.CreateSnapshot();
        var graph = new GraphWorkspaceViewModel(history);
        graph.InitializeFromSnapshot(JsonSerializer.Deserialize<GraphSnapshot>(JsonSerializer.Serialize(saved))!);
        var editor = new GraphEditorView { DataContext = graph };
        var window = new Window { Width = 1000, Height = 800, Content = editor };
        window.Show();
        try
        {
            Pump();
            Require(!graph.IsCpuParticleOverview, "The root graph must remain the ordinary node canvas.");
            Require(graph.EnterGraph(graph.Nodes.Single(node => node.Id == cpu.Id)), "Saved CPU systems remain navigable.");
            Pump();
            var flow = editor.GetVisualDescendants().OfType<CpuParticleFlowView>()
                .Single(view => ReferenceEquals(view.DataContext, graph));
            Require(flow.IsEffectivelyVisible && !editor.FindControl<ScrollViewer>("GraphScrollViewer")!.IsVisible,
                "The CPU overview must display Flow cards instead of structural graph nodes.");
            var originalIds = graph.Nodes.Select(node => node.Id).Order().ToArray();
            Require(Buttons().Length == 4, "CPU Flow must show Emission, Spawn, Update and Draw; Connect has cards of its own.");
            var beforeNavigation = graph.CreateSnapshot();
            Open("ParticleEmission");
            Require(!graph.IsCpuParticleOverview && graph.CurrentGraphPath.Count == 2,
                "Emission must open the editable host graph.");
            var rectangles = editor.GetVisualDescendants().OfType<GraphNodeView>()
                .Where(v => v.DataContext is GraphNodeViewModel n && graph.Nodes.Contains(n))
                .Select(v => { var n = (GraphNodeViewModel)v.DataContext!; return new Avalonia.Rect(n.X, n.Y, v.Bounds.Width, v.Bounds.Height); }).ToArray();
            Require(rectangles.Length == graph.Nodes.Count && rectangles.SelectMany((r, i) => rectangles.Skip(i + 1).Select(other => r.Intersects(other))).All(intersects => !intersects),
                "Default Emission nodes must not overlap at their measured UI sizes.");
            graph.NavigateToGraph(1);
            Pump();
            Open("CpuParticleSpawn");
            Require(!graph.IsCpuParticleOverview && graph.CurrentGraphPath.Count == 2,
                "The Spawn card must open the ordinary per-particle child graph.");
            Require(GraphSnapshot.ContentEquals(beforeNavigation, graph.CreateSnapshot()),
                "Opening a Flow stage must not rewrite a saved graph or add an edit.");
            graph.CreateNode(GraphNodeDefinition.Core.Single(node => node.TypeName == "CpuParticleSetLife").Kind, 800, 100);
            var edited = graph.CreateSnapshot();
            Require(history.Undo() && GraphSnapshot.ContentEquals(beforeNavigation, graph.CreateSnapshot()),
                "Undo inside a Flow stage must restore the saved document.");
            Require(history.Redo() && GraphSnapshot.ContentEquals(edited, graph.CreateSnapshot()),
                "Redo inside a Flow stage must restore the same edit and IDs.");
            graph.NavigateToGraph(1);
            Pump();
            Require(graph.IsCpuParticleOverview && originalIds.SequenceEqual(graph.Nodes.Select(node => node.Id).Order()),
                "Returning from an edited stage must retain structural stage identities.");
            Open("CpuParticleUpdate");
            Require(!graph.IsCpuParticleOverview && graph.CurrentGraphPath.Count == 2,
                "The Update card must open its own child graph.");
            graph.NavigateToGraph(1);
            Pump();
            var beforeDraw = graph.CreateSnapshot();
            Open("CpuParticleSpriteDraw");
            Require(!graph.IsCpuParticleOverview && graph.CurrentGraphPath.Count == 2 &&
                graph.Nodes.Any(node => node.Definition.Kind.Value == RenderGraphSchema.OutputKind) &&
                graph.Nodes.Any(node => node.Definition.Kind.Value == LiberaFx.Converter.Cpu.RenderGraphOrientationLowering.FacingKind),
                "The renderer card must open its real, editable Render Graph child graph.");
            Require(!graph.CanCreateNode(GraphNodeDefinition.All.Single(d => d.TypeName == "CpuParticleSpawn").Kind, out _) &&
                !graph.CanCreateNode(GraphNodeDefinition.All.Single(d => d.TypeName == RenderGraphSchema.OutputKind).Kind, out _) &&
                graph.CanCreateNode(GraphNodeDefinition.All.Single(d => d.TypeName == "MatrixAxes").Kind, out _) &&
                graph.CanCreateNode(GraphNodeDefinition.All.Single(d => d.TypeName == RenderGraphSchema.ParticleKind).Kind, out _),
                "A Render Graph accepts pure value nodes and context reads only.");
            graph.NavigateToGraph(1);
            Pump();
            Require(graph.IsCpuParticleOverview && flow.FindControl<ScrollViewer>("FlowContent")!.IsEffectivelyVisible &&
                GraphSnapshot.ContentEquals(beforeDraw, graph.CreateSnapshot()),
                "Returning from the Render Graph must restore Flow without changing the graph.");
            Require(!graph.CanCreateNode(GraphNodeDefinition.All.Single(d => d.TypeName == RenderGraphSchema.ViewKind).Kind, out _),
                "Render View is only available inside a Render Graph.");
            graph.NavigateBack();
            Pump();
            Require(!graph.IsCpuParticleOverview && graph.CurrentGraphPath.Count == 2,
                "Navigation history must restore the Render Graph.");
            graph.NavigateForward();
            Pump();
            Require(flow.FindControl<ScrollViewer>("FlowContent")!.IsEffectivelyVisible,
                "Forward navigation must restore Flow.");

            var beforeLanguage = graph.CreateSnapshot();
            foreach (var id in new[] { "en", "ja" })
            {
                text.SelectedLanguage = text.Languages.Single(item => item.Id == id);
                Pump();
                var heading = ((CpuParticleFlowStage)Buttons()[0].Tag!).Title;
                Require(heading == "1. " + text.Get("Emission.Node.ParticleEmission"), "Flow labels must follow the UI language.");
            }
            Require(GraphSnapshot.ContentEquals(beforeLanguage, graph.CreateSnapshot()),
                "Language changes must not affect saved names or graph history.");

            Require(flow.FindControl<Expander>("FlowNotes") is null, "The CPU Flow has no notes card.");
            var flowSnapshot = graph.CreateSnapshot();
            using var stream = new MemoryStream();
            new ProjectFileService().SaveAsync(stream, graph).GetAwaiter().GetResult();
            stream.Position = 0;
            var project = ProjectDocumentReader.LoadAsync(stream).GetAwaiter().GetResult();
            Require(GraphSnapshot.ContentEquals(flowSnapshot, project.Graph), "CPU Flow must preserve the project format.");

            // Test auto-exposed Material Pin and + Add Sprite Renderer / Remove in CPU Particle Flow
            graph.NavigateToGraph(0);
            Pump();
            var cpuNode = graph.Nodes.Single(n => n.Id == cpu.Id);
            Require(cpuNode.Definition.InputPorts?.Count(p => p.PortType is "Material" or "ProceduralMaterial") == 1,
                "A default CpuParticle node must automatically expose 1 Material input port for its Sprite Draw.");
            Require(cpuNode.Definition.InputPorts!.Any(p => p.Name == "CPU Sprite Renderer: Material"),
                "The default renderer Material port must use the renderer display name.");
            graph.EnterGraph(cpuNode);
            Pump();
            var addRendererBtn = editor.GetVisualDescendants().OfType<Button>()
                .First(b => b.IsEffectivelyVisible && b.Content as string == text.Get("Cpu.Flow.AddRenderer"));
            Invoke(addRendererBtn);
            Pump();
            var rendererMenu = (MenuFlyout)addRendererBtn.Flyout!;
            var animItem = rendererMenu.Items.OfType<MenuItem>()
                .Single(m => m.Tag is GraphNodeDefinition { TypeName: "CpuParticleSpriteDraw" });
            Require((string?)animItem.Header == "CPU Sprite Renderer",
                "The sprite renderer menu must use the renderer display name.");
            animItem.RaiseEvent(new Avalonia.Interactivity.RoutedEventArgs(MenuItem.ClickEvent));
            rendererMenu.Hide();
            Pump();
            Require(graph.Nodes.Count(n => CpuParticleSchema.Name(n.Definition.Kind) == "CpuParticleSpriteDraw") == 2,
                "Picking the Sprite renderer from + Add Renderer must add a second CpuParticleSpriteDraw.");
            Require(graph.Nodes.Count(n => CpuParticleSchema.Name(n.Definition.Kind) == "CpuParticleInputMaterial") == 2,
                "Adding a second Renderer must automatically create and wire a second CpuParticleInputMaterial.");
            graph.NavigateToGraph(0);
            Pump();
            cpuNode = graph.Nodes.Single(n => n.Id == cpu.Id);
            var materialPorts = cpuNode.Definition.InputPorts?.Where(p => p.PortType is "Material" or "ProceduralMaterial").ToArray() ?? [];
            Require(materialPorts.Length == 2 && materialPorts[0].Name != materialPorts[1].Name &&
                materialPorts.Any(p => p.Name.Contains("#1", StringComparison.Ordinal)) &&
                materialPorts.Any(p => p.Name.Contains("CPU Sprite Renderer #2", StringComparison.Ordinal)),
                "Adding a second Renderer must expose 2 distinctly named ProceduralMaterial input ports on the parent CpuParticle node.");
            graph.EnterGraph(cpuNode);
            Pump();
            var rendererCard = editor.GetVisualDescendants().OfType<Border>()
                .Last(b => b.IsEffectivelyVisible && b.Classes.Contains("cpu-flow-stage") && b.DataContext is LiberaFx.Views.Graph.CpuParticleFlowStage { IsDraw: true });
            rendererCard.RaiseEvent(new Avalonia.Input.ContextRequestedEventArgs());
            Pump();
            var removeRendererItem = rendererCard.ContextMenu!.Items.OfType<MenuItem>()
                .Single(m => Equals(m.Header, text.Get("Cpu.Flow.RemoveRenderer")));
            removeRendererItem.RaiseEvent(new Avalonia.Interactivity.RoutedEventArgs(MenuItem.ClickEvent));
            rendererCard.ContextMenu.Close();
            Pump();
            Require(graph.Nodes.Count(n => CpuParticleSchema.IsRenderer(n.Definition.Kind)) == 1,
                "Clicking Remove must remove the extra Renderer.");
            Require(graph.Nodes.Count(n => CpuParticleSchema.Name(n.Definition.Kind) == "CpuParticleInputMaterial") == 1,
                "Clicking Remove must also remove the unused CpuParticleInputMaterial.");

            graph.NavigateToGraph(0);
            var inline = graph.OpenInlineGraph(graph.GetNode(cpu.Id));
            editor = new GraphEditorView { DataContext = inline };
            window.Content = editor;
            Pump();
            Require(inline.IsCpuParticleOverview && Buttons().Length == 4,
                "Inline CPU systems must expose the same Flow projection.");
            Open("CpuParticleSpawn");
            Require(inline.CurrentGraphPath.Count == 2 && !inline.IsCpuParticleOverview,
                "Opening an inline stage must navigate into the stage within the inline workspace.");
            inline.NavigateToGraph(1);
            graph.NavigateToGraph(0);
            graph.DeleteNode(graph.GetNode(cpu.Id));
            Pump();
            Require(inline.IsReadOnly && !inline.IsCpuParticleOverview && Buttons().Length == 0,
                "A removed inline system must not retain actionable stale Flow cards.");
            Require(history.Undo(), "Removing an inline CPU system must remain undoable.");
            Pump();
            Require(!inline.IsReadOnly && inline.IsCpuParticleOverview && Buttons().Length == 4,
                "Undo must reconnect the inline Flow to the restored stage identities.");
        }
        finally
        {
            window.Close();
            text.SelectedLanguage = language;
        }

        Button[] Buttons() => editor.GetVisualDescendants().OfType<Button>()
            .Where(button => button.IsEffectivelyVisible && button.Tag is CpuParticleFlowStage).ToArray();
        void Open(string kind)
        {
            Invoke(Buttons().Single(button => button.Tag is CpuParticleFlowStage { Node: { } node } &&
                CpuParticleSchema.Name(node.Definition.Kind) == kind));
            Pump();
        }
        void Pump()
        {
            Dispatcher.UIThread.RunJobs();
            window.UpdateLayout();
            Dispatcher.UIThread.RunJobs();
        }
    }

    private static void Invoke(Button button) =>
        new ButtonAutomationPeer(button).GetProvider<IInvokeProvider>()!.Invoke();

    private static void Require(bool condition, string message)
    {
        if (!condition)
        {
            throw new InvalidOperationException(message);
        }
    }
}
