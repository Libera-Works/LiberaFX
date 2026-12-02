using System.Text.Json;
using Avalonia.Automation.Peers;
using Avalonia.Automation.Provider;
using Avalonia.Controls;
using Avalonia.Threading;
using Avalonia.VisualTree;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Project;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;
using LiberaFx.Views.Graph;

namespace LiberaFx.Tests;

internal static class CpuParticleFlowTests
{
    public static void Run()
    {
        CheckSharedRendererRoleIdentity();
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
            Require(Buttons().Length == 3, "The fixed CPU Flow has exactly Spawn, Update and Draw actions.");
            var beforeNavigation = graph.CreateSnapshot();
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
            Require(graph.IsCpuParticleOverview &&
                graph.InspectorNode is { } draw && CpuParticleSchema.Name(draw.Definition.Kind) == "CpuParticleSpriteDraw" &&
                GraphSnapshot.ContentEquals(beforeDraw, graph.CreateSnapshot()),
                "Draw must select the existing Inspector target without creating a graph edit.");

            var beforeLanguage = graph.CreateSnapshot();
            foreach (var id in new[] { "en", "ja" })
            {
                text.SelectedLanguage = text.Languages.Single(item => item.Id == id);
                Pump();
                var heading = ((CpuParticleFlowStage)Buttons()[0].Tag!).Title;
                Require(heading == (id == "en" ? "1. Spawn" : "1. 生成"), "Flow labels must follow the UI language.");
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
            graph.EnterGraph(cpuNode);
            Pump();
            var addRendererBtn = editor.GetVisualDescendants().OfType<Button>()
                .First(b => b.IsEffectivelyVisible && b.Content as string == text.Get("Cpu.Flow.AddRenderer"));
            Invoke(addRendererBtn);
            Pump();
            var rendererMenu = (MenuFlyout)addRendererBtn.Flyout!;
            var animItem = rendererMenu.Items.OfType<MenuItem>()
                .Single(m => m.Tag is GraphNodeDefinition { TypeName: "CpuParticleSpriteAnimationDraw" });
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
                materialPorts.Any(p => p.Name.Contains("#2", StringComparison.Ordinal)),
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
            Require(inline.IsCpuParticleOverview && Buttons().Length == 3,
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
            Require(!inline.IsReadOnly && inline.IsCpuParticleOverview && Buttons().Length == 3,
                "Undo must reconnect the inline Flow to the restored stage identities.");
        }
        finally
        {
            window.Close();
            text.SelectedLanguage = language;
        }

        static void CheckSharedRendererRoleIdentity()
        {
            var source = new GraphWorkspaceViewModel(new UndoRedoManager());
            var system = source.CreateNode(GraphNodeDefinition.Core.Single(node => node.TypeName == "CpuParticle").Kind, 0, 0);
            var original = source.CreateSnapshot().Nodes.Single();
            var child = original.ChildGraph!;
            var first = child.Nodes.Single(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleSpriteDraw");
            var second = first with { Id = Guid.NewGuid(), Name = first.Name, X = first.X + 100 };
            var cpu = original with { ChildGraph = child with { Nodes = [.. child.Nodes, second] } };
            var definition = GraphNodeDefinition.Core.Single(node => node.TypeName == CpuParticleSchema.SharedRendererRolesKind);
            Require(CpuParticleSchema.SharedRendererRolesAvailable ==
                GraphNodeDefinition.AuthoringCore.Contains(definition),
                "The role node must follow the shared renderer availability gate.");
            var outputs = CpuParticleSchema.Effective(GraphNodeDefinition.Find(cpu.Kind)!, cpu.ChildGraph,
                includeRendererReferences: true).OutputPorts!;
            Require(outputs.Any(port => port.Id == CpuParticleSchema.RendererPortId(first.Id) &&
                port.PortType == CpuParticleSchema.RendererReferenceType) &&
                outputs.Any(port => port.Id == CpuParticleSchema.RendererPortId(second.Id) &&
                    port.PortType == CpuParticleSchema.RendererReferenceType),
                "Renderer references must expose distinct UUID-based typed outputs.");
            var role = new GraphNodeSnapshot(Guid.NewGuid(), definition.Kind, definition.Name, 10, 10,
                definition.PortType, definition.PortCategory);
            var graph = new GraphSnapshot([cpu, role],
            [
                new(cpu.Id, role.Id, "ribbon", CpuParticleSchema.RendererPortId(first.Id)),
                new(cpu.Id, role.Id, "sprite", CpuParticleSchema.RendererPortId(second.Id))
            ]);
            Require(CpuParticleSchema.TryResolveSharedRendererRoles(graph, system.Id, out var ribbon, out var sprite, out _) &&
                ribbon == first.Id && sprite == second.Id, "Renderer roles must resolve UUIDs independently of duplicate names.");
            if (CpuParticleSchema.SharedRendererRolesAvailable)
            {
                var history = new UndoRedoManager();
                var workspace = new GraphWorkspaceViewModel(history);
                workspace.InitializeFromSnapshot(graph);
                using (var stream = new MemoryStream())
                {
                    new ProjectFileService().SaveAsync(stream, workspace).GetAwaiter().GetResult();
                    stream.Position = 0;
                    var loaded = ProjectDocumentReader.LoadAsync(stream).GetAwaiter().GetResult();
                    Require(GraphSnapshot.ContentEquals(graph, loaded.Graph), "Renderer role connections must survive project save and load.");
                }
                Require(workspace.EnterGraph(workspace.GetNode(system.Id)), "The CPU system remains navigable.");
                workspace.RenameNode(workspace.GetNode(first.Id), "Renamed");
                Require(CpuParticleSchema.TryResolveSharedRendererRoles(workspace.CreateSnapshot(), system.Id, out ribbon, out sprite, out _) &&
                    ribbon == first.Id && sprite == second.Id, "Renaming must retain renderer roles.");
                Require(history.Undo() && GraphSnapshot.ContentEquals(graph, workspace.CreateSnapshot()),
                    "Undoing a rename must retain both role connections.");
                Require(history.Redo() && CpuParticleSchema.TryResolveSharedRendererRoles(workspace.CreateSnapshot(),
                    system.Id, out ribbon, out sprite, out _) && ribbon == first.Id && sprite == second.Id,
                    "Redoing a rename must retain both role connections.");
            }
            var renamed = graph with { Nodes = [cpu with { ChildGraph = cpu.ChildGraph! with
            {
                Nodes = cpu.ChildGraph!.Nodes.Select(node => node.Id == first.Id ? node with { Name = "Renamed" } : node).ToArray()
            } }, role] };
            Require(CpuParticleSchema.TryResolveSharedRendererRoles(renamed, system.Id, out ribbon, out sprite, out _) &&
                ribbon == first.Id && sprite == second.Id, "Renaming a renderer must not change its role.");
            var duplicate = graph with { Connections = [graph.Connections[0], graph.Connections[1] with
                { SourcePortId = graph.Connections[0].SourcePortId }] };
            Require(!CpuParticleSchema.TryResolveSharedRendererRoles(duplicate, system.Id, out _, out _, out _),
                "One renderer cannot serve both roles.");
            var missing = graph with { Connections = [graph.Connections[0]] };
            Require(!CpuParticleSchema.TryResolveSharedRendererRoles(missing, system.Id, out _, out _, out _),
                "Both roles require explicit connections.");
            var otherSystem = graph with { Connections = [graph.Connections[0], graph.Connections[1] with
                { SourceNodeId = Guid.NewGuid() }] };
            Require(!CpuParticleSchema.TryResolveSharedRendererRoles(otherSystem, system.Id, out _, out _, out _),
                "Both renderer roles must come from the selected root system.");
            var extra = graph with { Connections = [.. graph.Connections,
                new(cpu.Id, Guid.NewGuid(), "value", CpuParticleSchema.RendererPortId(first.Id))] };
            Require(!CpuParticleSchema.TryResolveSharedRendererRoles(extra, system.Id, out _, out _, out _),
                "Extra renderer reference edges must not be discarded by the writer adapter.");
            var cloneDraw = first with { Id = Guid.NewGuid() };
            var clonedChild = child with { Nodes = child.Nodes.Select(node => node.Id == first.Id ? cloneDraw : node).ToArray() };
            Require(SpawnableGroupSchema.RemapPort(original, clonedChild, CpuParticleSchema.RendererPortId(first.Id)) ==
                CpuParticleSchema.RendererPortId(cloneDraw.Id), "Cloning must remap the renderer output identity.");
            var sanitized = CpuParticleSchema.RemoveSharedRendererRoles(graph, system.Id, out ribbon, out sprite);
            Require(sanitized.Nodes.Count == 1 && sanitized.Nodes[0] == cpu && sanitized.Connections.Count == 0,
                "Only the role node and its edges may be removed for the private writer.");
            try { ParticleTopology.RejectUnsupported(graph); }
            catch (InvalidDataException) { return; }
            throw new InvalidOperationException("Normal compilation must reject renderer role connections.");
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
