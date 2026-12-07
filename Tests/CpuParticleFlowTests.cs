using System.Text.Json;
using System.Text.Json.Nodes;
using Avalonia.Automation.Peers;
using Avalonia.Automation.Provider;
using Avalonia.Controls;
using Avalonia.Threading;
using Avalonia.VisualTree;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Compilation;
using LiberaFx.Services.Assets;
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

    public static void Run()
    {
        CheckMaterialConnectionPreservedAcrossOverview();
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
            Require(Buttons().Length == 5, "CPU Flow must show Emission, Spawn, Update, Topology and Draw.");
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
                graph.Nodes.Any(node => node.Definition.Kind.Value == RenderGraphSchema.ViewKind),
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
                var unavailable = flow.FindControl<TextBlock>("TrailChainUnavailable")!;
                Require(unavailable.IsEffectivelyVisible && unavailable.Text == text.Get("Particle.TrailChainUnavailable"),
                    "CPU Flow must explain that Trail/Chain is unavailable in the selected language.");
            }
            Require(GraphSnapshot.ContentEquals(beforeLanguage, graph.CreateSnapshot()),
                "Language changes must not affect saved names or graph history.");

            flow.FindControl<Expander>("FlowNotes")!.IsExpanded = true;
            Pump();
            Invoke(flow.FindControl<Button>("AddNoteButton")!);
            var note = graph.CommentNodes.Single();
            note.CommentText = "Preserved CPU Flow note";
            var withNote = graph.CreateSnapshot();
            GraphValidator.ValidateDocument(withNote);
            var restored = JsonSerializer.Deserialize<GraphSnapshot>(JsonSerializer.Serialize(withNote))!;
            Require(GraphSnapshot.ContentEquals(withNote, restored), "Flow notes and nested edits must roundtrip.");
            using var stream = new MemoryStream();
            new ProjectFileService().SaveAsync(stream, graph).GetAwaiter().GetResult();
            stream.Position = 0;
            var project = ProjectDocumentReader.LoadAsync(stream).GetAwaiter().GetResult();
            Require(GraphSnapshot.ContentEquals(withNote, project.Graph), "CPU Flow must preserve the project format.");
            Require(history.Undo() && history.Undo() &&
                GraphSnapshot.ContentEquals(beforeLanguage, graph.CreateSnapshot()),
                "Note text and creation must use the document's ordinary undo history.");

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
                .Single(m => m.Tag is GraphNodeDefinition { TypeName: "CpuParticleSpriteAnimationDraw" });
            Require((string?)animItem.Header == "CPU Sprite Animation Renderer",
                "The animation renderer menu must use the renderer display name.");
            animItem.RaiseEvent(new Avalonia.Interactivity.RoutedEventArgs(MenuItem.ClickEvent));
            rendererMenu.Hide();
            Pump();
            Require(graph.Nodes.Count(n => CpuParticleSchema.IsRenderer(n.Definition.Kind)) == 2 &&
                graph.Nodes.Any(n => CpuParticleSchema.Name(n.Definition.Kind) == "CpuParticleSpriteAnimationDraw"),
                "Picking Sprite Animation Draw from + Add Renderer must add CpuParticleSpriteAnimationDraw.");
            Require(graph.Nodes.Count(n => CpuParticleSchema.Name(n.Definition.Kind) == "CpuParticleInputMaterial") == 2,
                "Adding a second Renderer must automatically create and wire a second CpuParticleInputMaterial.");
            graph.NavigateToGraph(0);
            Pump();
            cpuNode = graph.Nodes.Single(n => n.Id == cpu.Id);
            var materialPorts = cpuNode.Definition.InputPorts?.Where(p => p.PortType is "Material" or "ProceduralMaterial").ToArray() ?? [];
            Require(materialPorts.Length == 2 && materialPorts[0].Name != materialPorts[1].Name &&
                materialPorts.Any(p => p.Name.Contains("#1", StringComparison.Ordinal)) &&
                materialPorts.Any(p => p.Name.Contains("CPU Sprite Animation Renderer #2", StringComparison.Ordinal)),
                "Adding a second Renderer must expose 2 distinctly named ProceduralMaterial input ports on the parent CpuParticle node.");
            graph.EnterGraph(cpuNode);
            Pump();
            var removeRendererBtn = editor.GetVisualDescendants().OfType<Button>()
                .Last(b => b.IsEffectivelyVisible && b.Content as string == text.Get("Cpu.Flow.RemoveRenderer"));
            Invoke(removeRendererBtn);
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
            Require(inline.IsCpuParticleOverview && Buttons().Length == 5,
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
            Require(!inline.IsReadOnly && inline.IsCpuParticleOverview && Buttons().Length == 5,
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
