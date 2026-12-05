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
        CheckSharedRendererRoleIdentity();
        CheckSharedRibbonAuthoring();
        CheckSuspendedTopology();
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
            Require(Buttons().Length == 5 && Buttons().Any(button =>
                button.Tag is CpuParticleFlowStage { IsTopology: true }),
                "CPU Flow must show Emission, Spawn, Update, topology and Draw.");
            var beforeNavigation = graph.CreateSnapshot();
            Invoke(Buttons().Single(button => button.Tag is CpuParticleFlowStage { IsTopology: true }));
            Pump();
            Require(editor.GetVisualDescendants().OfType<TopologyDagWorkspaceView>().Any(v => v.IsEffectivelyVisible) &&
                GraphSnapshot.ContentEquals(beforeNavigation, graph.CreateSnapshot()),
                "The topology card must open the Topology DAG workspace without changing the graph.");
            Invoke(editor.GetVisualDescendants().OfType<Button>().Single(button =>
                button.Tag is GraphBreadcrumb crumb && crumb.Depth == graph.CurrentGraphPath.Count && !crumb.IsSpecialized));
            Pump();
            Require(graph.IsCpuParticleOverview && graph.CurrentGraphPath.SequenceEqual([cpu.Id]),
                "Closing Topology DAG must return directly to the CPU Flow overview.");
            Pump();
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

        static void CheckSharedRibbonAuthoring()
        {
            var history = new UndoRedoManager();
            var graph = new GraphWorkspaceViewModel(history);
            var system = graph.CreateNode(GraphNodeDefinition.Core.Single(node => node.TypeName == "CpuParticle").Kind, 0, 0);
            graph.CreateParticleTopologyDraft(system);
            graph.SetParticleTopologyDraftName(system, "Path");
            var before = graph.CreateSnapshot();
            var draftId = ParticleTopology.Read(system.Parameters)!.TopologyId;
            var originalSprite = before.Nodes.Single(node => node.Id == system.Id).ChildGraph!.Nodes
                .Single(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleSpriteDraw").Id;
            var result = graph.AddSharedCpuRibbon(system.Id);
            var added = graph.CreateSnapshot();
            Require(ParticleTopology.Read(added.Nodes.Single(node => node.Id == system.Id).Parameters) is
                { TopologyName: "Path" } attachedTopology && attachedTopology.TopologyId == draftId,
                "Adding the Ribbon must promote the same topology draft identity and name.");
            Require(result.SpriteRendererId == originalSprite && result.RibbonRendererId != originalSprite &&
                CpuParticleSchema.TryResolveSharedRendererRoles(added, system.Id, out var ribbon, out var sprite, out _) &&
                ribbon == result.RibbonRendererId && sprite == originalSprite,
                "Adding a shared Ribbon must preserve the Sprite and connect distinct stable renderer roles.");
            GraphValidator.ValidateDocument(added);
            try { graph.AddSharedCpuRibbon(system.Id); throw new InvalidOperationException("Duplicate shared Ribbon accepted."); }
            catch (InvalidOperationException ex) when (ex.Message != "Duplicate shared Ribbon accepted.") { }
            Require(GraphSnapshot.ContentEquals(added, graph.CreateSnapshot()),
                "Rejected duplicate creation must not alter the graph.");
            Require(history.Undo() && GraphSnapshot.ContentEquals(before, graph.CreateSnapshot()) &&
                history.Redo() && GraphSnapshot.ContentEquals(added, graph.CreateSnapshot()),
                "Shared renderer creation must be a single undoable document edit.");
            using (var stream = new MemoryStream())
            {
                new ProjectFileService().SaveAsync(stream, graph).GetAwaiter().GetResult();
                stream.Position = 0;
                var loaded = ProjectDocumentReader.LoadAsync(stream).GetAwaiter().GetResult();
                Require(GraphSnapshot.ContentEquals(added, loaded.Graph), "Shared renderer roles must survive project save and load.");
            }
            graph.RemoveSharedCpuRibbon(system.Id);
            var removedDraft = ParticleTopology.Read(graph.GetNode(system.Id).Parameters);
            Require(removedDraft is { Version: ParticleTopology.CurrentVersion } &&
                removedDraft.TopologyId == ParticleTopology.Read(added.Nodes.Single(node => node.Id == system.Id).Parameters)!.TopologyId &&
                history.Undo() && GraphSnapshot.ContentEquals(added, graph.CreateSnapshot()),
                "Removing the shared Ribbon must preserve its topology as a draft and be undoable.");

            var nestedHistory = new UndoRedoManager();
            var nested = new GraphWorkspaceViewModel(nestedHistory) { AutoDestroyWhenIdle = false };
            var outer = nested.CreateNode(GraphNodeKind.SpawnableGroup);
            nested.EnterGraph(outer);
            var inner = nested.CreateNode(GraphNodeKind.SpawnableGroup);
            nested.EnterGraph(inner);
            var nestedSystem = nested.CreateNode(GraphNodeDefinition.Core.Single(node => node.TypeName == "CpuParticle").Kind);
            var nestedBefore = nested.CreateSnapshot();
            var path = new[] { outer.Id, inner.Id };
            var nestedResult = nested.AddSharedCpuRibbon(nestedSystem.Id);
            var nestedAdded = nested.CreateSnapshot();
            var topologyId = ParticleTopology.Read(nested.GetNode(nestedSystem.Id).Parameters)!.TopologyId;
            Require(topologyId != Guid.Empty, "A new CPU topology must have a stable identity.");
            var resolvedNested = CpuParticleSchema.TryResolveChildSharedRendererRoles(nestedAdded, path, nestedSystem.Id,
                out var nestedRibbon, out var nestedSprite, out _);
            Require(!nestedAdded.AutoDestroyWhenIdle && resolvedNested &&
                nestedRibbon == nestedResult.RibbonRendererId && nestedSprite == nestedResult.SpriteRendererId,
                "Nested shared roles must preserve document settings and stable renderer identities.");
            var delivery = CpuParticleSchema.RemoveChildSharedRendererRoles(nestedAdded, path, nestedSystem.Id,
                out var deliveryRibbon, out var deliverySprite);
            Require(deliveryRibbon == nestedRibbon && deliverySprite == nestedSprite &&
                !CpuParticleSchema.ContainsSharedRendererRoles(delivery) &&
                CpuParticleSchema.ContainsSharedRendererRoles(nestedAdded) &&
                !CpuParticleSchema.TryResolveChildSharedRendererRoles(nestedAdded, [inner.Id], nestedSystem.Id,
                    out _, out _, out _),
                "Export projection must remove only the scoped roles without changing the saved document.");
            Require(nestedHistory.Undo() && GraphSnapshot.ContentEquals(nestedBefore, nested.CreateSnapshot()) &&
                nestedHistory.Redo() && GraphSnapshot.ContentEquals(nestedAdded, nested.CreateSnapshot()),
                "Nested shared authoring must be one undoable edit.");
            nested.SetCpuRibbonTrail(nested.GetNode(nestedSystem.Id), CpuRibbonTrailSettings.Default);
            Require(ParticleTopology.Read(nested.GetNode(nestedSystem.Id).Parameters)?.Version == ParticleTopology.TrailVersion &&
                ParticleTopology.Read(nested.GetNode(nestedSystem.Id).Parameters)?.TopologyId == topologyId &&
                nestedHistory.Undo() && GraphSnapshot.ContentEquals(nestedAdded, nested.CreateSnapshot()),
                "Shared Trail must be editable and undoable without changing renderer roles.");
            using (var stream = new MemoryStream())
            {
                new ProjectFileService().SaveAsync(stream, nested).GetAwaiter().GetResult();
                stream.Position = 0;
                var loaded = ProjectDocumentReader.LoadAsync(stream).GetAwaiter().GetResult();
                Require(GraphSnapshot.ContentEquals(nestedAdded, loaded.Graph),
                    "Nested shared roles must survive project save and load.");
            }
            nested.RemoveSharedCpuRibbon(nestedSystem.Id);
            Require(ParticleTopology.Read(nested.GetNode(nestedSystem.Id).Parameters) is
                    { Version: ParticleTopology.CurrentVersion, TopologyId: var retainedId } && retainedId != Guid.Empty &&
                nestedHistory.Undo() && GraphSnapshot.ContentEquals(nestedAdded, nested.CreateSnapshot()),
                "Removing nested shared Ribbon must retain its topology draft and be undoable.");

            var ribbonHistory = new UndoRedoManager();
            var ribbonGraph = new GraphWorkspaceViewModel(ribbonHistory);
            var existingSystem = ribbonGraph.CreateNode(GraphNodeDefinition.Core.Single(node => node.TypeName == "CpuParticle").Kind);
            var originalRibbon = ribbonGraph.CreateSnapshot().Nodes.Single().ChildGraph!.Nodes
                .Single(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleSpriteDraw").Id;
            var inline = ribbonGraph.OpenInlineGraph(existingSystem);
            inline.RenameNode(inline.GetNode(originalRibbon), "Custom Ribbon");
            ribbonGraph.SetCpuRibbonDiagnostic(ribbonGraph.GetNode(existingSystem.Id), true);
            var unnamed = ribbonGraph.CreateSnapshot();
            ribbonGraph.SetCpuRibbonTopologyName(ribbonGraph.GetNode(existingSystem.Id), "River");
            var named = ribbonGraph.CreateSnapshot();
            Require(ribbonHistory.Undo() && GraphSnapshot.ContentEquals(unnamed, ribbonGraph.CreateSnapshot()) &&
                ribbonHistory.Redo() && GraphSnapshot.ContentEquals(named, ribbonGraph.CreateSnapshot()),
                "Topology name changes must be one undoable edit.");
            ribbonGraph.SetCpuRibbonMode(ribbonGraph.GetNode(existingSystem.Id), ParticleRibbonMode.Cross);
            var oldTopology = ParticleTopology.Read(ribbonGraph.GetNode(existingSystem.Id).Parameters)!.TopologyId;
            var converted = ribbonGraph.AddSharedCpuRibbon(existingSystem.Id);
            var convertedChild = ribbonGraph.CreateSnapshot().Nodes.Single(node => node.Id == existingSystem.Id).ChildGraph!;
            Require(converted.RibbonRendererId == originalRibbon && converted.SpriteRendererId != originalRibbon &&
                convertedChild.Nodes.Single(node => node.Id == originalRibbon).Name == "Custom Ribbon" &&
                ParticleTopology.Read(ribbonGraph.GetNode(existingSystem.Id).Parameters) is
                    { Ribbon: ParticleRibbonMode.Cross, TopologyName: "River", TopologyId: var preservedId } && preservedId == oldTopology,
                "Adding a Sprite must preserve the Ribbon UUID, name, topology name and Cross mode.");

            var copies = new GraphWorkspaceViewModel(new UndoRedoManager());
            var first = copies.CreateNode(GraphNodeDefinition.Core.Single(node => node.TypeName == "CpuParticle").Kind);
            copies.SetCpuRibbonDiagnostic(first, true);
            copies.SetCpuRibbonTopologyName(first, "Water");
            var source = copies.CreateSnapshot();
            var sourceId = ParticleTopology.Read(first.Parameters)!.TopologyId;
            copies.PasteSnapshot(source, 400, 0);
            var copy = copies.CreateSnapshot().Nodes.Single(node => node.Id != first.Id);
            Require(ParticleTopology.Read(copy.Parameters)! is { TopologyName: "Water", TopologyId: var copiedId } &&
                copiedId != Guid.Empty && copiedId != sourceId,
                "A copied CPU topology must have a distinct persistent UUID.");

            var multi = new GraphWorkspaceViewModel(new UndoRedoManager());
            var a = multi.CreateNode(GraphNodeDefinition.Core.Single(node => node.TypeName == "CpuParticle").Kind);
            var b = multi.CreateNode(GraphNodeDefinition.Core.Single(node => node.TypeName == "CpuParticle").Kind);
            var roleA = multi.AddSharedCpuRibbon(a.Id);
            var roleB = multi.AddSharedCpuRibbon(b.Id);
            var multiSnapshot = multi.CreateSnapshot();
            Require(CpuParticleSchema.TryResolveSharedRendererRoles(multiSnapshot, a.Id, out var ribbonA, out _, out _) &&
                CpuParticleSchema.TryResolveSharedRendererRoles(multiSnapshot, b.Id, out var ribbonB, out _, out _) &&
                ribbonA == roleA.RibbonRendererId && ribbonB == roleB.RibbonRendererId,
                "Each CPU system resolves its own roles when multiple systems share a scope.");
            var withoutA = CpuParticleSchema.RemoveSharedRendererRoles(multiSnapshot, a.Id, out _, out _);
            Require(CpuParticleSchema.TryResolveSharedRendererRoles(withoutA, b.Id, out _, out _, out _) &&
                CpuParticleSchema.ContainsSharedRendererRoles(withoutA),
                "Projecting one role must retain the other system's roles.");
            var selection = CpuRibbonAuthoring.Collect(multiSnapshot);
            Require(selection.Entries.Count == 2 && !CpuParticleSchema.ContainsSharedRendererRoles(selection.Projected) &&
                selection.Entries.Single(entry => entry.SystemId == a.Id).RibbonRendererId == roleA.RibbonRendererId &&
                selection.Entries.Single(entry => entry.SystemId == b.Id).SpriteRendererId == roleB.SpriteRendererId &&
                CpuParticleSchema.ContainsSharedRendererRoles(multiSnapshot),
                "Multi-system collection strips each role only from the export projection.");
        }

        static void CheckSuspendedTopology()
        {
            for (var scenario = 0; scenario < 3; scenario++)
            {
                var history = new UndoRedoManager();
                var graph = new GraphWorkspaceViewModel(history);
                if (scenario == 2)
                {
                    var spawnable = graph.CreateNode(GraphNodeKind.SpawnableGroup);
                    graph.EnterGraph(spawnable);
                }
                var node = graph.CreateNode(GraphNodeDefinition.Core.Single(d => d.TypeName == "CpuParticle").Kind);
                var id = node.Id;
                graph.AddSharedCpuRibbon(id);
                node = graph.GetNode(id);
                graph.SetCpuRibbonTopologyName(node, "Stream");
                graph.SetCpuRibbonMode(node, ParticleRibbonMode.Cross);
                graph.SetCpuRibbonWidthProfile(node, 2.5, null);
                if (scenario >= 1)
                    graph.SetCpuRibbonWidthWave(node, new(0.25, 1.5, -2, 0.3));
                if (scenario == 2)
                    graph.SetCpuRibbonTrail(node, new(16, 5, 0.2));
                var original = ParticleTopology.Read(node.Parameters)!;
                var before = graph.CreateSnapshot();
                var provider = new ActiveGraphProvider(graph);
                Wait(LiberaFxMcpTools.RemoveSharedCpuRibbon(provider, id.ToString("D")));
                var removed = graph.CreateSnapshot();
                var draft = ParticleTopology.Read(graph.GetNode(id).Parameters)!;
                Require(draft.TopologyId == original.TopologyId && draft.SuspendedRibbon is not null &&
                    draft.Version == ParticleTopology.CurrentVersion &&
                    JsonElement.DeepEquals(ParticleTopology.Encode(draft.SuspendedRibbon),
                        ParticleTopology.Encode(original with { TopologyId = Guid.Empty, TopologyName = null })),
                    "Removing the Ribbon must retain its complete topology as an unexportable draft.");
                try { CpuRibbonAuthoring.Collect(removed); throw new Exception("Draft exported."); }
                catch (InvalidDataException ex) { Require(ex.Message.Contains("topology draft"), "Draft export reports the missing renderer."); }
                Require(history.Undo() && GraphSnapshot.ContentEquals(before, graph.CreateSnapshot()) &&
                    history.Redo() && GraphSnapshot.ContentEquals(removed, graph.CreateSnapshot()),
                    "Removing a profiled Ribbon is one undoable edit.");
                using (var stream = new MemoryStream())
                {
                    new ProjectFileService().SaveAsync(stream, graph).GetAwaiter().GetResult();
                    var document = JsonNode.Parse(stream.ToArray())!;
                    Require(document["FormatVersion"]!.GetValue<int>() == 28, "Emission with suspended topology requires project format 28.");
                    stream.Position = 0;
                    Require(GraphSnapshot.ContentEquals(removed, ProjectDocumentReader.LoadAsync(stream).GetAwaiter().GetResult().Graph),
                        "A saved draft retains its full settings.");
                    document["FormatVersion"] = 26;
                    using var downgraded = new MemoryStream(System.Text.Encoding.UTF8.GetBytes(document.ToJsonString()));
                    try { ProjectDocumentReader.LoadAsync(downgraded).GetAwaiter().GetResult(); throw new Exception("Old project accepted suspended topology."); }
                    catch (InvalidDataException) { }
                }
                try { GroupAssetLibrary.SerializeAsset(new(17, Guid.NewGuid(), "suspended", 1, false, removed)); throw new Exception("Old group accepted suspended topology."); }
                catch (InvalidDataException) { }
                _ = GroupAssetLibrary.SerializeAsset(new(18, Guid.NewGuid(), "suspended", 1, false, removed));
                var current = graph.GetNode(id);
                try
                {
                    graph.SetParticleTopology(current, ParticleTopology.Encode(draft with { SuspendedRibbon = null }));
                    throw new Exception("Preserved settings were silently discarded.");
                }
                catch (InvalidOperationException) { }
                graph.SetParticleTopologyDraftName(current, "Renamed");
                original = original with { TopologyName = "Renamed" };
                var scopedDraft = graph.CreateCurrentSnapshot();
                graph.PasteSnapshot(scopedDraft, 400, 0);
                var copy = graph.Nodes.Single(n => n.Id != id && CpuParticleSchema.IsContainer(n.Definition.Kind));
                var copiedDraft = ParticleTopology.Read(copy.Parameters)!;
                Require(copiedDraft.TopologyId != draft.TopologyId && copiedDraft.TopologyId != Guid.Empty &&
                    copiedDraft.SuspendedRibbon is not null &&
                    JsonElement.DeepEquals(ParticleTopology.Encode(copiedDraft.SuspendedRibbon),
                        ParticleTopology.Encode(draft.SuspendedRibbon)),
                    "Pasting a retained draft remaps its topology identity without changing settings.");
                Wait(LiberaFxMcpTools.AddSharedCpuRibbon(provider, copy.Id.ToString("D")));
                var copied = ParticleTopology.Read(graph.GetNode(copy.Id).Parameters)!;
                Require(JsonElement.DeepEquals(
                    ParticleTopology.Encode(copied with { RibbonRendererId = original.RibbonRendererId, SpriteRendererId = original.SpriteRendererId }),
                    ParticleTopology.Encode(original with { TopologyId = copiedDraft.TopologyId })),
                    "MCP re-adding the Ribbon restores the copied topology.");
                var namedDraft = graph.CreateSnapshot();
                Wait(LiberaFxMcpTools.AddSharedCpuRibbon(provider, id.ToString("D")));
                var restored = graph.CreateSnapshot();
                var restoredTopo = ParticleTopology.Read(graph.GetNode(id).Parameters)!;
                Require(JsonElement.DeepEquals(
                    ParticleTopology.Encode(restoredTopo with { RibbonRendererId = original.RibbonRendererId, SpriteRendererId = original.SpriteRendererId }),
                    ParticleTopology.Encode(original)) &&
                    history.Undo() && GraphSnapshot.ContentEquals(namedDraft, graph.CreateSnapshot()) &&
                    history.Redo() && GraphSnapshot.ContentEquals(restored, graph.CreateSnapshot()),
                    "Re-adding restores the original profile, wave and Trail in one undoable edit.");
                using (var stream = new MemoryStream())
                {
                    new ProjectFileService().SaveAsync(stream, graph).GetAwaiter().GetResult();
                    var document = JsonNode.Parse(stream.ToArray())!;
                    Require(document["FormatVersion"]!.GetValue<int>() == 28,
                        "Emission graphs retain project format 28 after re-adding the Ribbon.");
                    document["FormatVersion"] = 26;
                    using var downgraded = new MemoryStream(System.Text.Encoding.UTF8.GetBytes(document.ToJsonString()));
                    try { ProjectDocumentReader.LoadAsync(downgraded).GetAwaiter().GetResult(); throw new Exception("Old project accepted suspended history."); }
                    catch (InvalidDataException) { }
                }
            }

            static string Wait(Task<string> task)
            {
                while (!task.IsCompleted) Dispatcher.UIThread.RunJobs();
                return task.GetAwaiter().GetResult();
            }
        }

        static void CheckSharedRendererRoleIdentity()
        {
            var source = new GraphWorkspaceViewModel(new UndoRedoManager());
            var system = source.CreateNode(GraphNodeDefinition.Core.Single(node => node.TypeName == "CpuParticle").Kind, 0, 0);
            var original = source.CreateSnapshot().Nodes.Single();
            var child = original.ChildGraph!;
            var first = child.Nodes.Single(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleSpriteDraw");
            var second = first with { Id = Guid.NewGuid(), Name = first.Name, X = first.X + 100, ChildGraph = RenderGraphSchema.CreateDefault(first.Kind) };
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
            if (!CpuParticleSchema.SharedRendererRolesAvailable)
                Require(source.GetNode(system.Id).OutputPorts.All(port =>
                    !port.Id.StartsWith(CpuParticleSchema.RendererReferencePrefix, StringComparison.Ordinal)),
                    "Unconnected experimental outputs must remain hidden while authoring is unavailable.");
            var role = new GraphNodeSnapshot(Guid.NewGuid(), definition.Kind, definition.Name, 10, 10,
                definition.PortType, definition.PortCategory);
            var graph = new GraphSnapshot([cpu, role],
            [
                new(cpu.Id, role.Id, "ribbon", CpuParticleSchema.RendererPortId(first.Id)),
                new(cpu.Id, role.Id, "sprite", CpuParticleSchema.RendererPortId(second.Id))
            ]);
            if (CpuParticleSchema.SharedRendererRolesAvailable)
            {
                var authoring = new GraphWorkspaceViewModel(new UndoRedoManager());
                authoring.InitializeFromSnapshot(new GraphSnapshot([cpu, role], []));
                var cpuNode = authoring.GetNode(cpu.Id);
                var roleNode = authoring.GetNode(role.Id);
                Require(authoring.TryConnectNodes(cpuNode, roleNode, out _, targetPortId: "ribbon",
                    sourcePortId: CpuParticleSchema.RendererPortId(first.Id)) &&
                    authoring.TryConnectNodes(cpuNode, roleNode, out _, targetPortId: "sprite",
                    sourcePortId: CpuParticleSchema.RendererPortId(second.Id)) &&
                    CpuParticleSchema.TryResolveSharedRendererRoles(authoring.CreateSnapshot(), system.Id,
                        out var authoredRibbon, out var authoredSprite, out _) &&
                    authoredRibbon == first.Id && authoredSprite == second.Id,
                    "The open experiment must permit explicit typed connections and resolve their renderer IDs.");
            }
            Require(CpuParticleSchema.TryResolveSharedRendererRoles(graph, system.Id, out var ribbon, out var sprite, out _) &&
                ribbon == first.Id && sprite == second.Id, "Renderer roles must resolve UUIDs independently of duplicate names.");
            {
                var history = new UndoRedoManager();
                var workspace = new GraphWorkspaceViewModel(history);
                workspace.InitializeFromSnapshot(graph);
                Require(workspace.GetNode(system.Id).OutputPorts.Count(port =>
                    port.Id.StartsWith(CpuParticleSchema.RendererReferencePrefix, StringComparison.Ordinal)) == 2,
                    "Existing renderer role connections must remain visible even when authoring is unavailable.");
                if (!CpuParticleSchema.SharedRendererRolesAvailable)
                    Require(!workspace.CanConnectNodes(workspace.GetNode(system.Id), workspace.GetNode(role.Id),
                        out _, targetPortId: "ribbon", sourcePortId: CpuParticleSchema.RendererPortId(first.Id),
                        replaceExisting: true), "The closed profile must reject new role connections.");
                using (var stream = new MemoryStream())
                {
                    new ProjectFileService().SaveAsync(stream, workspace).GetAwaiter().GetResult();
                    stream.Position = 0;
                    var loaded = ProjectDocumentReader.LoadAsync(stream).GetAwaiter().GetResult();
                    Require(GraphSnapshot.ContentEquals(graph, loaded.Graph), "Renderer role connections must survive project save and load.");
                }
                if (!CpuParticleSchema.SharedRendererRolesAvailable)
                {
                    var rootNode = workspace.GetNode(system.Id);
                    var notified = false;
                    rootNode.PropertyChanged += (_, args) =>
                        notified |= args.PropertyName == nameof(GraphNodeViewModel.VisibleOutputPorts);
                    workspace.DisconnectConnection(workspace.Connections.Single(edge =>
                        edge.SourcePortId == CpuParticleSchema.RendererPortId(first.Id)));
                    Require(notified && rootNode.OutputPorts.All(port => port.Id != CpuParticleSchema.RendererPortId(first.Id)),
                        "Disconnecting a gated renderer output must hide and refresh that pin.");
                    Require(history.Undo() && GraphSnapshot.ContentEquals(graph, workspace.CreateSnapshot()),
                        "Undo must restore the gated renderer connection.");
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
                workspace.NavigateToGraph(0);
                var renamedOutput = workspace.GetNode(system.Id).OutputPorts.Single(port =>
                    port.Id == CpuParticleSchema.RendererPortId(first.Id));
                Require(renamedOutput.Name.Contains("Renamed", StringComparison.Ordinal) &&
                    renamedOutput.Name.Contains("#1", StringComparison.Ordinal),
                    "The parent renderer pin must display the new name without changing its UUID.");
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
            var cloneDraw = first with { Id = Guid.NewGuid(), ChildGraph = RenderGraphSchema.CreateDefault(first.Kind) };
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
