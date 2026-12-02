using System.Globalization;
using System.Buffers.Binary;
using System.Text.Json;
using System.Text.Json.Nodes;
using System.Text.Json.Serialization;
using Avalonia.Controls;
using Avalonia.Automation;
using Avalonia.Interactivity;
using Avalonia.LogicalTree;
using Avalonia.Threading;
using Avalonia.VisualTree;
using CommunityToolkit.Mvvm.Input;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Compilation;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.Mcp;
using LiberaFx.Services.Project;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;
using LiberaFx.ViewModels.Main;
using LiberaFx.ViewModels.Panels;
using LiberaFx.Views.Gpu;
using LiberaFx.Views.Graph;
using LiberaFx.Views.Panels;
using ModelContextProtocol;

namespace LiberaFx.Tests;

internal static class ParticleTopologyAuthoringTests
{
    public static void Run()
    {
        VerifyCpuSequentialDiagnostic();
        VerifyCpuTrail();
        VerifyDiagnosticShortcut();
        VerifyPrivateSpriteTopologyPackage();
        using (var capability = JsonDocument.Parse(LiberaFxMcpTools.ParticleCapabilities()))
        {
            var state = capability.RootElement.GetProperty("trailChain");
            var warning = capability.RootElement.GetProperty("experimentalDraft").GetProperty("warning").GetString()!;
            Require(!state.GetProperty("authoring").GetBoolean() &&
                !state.GetProperty("compilation").GetBoolean() && !state.GetProperty("playback").GetBoolean() &&
                warning.Contains("Unreal") && warning.Contains("Unity") && warning.Contains("Godot"),
                "Experimental UE work must not advertise supported authoring or playback on any engine.");
        }

        static void VerifyCpuTrail()
        {
            var history = new UndoRedoManager();
            var graph = new GraphWorkspaceViewModel(history);
            var cpu = graph.CreateNode(GraphNodeDefinition.Core.Single(d => d.TypeName == "CpuParticle").Kind);
            graph.SetCpuRibbonDiagnostic(cpu, true);
            var chain = graph.CreateSnapshot();
            var provider = new ActiveGraphProvider(graph);
            Wait(LiberaFxMcpTools.SetCpuRibbonTrail(provider, cpu.Id.ToString("D"), true, 12, 4, 0.25));
            var trail = graph.CreateSnapshot();
            Require(ParticleTopology.Read(cpu.Parameters) is { Version: ParticleTopology.TrailVersion, WidthCurve: null,
                TrailSettings: { MaxParticles: 12, MaxPoints: 4, MinDistance: 0.25 } },
                "Trail has explicit limits and no implicit width curve.");
            Require(history.Undo() && GraphSnapshot.ContentEquals(chain, graph.CreateSnapshot()), "Trail is one undo step.");
            Require(history.Redo() && GraphSnapshot.ContentEquals(trail, graph.CreateSnapshot()), "Redo restores Trail.");
            graph.SetCpuRibbonMode(cpu, ParticleRibbonMode.Cross);
            graph.SetCpuRibbonWidthProfile(cpu, 2, null);
            graph.SetCpuRibbonWidthWave(cpu, new(0.5, 1, 1, 0));
            Require(ParticleTopology.Read(cpu.Parameters) is { Version: ParticleTopology.TrailVersion,
                Ribbon: ParticleRibbonMode.Cross, TrailSettings.MaxParticles: 12, WidthWave: not null },
                "Mode, curve and wave edits preserve Trail limits.");
            graph.RemoveCpuRibbonWidthProfile(cpu);
            Require(ParticleTopology.Read(cpu.Parameters) is { Version: ParticleTopology.TrailVersion, WidthCurve: null, WidthWave: null },
                "Removing profile preserves Trail and removes subdivision.");
            var beforeInvalid = graph.CreateSnapshot();
            try { Wait(LiberaFxMcpTools.SetCpuRibbonTrail(provider, cpu.Id.ToString("D"), true, 65, 4, 0.25)); throw new Exception("Invalid Trail accepted."); }
            catch (McpException) { }
            Require(GraphSnapshot.ContentEquals(beforeInvalid, graph.CreateSnapshot()), "Invalid Trail edit is atomic.");
            using var stream = new MemoryStream();
            new ProjectFileService().SaveAsync(stream, graph).GetAwaiter().GetResult();
            stream.Position = 0;
            var saved = JsonNode.Parse(stream)!;
            Require(saved["FormatVersion"]!.GetValue<int>() == 26, "Identified Trail requires project format 26.");
            saved["FormatVersion"] = 25;
            using var downgraded = new MemoryStream(System.Text.Encoding.UTF8.GetBytes(saved.ToJsonString()));
            try { ProjectDocumentReader.LoadAsync(downgraded).GetAwaiter().GetResult(); throw new Exception("Old project accepted Trail."); }
            catch (InvalidDataException) { }
            try { GroupAssetLibrary.SerializeAsset(new(12, Guid.NewGuid(), "Trail", 1, false, beforeInvalid)); throw new Exception("Old group accepted Trail."); }
            catch (InvalidDataException) { }
            _ = GroupAssetLibrary.SerializeAsset(new(17, Guid.NewGuid(), "Trail", 1, false, beforeInvalid));
            graph.SetCpuRibbonTrail(cpu, null);
            Require(ParticleTopology.Read(cpu.Parameters) is { Topology: ParticleTopologyMode.SequentialDiagnostic },
                "Explicit Chain selection leaves per-particle Trail.");
        }
        var history = new UndoRedoManager();
        var graph = new GraphWorkspaceViewModel(history);
        var cpu = graph.CreateNode(GraphNodeDefinition.Core.Single(d => d.TypeName == "CpuParticle").Kind);
        graph.RenameNode(cpu, "Sample particle");
        var gpu = GpuParticleEditorService.Create(graph);
        using (var vm = new GpuWorkspaceViewModel(graph, gpu.Id))
            Require(vm.TopologyStatus == GpuTopologyStatus.Ready && vm.TopologyErrorMessage is null,
                "A GPU particle without a draft has no topology export block.");
        var provider = new ActiveGraphProvider(graph);
        var id = cpu.Id.ToString("D");
        var before = graph.CreateSnapshot();
        Require(!MainViewModel.TryGetTopologyExportWarning(before, out _, out _),
            "A graph without drafts has no topology export warning.");
        var draft = JsonSerializer.SerializeToElement(new { version = 1, topology = "Trail", ribbon = "Cross", width = 2.5 });
        VerifyTypedSettings(draft);
        VerifyWidthProfile();
        Wait(LiberaFxMcpTools.SetParticleTopology(provider, id, draft));
        var edited = graph.CreateSnapshot();
        Require(MainViewModel.TryGetTopologyExportWarning(edited, out var rootWarning, out var rootArgs) &&
            rootWarning == "Particle.TopologyExportRoot" && rootArgs.Length == 1 &&
            rootArgs[0]?.ToString() == "Sample particle",
            "The export warning identifies the root particle by its visible name.");
        var cpuDefinition = GraphNodeDefinition.Find(edited.Nodes.Single(node => node.Id == cpu.Id).Kind)!;
        var defaultNamed = edited with
        {
            Nodes = edited.Nodes.Select(node => node.Id == cpu.Id ? node with { Name = cpuDefinition.Name } : node).ToArray()
        };
        Require(MainViewModel.TryGetTopologyExportWarning(defaultNamed, out _, out var defaultArgs),
            "A default-named particle still produces an export warning.");
        var localization = LocalizationService.Shared;
        var originalNodeLanguage = localization.SelectedNodeLanguage;
        try
        {
            foreach (var language in new[] { "en", "ja" })
            {
                localization.SelectedNodeLanguage = localization.Languages.Single(item => item.Id == language);
                Require(defaultArgs[0]?.ToString() ==
                    localization.GetNodeLabel(cpuDefinition.DisplayNameKey, cpuDefinition.Name),
                    "The export warning follows the node display language without changing graph data.");
            }
        }
        finally { localization.SelectedNodeLanguage = originalNodeLanguage; }
        Require(ParticleTopology.Read(graph.GetNode(cpu.Id).Parameters) is
                { Topology: ParticleTopologyMode.Trail, Ribbon: ParticleRibbonMode.Cross, Width: 2.5 },
            "MCP must create a real topology draft on the particle container.");
        using (var read = JsonDocument.Parse(Wait(LiberaFxMcpTools.ReadParticleTopology(provider, id))))
            Require(read.RootElement.GetProperty("draft").GetProperty("ribbon").GetString() == "Cross" &&
                read.RootElement.GetProperty("draft").GetProperty("topology").GetString() == "Trail",
                "MCP reads the persisted draft.");
        Require(history.Undo() && GraphSnapshot.ContentEquals(before, graph.CreateSnapshot()),
            "One undo removes the complete topology edit.");
        Require(history.Redo() && GraphSnapshot.ContentEquals(edited, graph.CreateSnapshot()),
            "Redo restores the topology edit.");
        Wait(LiberaFxMcpTools.SetParticleTopology(provider, id,
            JsonSerializer.SerializeToElement(new { version = 1, topology = "Trail", ribbon = "Cross", width = 0 }));
        Require(ParticleTopology.Read(graph.GetNode(cpu.Id).Parameters) is { Width: 0 },
            "A zero-width ribbon remains a valid editable draft.");
        Require(history.Undo() && GraphSnapshot.ContentEquals(edited, graph.CreateSnapshot()),
            "Undo restores the width before the zero-width edit.");

        using (var stream = new MemoryStream())
        {
            new ProjectFileService().SaveAsync(stream, graph).GetAwaiter().GetResult();
            stream.Position = 0;
            using (var json = JsonDocument.Parse(stream))
                Require(json.RootElement.GetProperty("FormatVersion").GetInt32() == 15,
                    "A project containing a topology draft requires the new format.");
            stream.Position = 0;
            var downgraded = JsonNode.Parse(stream)!;
            downgraded["FormatVersion"] = 14;
            using (var oldVersion = new MemoryStream(System.Text.Encoding.UTF8.GetBytes(downgraded.ToJsonString())))
            {
                try { ProjectDocumentReader.LoadAsync(oldVersion).GetAwaiter().GetResult(); throw new Exception("Downgraded topology project loaded."); }
                catch (InvalidDataException) { }
            }
            stream.Position = 0;
            var document = ProjectDocumentReader.LoadAsync(stream).GetAwaiter().GetResult();
            Require(GraphSnapshot.ContentEquals(edited, document.Graph), "Topology survives project save/load.");
            GraphValidator.ValidateDocument(document.Graph);
        }
        var group = new GroupAsset(6, Guid.NewGuid(), "Topology draft", 1, false, edited);
        var groupBytes = GroupAssetLibrary.SerializeAsset(group);
        Require(groupBytes.Length > 0, "Topology group draft uses format 6.");
        try { GroupAssetLibrary.SerializeAsset(group with { FormatVersion = 5 }); throw new Exception("Downgraded topology group saved."); }
        catch (InvalidDataException) { }
        VerifyGroupLoad(group, groupBytes);
        foreach (var invalid in new[]
        {
            """{"version":1,"topology":"Trail","ribbon":"Cross","width":-0.01}""",
            """{"version":1,"topology":"Chain","ribbon":"Cross","width":10001}""",
            """{"version":2,"topology":"Chain","ribbon":"Single","width":1}""",
            """{"version":1,"topology":"trail","ribbon":"Single","width":1}""",
            """{"version":1,"topology":0,"ribbon":"Single","width":1}""",
            """{"version":1,"topology":"Trail","ribbon":0,"width":1}""",
            """{"version":1,"topology":"Chain","ribbon":"Other","width":1}""",
            """{"version":1,"topology":"Chain","ribbon":"Single","width":1,"extra":1}""",
            """{"version":1,"topology":"Trail","topology":"Chain","ribbon":"Single","width":1}"""
        })
        {
            using var json = JsonDocument.Parse(invalid);
            try
            {
                Wait(LiberaFxMcpTools.SetParticleTopology(provider, id, json.RootElement));
                throw new Exception("Invalid topology was accepted.");
            }
            catch (McpException) { }
            Require(GraphSnapshot.ContentEquals(edited, graph.CreateSnapshot()), "Invalid edits must be atomic.");
        }
        Reject(() => SpawnableGroupPackage.Compile(edited));
        Reject(() => VfxProgram.Compile(edited));
        Reject(() => CpuParticleCompilation.Lower(edited, null, null));
        Reject(() => CpuParticleCompilation.Draws(edited, null));
        Reject(() => CpuParticleCompilation.Draws(edited, null, new VfxCompileOptions
        {
            HiddenPreviewNodeIds = new HashSet<Guid> { cpu.Id }
        }));
        Reject(() => CpuParticleCompilation.AddDraws("{\"type\":\"render_config\",\"nodes\":[]}"u8.ToArray(), edited, null));
        var badNode = edited.Nodes.Single(n => n.Id == cpu.Id);
        var invalidGraph = edited with
        {
            Nodes = edited.Nodes.Select(n => n.Id == cpu.Id ? badNode with
            {
                Parameters = [.. badNode.Parameters!.Where(p => p.Id != ParticleTopology.ParameterId),
                    new(ParticleTopology.ParameterId, "string", JsonSerializer.SerializeToElement("bad"))]
            } : n).ToArray()
        };
        try { GraphValidator.ValidateDocument(invalidGraph); throw new Exception("Invalid topology type loaded."); }
        catch (InvalidDataException) { }
        invalidGraph = edited with
        {
            Nodes = edited.Nodes.Select(n => n.Id == cpu.Id ? badNode with
            {
                Parameters = [.. badNode.Parameters!.Where(p => p.Id != ParticleTopology.ParameterId),
                    new(ParticleTopology.ParameterId, ParticleTopology.ParameterType,
                        JsonSerializer.SerializeToElement(new { version = 1, topology = "Trail", ribbon = "Cross", width = -1 }))]
            } : n).ToArray()
        };
        try { GraphValidator.ValidateDocument(invalidGraph); throw new Exception("Invalid topology width loaded."); }
        catch (InvalidDataException) { }

        graph.SetParticleTopology(graph.GetNode(cpu.Id), ParticleTopology.Encode(null));
        using (var historyOnly = new MemoryStream())
        {
            new ProjectFileService().SaveAsync(historyOnly, graph).GetAwaiter().GetResult();
            historyOnly.Position = 0;
            using (var json = JsonDocument.Parse(historyOnly))
                Require(json.RootElement.GetProperty("FormatVersion").GetInt32() == 15,
                    "A draft retained only in undo history still requires the new project format.");
            historyOnly.Position = 0;
            var restored = ProjectDocumentReader.LoadAsync(historyOnly).GetAwaiter().GetResult();
            Require(!ParticleTopology.ContainsDraft(restored.Graph) &&
                restored.History!.Entries.Any(entry => ParticleTopology.ContainsDraft(entry.State)),
                "Loading preserves a draft present only in history.");
            historyOnly.Position = 0;
            var old = JsonNode.Parse(historyOnly)!;
            old["FormatVersion"] = 14;
            using var oldStream = new MemoryStream(System.Text.Encoding.UTF8.GetBytes(old.ToJsonString()));
            try { ProjectDocumentReader.LoadAsync(oldStream).GetAwaiter().GetResult(); throw new Exception("Downgraded history-only draft loaded."); }
            catch (InvalidDataException ex) { Require(ex.Message.Contains("format 15"), "History-only draft rejects the old project format."); }
        }
        var gpuId = gpu.Id.ToString("D");
        Wait(LiberaFxMcpTools.SetParticleTopology(provider, gpuId,
            JsonSerializer.SerializeToElement(new { version = 1, topology = "Chain", ribbon = "Single", width = 1.0 })));
        var gpuEdited = graph.CreateSnapshot();
        using (var stream = new MemoryStream())
        {
            new ProjectFileService().SaveAsync(stream, graph).GetAwaiter().GetResult();
            stream.Position = 0;
            var loaded = ProjectDocumentReader.LoadAsync(stream).GetAwaiter().GetResult();
            Require(ParticleTopology.Read(loaded.Graph.Nodes.Single(node => node.Id == gpu.Id).Parameters) is
                { Topology: ParticleTopologyMode.Chain, Ribbon: ParticleRibbonMode.Single, Width: 1 },
                "GPU typed topology settings survive project persistence.");
        }
        Require(history.Undo() && ParticleTopology.Read(graph.GetNode(gpu.Id).Parameters) is null &&
            history.Redo() && GraphSnapshot.ContentEquals(gpuEdited, graph.CreateSnapshot()),
            "GPU typed topology settings remain one undoable edit.");
        Reject(() => SpawnableGroupPackage.Compile(graph.CreateSnapshot()));
        Reject(() => GpuProgramDeliveryService.Create(graph.CreateSnapshot(), 1));
        Require(GpuProgramDeliveryService.Validate(graph.CreateSnapshot()).Any(item =>
                item.NodeId == gpu.Id && item.Diagnostic.Code == "ParticleTopologyUnsupported"),
            "GPU preflight reports unsupported topology rather than validating only the billboard program.");
        Reject(() => CpuParticleCompilation.AddDraws("{\"type\":\"render_config\",\"nodes\":[]}"u8.ToArray(),
            graph.CreateSnapshot(), null));
        VerifyPackageTopologyBoundary(before.Nodes.Single(node => node.Id == gpu.Id),
            graph.CreateSnapshot().Nodes.Single(node => node.Id == gpu.Id));
        using (var vm = new GpuWorkspaceViewModel(graph, gpu.Id))
        {
            Require(vm.TopologyStatus == GpuTopologyStatus.DraftUnsupported && !vm.TryCompile(out _),
                "GPU workspace must diagnose rather than compile a topology draft as billboards.");
            Require(!GpuFlowVisualization.Create(vm.State, allowSourceCompilation: false).SourceCompiled,
                "GPU flow must not claim source compilation when a topology draft is present.");
        }
        try { Wait(GpuParticleMcpTools.Compile(provider, gpuId)); throw new Exception("GPU MCP compiled the draft."); }
        catch (McpException ex) { Require(ex.Message.Contains("Trail/Chain"), "GPU MCP provides an actionable failure."); }
        try { Wait(GpuParticleMcpTools.Export(provider, gpuId)); throw new Exception("GPU MCP exported an incomplete draft."); }
        catch (McpException ex) { Require(ex.Message.Contains("Trail/Chain"), "GPU export provides an actionable failure."); }

        VerifyGpuExportNotice(graph, gpu.Id);
        VerifyGpuDraftRemoval(graph, gpu.Id);
        VerifyEditor(graph, gpu.Id);
        Wait(LiberaFxMcpTools.SetParticleTopology(provider, gpuId, ParticleTopology.Encode(null)));
        Require(ParticleTopology.Read(graph.GetNode(gpu.Id).Parameters) is null,
            "The experimental draft can be removed through MCP.");
        Require(!GpuProgramDeliveryService.Validate(graph.CreateSnapshot()).Any(item =>
                item.Diagnostic.Code == "ParticleTopologyUnsupported"),
            "Removing the draft removes its GPU preflight diagnostic.");

        var nested = new GraphWorkspaceViewModel(new UndoRedoManager());
        var container = nested.CreateNode(GraphNodeKind.GraphGroup);
        nested.RenameNode(container, "Sample group");
        Require(nested.EnterGraph(container), "Graph group must be navigable.");
        var nestedCpu = nested.CreateNode(GraphNodeDefinition.Core.Single(d => d.TypeName == "CpuParticle").Kind);
        nested.RenameNode(nestedCpu, "Nested particle");
        nested.SetParticleTopology(nestedCpu, draft);
        var nestedSaved = nested.CreateSnapshot();
        Require(MainViewModel.TryGetTopologyExportWarning(nestedSaved, out var nestedWarning, out var nestedArgs) &&
            nestedWarning == "Particle.TopologyExportNested" &&
            nestedArgs.Length == 2 && nestedArgs[0]?.ToString() == "Nested particle" &&
            nestedArgs[1]?.ToString() == "Sample group",
            "The export warning gives the visible group path and particle name.");
        Reject(() => SpawnableGroupPackage.Compile(nestedSaved));
        Reject(() => CpuParticleCompilation.Lower(nestedSaved, null, null));
        Reject(() => CpuParticleCompilation.Draws(nestedSaved, null));
        using (var report = JsonDocument.Parse(Wait(LiberaFxMcpTools.InspectParticleTopology(new ActiveGraphProvider(nested)))))
        {
            var root = report.RootElement;
            var issue = root.GetProperty("drafts")[0];
            Require(root.GetProperty("schemaVersion").GetInt32() == 1 &&
                !root.GetProperty("runtimePayloadProduced").GetBoolean() &&
                issue.GetProperty("nodeId").GetGuid() == nestedCpu.Id &&
                issue.GetProperty("containerPath").GetArrayLength() == 0 &&
                issue.GetProperty("backend").GetString() == "CPU" &&
                issue.GetProperty("settings").GetProperty("topology").GetString() == "Trail" &&
                issue.GetProperty("settings").GetProperty("ribbon").GetString() == "Cross",
                "Topology inspection reports the current graph without claiming a runtime payload.");
        }
        var rootIssue = ParticleTopology.DescribeDrafts(nestedSaved).Single();
        Require(rootIssue.NodeId == nestedCpu.Id && rootIssue.ContainerPath.SequenceEqual([container.Id]) &&
            rootIssue.Settings is { Version: 1, Topology: ParticleTopologyMode.Trail, Ribbon: ParticleRibbonMode.Cross, Width: 2.5 },
            "Compiler diagnostics preserve nested node identity, path and versioned settings.");
        Require(nested.History.Undo() && !ParticleTopology.ContainsDraft(nested.CreateSnapshot()) &&
            nested.History.Redo() && ParticleTopology.ContainsDraft(nested.CreateSnapshot()),
            "Nested topology drafts participate in document undo and redo.");
        VerifySpawnableDraftRejection(draft);
        VerifyInspectorNotification(draft);
        VerifyRemovedGpuContainer();
    }

    private static void VerifyPrivateSpriteTopologyPackage()
    {
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        var cpu = graph.CreateNode(GraphNodeDefinition.Core.Single(d => d.TypeName == "CpuParticle").Kind);
        graph.SetParameter(cpu, "capacity", JsonSerializer.SerializeToElement(64));
        var snapshot = graph.CreateSnapshot();
        var renderer = snapshot.Nodes.Single().ChildGraph!.Nodes.Single(node =>
            CpuParticleSchema.Name(node.Kind) == "CpuParticleSpriteDraw");
        var contract = new ExperimentalCpuSpriteTopologyPackage.Contract(cpu.Id, renderer.Id,
            ExperimentalCpuSpriteTopologyPackage.Direction.Either,
            ExperimentalCpuSpriteTopologyPackage.Aggregate.Average,
            ExperimentalCpuSpriteTopologyPackage.Empty.KeepInput, false, 65792);
        var history = graph.History.CurrentNodeId;
        var bytes = ExperimentalCpuSpriteTopologyPackage.Compile(snapshot, contract);
        var (basePackage, read) = ExperimentalCpuSpriteTopologyPackage.Read(bytes);
        Require(read == contract && graph.History.CurrentNodeId == history &&
            GraphSnapshot.ContentEquals(snapshot, graph.CreateSnapshot()),
            "Private Sprite fixture retains its explicit contract without editing authoring history.");
        var provider = new ActiveGraphProvider(graph);
        Wait(LiberaFxMcpTools.SetCpuSpriteTopology(provider, cpu.Id.ToString("D"), renderer.Id.ToString("D"),
            "Either", "Average", "KeepInput", false, 65792));
        var authored = graph.CreateSnapshot();
        Require(CpuSpriteTopology.Read(cpu.Parameters) is { Direction: "Either", Budget: 65792 },
            "Explicit Sprite settings are persisted on the CPU system.");
        var authoredBytes = ExperimentalCpuSpriteTopologyPackage.CompileAuthored(authored);
        Require(ExperimentalCpuSpriteTopologyPackage.Read(authoredBytes).Contract == contract,
            "Author settings map to the private descriptor.");
        graph.SelectNode(cpu);
        using (var pane = new NodePropertiesPaneViewModel(provider))
        {
            Require(pane.HasCpuSpriteTopology && pane.SpriteDirection == 2 && pane.SpriteAggregate == 1 &&
                pane.SpriteEmpty == 1 && pane.SpriteSelf == 0 && pane.SpriteBudget == "65792",
                "Inspector reflects the authored Sprite settings.");
            pane.SpriteBudget = "0";
            pane.ApplyCpuSpriteTopologyCommand.Execute(null);
            Require(GraphSnapshot.ContentEquals(authored, graph.CreateSnapshot()), "Invalid staged Inspector values do not edit the graph.");
        }
        try { ParticleTopology.RejectUnsupported(authored); throw new Exception("Normal compile accepted Sprite topology."); }
        catch (InvalidDataException) { }
        Require(graph.History.Undo() && GraphSnapshot.ContentEquals(snapshot, graph.CreateSnapshot()),
            "Sprite settings are one undo step.");
        using (var project = new MemoryStream())
        {
            new ProjectFileService().SaveAsync(project, graph).GetAwaiter().GetResult();
            project.Position = 0;
            var saved = JsonNode.Parse(project)!;
            Require(saved["FormatVersion"]!.GetValue<int>() == 24, "History with Sprite settings requires project format 24.");
            saved["FormatVersion"] = 23;
            using var downgraded = new MemoryStream(System.Text.Encoding.UTF8.GetBytes(saved.ToJsonString()));
            try { ProjectDocumentReader.LoadAsync(downgraded).GetAwaiter().GetResult(); throw new Exception("Old project accepted Sprite history."); }
            catch (InvalidDataException) { }
        }
        Require(graph.History.Redo() && GraphSnapshot.ContentEquals(authored, graph.CreateSnapshot()), "Redo restores Sprite settings.");
        var pasted = new GraphWorkspaceViewModel(new UndoRedoManager());
        pasted.PasteSnapshot(authored, 100, 100);
        var pastedSystem = pasted.CreateSnapshot().Nodes.Single();
        var pastedRenderer = pastedSystem.ChildGraph!.Nodes.Single(node =>
            CpuParticleSchema.Name(node.Kind) == "CpuParticleSpriteDraw");
        Require(pastedRenderer.Id != renderer.Id && CpuSpriteTopology.Read(pastedSystem.Parameters)?.RendererId == pastedRenderer.Id,
            "Copy/paste remaps the explicitly bound Sprite renderer.");
        _ = ExperimentalCpuSpriteTopologyPackage.CompileAuthored(pasted.CreateSnapshot());
        var beforeInvalid = graph.CreateSnapshot();
        try
        {
            Wait(LiberaFxMcpTools.SetCpuSpriteTopology(provider, cpu.Id.ToString("D"), renderer.Id.ToString("D"),
                "Either", "Average", "KeepInput", false, 0));
            throw new Exception("Invalid Sprite budget accepted.");
        }
        catch (McpException) { }
        Require(GraphSnapshot.ContentEquals(beforeInvalid, graph.CreateSnapshot()), "Invalid Sprite settings do not edit history.");
        try { GroupAssetLibrary.SerializeAsset(new(14, Guid.NewGuid(), "Sprite", 1, false, authored)); throw new Exception("Old group accepted Sprite topology."); }
        catch (InvalidDataException) { }
        _ = GroupAssetLibrary.SerializeAsset(new(15, Guid.NewGuid(), "Sprite", 1, false, authored));
        graph.SetParameter(cpu, "warmupTime", JsonSerializer.SerializeToElement(1d));
        try { ExperimentalCpuSpriteTopologyPackage.CompileAuthored(graph.CreateSnapshot()); throw new Exception("Warmup accepted."); }
        catch (InvalidDataException) { }
        using (var scene = JsonDocument.Parse(basePackage.RootRenderConfiguration))
            Require(scene.RootElement.GetProperty("cpuParticleVersion").GetInt32() == 7 &&
                scene.RootElement.GetProperty("cpuParticles")[0].GetProperty("rendererId").GetGuid() == renderer.Id,
                "The isolated scene identifies the exact renderer with a new rejecting version.");
        try { SpawnableGroupPackageBinary.Deserialize(bytes); throw new Exception("Normal package loader accepted the fixture."); }
        catch (InvalidDataException) { }
        foreach (var (offset, value) in new (int, byte)[]
        {
            (4, 17), (40, 2), (44, 0), (45, 0), (46, 3), (47, 4), (48, 3), (49, 2), (50, 1)
        })
        {
            var malformed = bytes.ToArray();
            var section = bytes.Length - 60;
            malformed[section + offset] = value;
            try { ExperimentalCpuSpriteTopologyPackage.Read(malformed); throw new Exception("Malformed fixture accepted."); }
            catch (InvalidDataException) { }
        }
        var wrongRenderer = bytes.ToArray();
        wrongRenderer[wrongRenderer.Length - 60 + 24] ^= 0x80;
        try { ExperimentalCpuSpriteTopologyPackage.Read(wrongRenderer); throw new Exception("Mismatched renderer accepted."); }
        catch (InvalidDataException) { }
        try { ExperimentalCpuSpriteTopologyPackage.Read(bytes.AsSpan(0, bytes.Length - 1)); throw new Exception("Truncated fixture accepted."); }
        catch (InvalidDataException) { }
        var extraData = bytes.Concat(new byte[] { 0 }).ToArray();
        BinaryPrimitives.WriteInt64LittleEndian(extraData.AsSpan(8, 8), extraData.Length);
        try { ExperimentalCpuSpriteTopologyPackage.Read(extraData); throw new Exception("Trailing bytes accepted."); }
        catch (InvalidDataException) { }
        var oversizedBase = bytes.ToArray();
        BinaryPrimitives.WriteInt32LittleEndian(oversizedBase.AsSpan(24, 4), 256 * 1024 * 1024 + 1);
        try { ExperimentalCpuSpriteTopologyPackage.Read(oversizedBase); throw new Exception("Oversized base accepted."); }
        catch (InvalidDataException) { }
        foreach (var budget in new ulong[] { 0, 65793 })
        {
            try { ExperimentalCpuSpriteTopologyPackage.Compile(snapshot, contract with { Budget = budget }); throw new Exception("Invalid budget accepted."); }
            catch (InvalidDataException) { }
        }
        var system = snapshot.Nodes.Single();
        var child = system.ChildGraph!;
        var tooLargeScale = renderer with
        {
            Parameters = [.. (renderer.Parameters ?? []),
                new("drawScale", "float", JsonSerializer.SerializeToElement((double)float.MaxValue * 2))]
        };
        var invalidScale = snapshot with
        {
            Nodes = [system with { ChildGraph = child with
            {
                Nodes = child.Nodes.Select(node => node.Id == renderer.Id ? tooLargeScale : node).ToArray()
            } }]
        };
        try { ExperimentalCpuSpriteTopologyPackage.Compile(invalidScale, contract); throw new Exception("Oversized Sprite scale accepted."); }
        catch (InvalidDataException) { }
        var tinyRenderer = renderer with
        {
            Parameters = [.. (renderer.Parameters ?? []).Where(p => p.Id != "drawScale"),
                new("drawScale", "float", JsonSerializer.SerializeToElement(1e-50))]
        };
        var tinyScale = snapshot with
        {
            Nodes = [system with { ChildGraph = child with
            {
                Nodes = child.Nodes.Select(node => node.Id == renderer.Id ? tinyRenderer : node).ToArray()
            } }]
        };
        try { ExperimentalCpuSpriteTopologyPackage.Compile(tinyScale, contract); throw new Exception("Float-underflow Sprite scale accepted."); }
        catch (InvalidDataException) { }
        var extra = new GraphNodeSnapshot(Guid.NewGuid(), GraphNodeKind.Float, "extra", 0, 0, "Float", GraphPortCategory.Parameter);
        try { ExperimentalCpuSpriteTopologyPackage.Compile(snapshot with { Nodes = [.. snapshot.Nodes, extra] }, contract); throw new Exception("Multiple root nodes accepted."); }
        catch (InvalidDataException) { }
    }

    private static void VerifyDiagnosticShortcut()
    {
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        var definition = GraphNodeDefinition.Core.Single(d => d.TypeName == "CpuParticle");
        var first = graph.CreateNode(definition.Kind);
        var second = graph.CreateNode(definition.Kind);
        graph.SetCpuRibbonDiagnostic(first, true);
        graph.SelectNode(first);
        var calls = 0;
        var provider = new ActiveGraphProvider(graph);
        using var pane = new NodePropertiesPaneViewModel(provider,
            exportRibbonDiagnostic: new RelayCommand(() => calls++));
        Require(pane.CanExportRibbonDiagnostic && pane.RibbonTopologyStatus ==
            LocalizationService.Shared.Get("Particle.RibbonTopology.Chain"),
            "The selected source exposes the color-test shortcut and current path.");
        pane.ExportRibbonDiagnosticCommand!.Execute(null);
        Require(calls == 1, "The shortcut invokes the supplied diagnostic command.");
        var before = graph.CreateSnapshot();
        pane.TogglePin();
        graph.SelectNode(second);
        Require(!pane.CanExportRibbonDiagnostic && GraphSnapshot.ContentEquals(before, graph.CreateSnapshot()),
            "A pinned inspector cannot export a different selected particle or edit history.");
        graph.SelectNode(first);
        Require(pane.CanExportRibbonDiagnostic, "Returning to the pinned source restores the shortcut.");
        graph.SetCpuRibbonTrail(first, new(8, 4, 0.1));
        Require(pane.RibbonTopologyStatus == LocalizationService.Shared.Get("Particle.RibbonTopology.Trail"),
            "The inspector reports Trail rather than Chain after an undoable edit.");
        using var report = JsonDocument.Parse(Wait(LiberaFxMcpTools.InspectUnrealColorTest(provider, first.Id.ToString("D"))));
        Require(!report.RootElement.GetProperty("graphStructureReady").GetBoolean() &&
            !report.RootElement.GetProperty("peerAndBindingChecked").GetBoolean() &&
            report.RootElement.GetProperty("issues").GetArrayLength() > 0,
            "MCP reports structural blockers without claiming a live peer or playback.");
    }

    private static void VerifyCpuSequentialDiagnostic()
    {
        var history = new UndoRedoManager();
        var graph = new GraphWorkspaceViewModel(history);
        var cpu = graph.CreateNode(GraphNodeDefinition.Core.Single(d => d.TypeName == "CpuParticle").Kind);
        graph.SelectNode(cpu);
        var provider = new ActiveGraphProvider(graph);
        using var pane = new NodePropertiesPaneViewModel(provider);
        var before = graph.CreateSnapshot();
        Require(pane.ShowCpuRibbonDiagnostic && pane.CanChangeCpuRibbonDiagnostic && !pane.HasCpuRibbonDiagnostic,
            "The root CPU inspector offers the explicit diagnostic.");
        pane.ToggleCpuRibbonDiagnosticCommand.Execute(null);
        var enabled = graph.CreateSnapshot();
        Require(pane.HasCpuRibbonDiagnostic && ParticleTopology.Read(cpu.Parameters) is
            { Version: ParticleTopology.DiagnosticVersion, Topology: ParticleTopologyMode.SequentialDiagnostic,
              Ribbon: ParticleRibbonMode.Single, Width: 1 } &&
            MainViewModel.TryGetTopologyExportWarning(enabled, out _, out _),
            "Enabling the diagnostic leaves ordinary export blocked.");
        Require(history.Undo() && GraphSnapshot.ContentEquals(before, graph.CreateSnapshot()) &&
            history.Redo() && GraphSnapshot.ContentEquals(enabled, graph.CreateSnapshot()),
            "The diagnostic is one undoable edit.");
        using var stream = new MemoryStream();
        new ProjectFileService().SaveAsync(stream, graph).GetAwaiter().GetResult();
        stream.Position = 0;
        using (var json = JsonDocument.Parse(stream))
            Require(json.RootElement.GetProperty("FormatVersion").GetInt32() == 26, "Identified diagnostic projects require format 26.");
        stream.Position = 0;
        var saved = JsonNode.Parse(stream)!;
        saved["FormatVersion"] = 16;
        using (var old = new MemoryStream(System.Text.Encoding.UTF8.GetBytes(saved.ToJsonString())))
            MustReject(() => ProjectDocumentReader.LoadAsync(old).GetAwaiter().GetResult());
        stream.Position = 0;
        Require(ParticleTopology.ContainsDiagnostic(ProjectDocumentReader.LoadAsync(stream).GetAwaiter().GetResult().Graph),
            "Project loading preserves the diagnostic.");
        try
        {
            GroupAssetLibrary.SerializeAsset(new(7, Guid.NewGuid(), "diagnostic", 1, false, enabled));
            throw new Exception("Old group format accepted the CPU diagnostic.");
        }
        catch (InvalidDataException) { }
        _ = GroupAssetLibrary.SerializeAsset(new(17, Guid.NewGuid(), "diagnostic", 1, false, enabled));
        MustReject(() => ParticleTopology.Parse(JsonSerializer.SerializeToElement(new
        {
            version = 2, topology = "SequentialDiagnostic", ribbon = "Cross", width = 1
        })));
        MustReject(() => ParticleTopology.Parse(JsonSerializer.SerializeToElement(new
        {
            version = 2, topology = "SequentialDiagnostic", ribbon = "Single", width = 2
        })));
        Wait(LiberaFxMcpTools.SetCpuRibbonDiagnostic(provider, cpu.Id.ToString("D"), false));
        Require(!ParticleTopology.ContainsDiagnostic(graph.CreateSnapshot()), "MCP removes the diagnostic.");
        Wait(LiberaFxMcpTools.SetCpuRibbonDiagnostic(provider, cpu.Id.ToString("D"), true));
        Require(ParticleTopology.ContainsDiagnostic(graph.CreateSnapshot()), "MCP enables the same diagnostic.");
        Wait(LiberaFxMcpTools.SetCpuRibbonMode(provider, cpu.Id.ToString("D"), "Cross"));
        var cross = graph.CreateSnapshot();
        Require(pane.IsCrossRibbon && ParticleTopology.ContainsCrossDiagnostic(cross),
            "The inspector and MCP share the explicit CPU Cross mode.");
        Wait(LiberaFxMcpTools.SetCpuRibbonDiagnostic(provider, cpu.Id.ToString("D"), true));
        Require(ParticleTopology.ContainsCrossDiagnostic(graph.CreateSnapshot()), "Enabling again does not downgrade Cross.");
        MustReject(() => ParticleTopology.RejectUnsupported(cross));
        using (var crossStream = new MemoryStream())
        {
            new ProjectFileService().SaveAsync(crossStream, graph).GetAwaiter().GetResult();
            crossStream.Position = 0;
            var crossDocument = JsonNode.Parse(crossStream)!;
            Require(crossDocument["FormatVersion"]!.GetValue<int>() == 26, "Identified Cross source requires project format 26.");
            crossDocument["FormatVersion"] = 17;
            using var old = new MemoryStream(System.Text.Encoding.UTF8.GetBytes(crossDocument.ToJsonString()));
            MustReject(() => ProjectDocumentReader.LoadAsync(old).GetAwaiter().GetResult());
        }
        MustReject(() => GroupAssetLibrary.SerializeAsset(new(8, Guid.NewGuid(), "cross", 1, false, cross)));
        _ = GroupAssetLibrary.SerializeAsset(new(17, Guid.NewGuid(), "cross", 1, false, cross));
        Require(history.Undo() && !ParticleTopology.ContainsCrossDiagnostic(graph.CreateSnapshot()) &&
            history.Redo() && ParticleTopology.ContainsCrossDiagnostic(graph.CreateSnapshot()),
            "CPU Cross selection is one undoable edit.");
        Wait(LiberaFxMcpTools.SetCpuRibbonMode(provider, cpu.Id.ToString("D"), "Single"));
        Require(!ParticleTopology.ContainsCrossDiagnostic(graph.CreateSnapshot()), "Single is explicitly restored.");
        using (var historyStream = new MemoryStream())
        {
            new ProjectFileService().SaveAsync(historyStream, graph).GetAwaiter().GetResult();
            historyStream.Position = 0;
            var document = JsonNode.Parse(historyStream)!;
            Require(document["FormatVersion"]!.GetValue<int>() == 26,
                "Identified CPU Cross in history requires project format 26.");
            document["FormatVersion"] = 17;
            using var downgraded = new MemoryStream(System.Text.Encoding.UTF8.GetBytes(document.ToJsonString()));
            MustReject(() => ProjectDocumentReader.LoadAsync(downgraded).GetAwaiter().GetResult());
        }
        var oldSingle = graph.CreateSnapshot();
        Wait(LiberaFxMcpTools.SetCpuRibbonWidthProfile(provider, cpu.Id.ToString("D"), 0));
        var width = graph.CreateSnapshot();
        Require(ParticleTopology.Read(cpu.Parameters) is
            { Version: ParticleTopology.WidthProfileVersion, Width: 0, WidthCurve.Keys.Count: 1 } &&
            pane.ShowCpuRibbonWidth && pane.CpuRibbonWidthKeys.Count == 1,
            "The width-only edit records an identity curve and allows zero width.");
        Require(history.Undo() && GraphSnapshot.ContentEquals(oldSingle, graph.CreateSnapshot()) &&
            history.Redo() && GraphSnapshot.ContentEquals(width, graph.CreateSnapshot()),
            "Width profile is one undoable edit.");
        graph.SetCpuRibbonMode(cpu, ParticleRibbonMode.Cross);
        Require(ParticleTopology.Read(cpu.Parameters) is
            { Version: ParticleTopology.WidthProfileVersion, Ribbon: ParticleRibbonMode.Cross, Width: 0, WidthCurve.Keys.Count: 1 },
            "Changing Ribbon mode preserves the authored width profile.");
        pane.AddCpuRibbonWidthKeyCommand.Execute(null);
        Require(ParticleTopology.Read(cpu.Parameters)!.WidthCurve!.Keys.Count == 2,
            "Inspector adds a distance key without using the timeline.");
        var profiled = graph.CreateSnapshot();
        using (var widthStream = new MemoryStream())
        {
            new ProjectFileService().SaveAsync(widthStream, graph).GetAwaiter().GetResult();
            widthStream.Position = 0;
            var document = JsonNode.Parse(widthStream)!;
            Require(document["FormatVersion"]!.GetValue<int>() == 26, "Identified width profile requires project format 26.");
            document["FormatVersion"] = 18;
            using var downgraded = new MemoryStream(System.Text.Encoding.UTF8.GetBytes(document.ToJsonString()));
            MustReject(() => ProjectDocumentReader.LoadAsync(downgraded).GetAwaiter().GetResult());
        }
        MustReject(() => GroupAssetLibrary.SerializeAsset(new(9, Guid.NewGuid(), "width", 1, false, profiled)));
        _ = GroupAssetLibrary.SerializeAsset(new(17, Guid.NewGuid(), "width", 1, false, profiled));
        try
        {
            Wait(LiberaFxMcpTools.SetCpuRibbonWidthProfile(provider, cpu.Id.ToString("D"), 1,
                JsonSerializer.SerializeToElement(Array.Empty<object>())));
            throw new Exception("Empty width curve accepted.");
        }
        catch (McpException) { }
        pane.ToggleCpuRibbonWaveCommand.Execute(null);
        var waveSnapshot = graph.CreateSnapshot();
        Require(ParticleTopology.Read(cpu.Parameters) is
            { Version: ParticleTopology.WidthWaveVersion, WidthWave.Amplitude: 0.5 } && pane.HasCpuRibbonWave,
            "The CPU inspector enables the width wave explicitly.");
        pane.CpuWaveCyclesPerSecond = "-2";
        Require(ParticleTopology.Read(cpu.Parameters)!.WidthWave!.CyclesPerSecond == -2,
            "The CPU wave accepts a reverse speed.");
        Require(history.Undo() && GraphSnapshot.ContentEquals(waveSnapshot, graph.CreateSnapshot()) &&
            history.Redo() && ParticleTopology.Read(cpu.Parameters)!.WidthWave!.CyclesPerSecond == -2,
            "Wave parameter edits are undoable.");
        graph.SetCpuRibbonWidthProfile(cpu, 3, ParticleTopology.Read(cpu.Parameters)!.WidthCurve);
        graph.SetCpuRibbonMode(cpu, ParticleRibbonMode.Single);
        Require(ParticleTopology.Read(cpu.Parameters) is
            { Version: ParticleTopology.WidthWaveVersion, Ribbon: ParticleRibbonMode.Single, Width: 3, WidthWave.CyclesPerSecond: -2 },
            "Changing width and Ribbon mode preserves the enabled wave.");
        using (var waveStream = new MemoryStream())
        {
            new ProjectFileService().SaveAsync(waveStream, graph).GetAwaiter().GetResult();
            waveStream.Position = 0;
            var document = JsonNode.Parse(waveStream)!;
            Require(document["FormatVersion"]!.GetValue<int>() == 26, "Identified CPU wave requires project format 26.");
            document["FormatVersion"] = 20;
            using var downgraded = new MemoryStream(System.Text.Encoding.UTF8.GetBytes(document.ToJsonString()));
            MustReject(() => ProjectDocumentReader.LoadAsync(downgraded).GetAwaiter().GetResult());
        }
        MustReject(() => GroupAssetLibrary.SerializeAsset(new(11, Guid.NewGuid(), "wave", 1, false, graph.CreateSnapshot())));
        _ = GroupAssetLibrary.SerializeAsset(new(17, Guid.NewGuid(), "wave", 1, false, graph.CreateSnapshot()));
        try
        {
            Wait(LiberaFxMcpTools.SetCpuRibbonWidthWave(provider, cpu.Id.ToString("D"),
                JsonSerializer.SerializeToElement(new { amplitude = 2, distanceCycles = 1, cyclesPerSecond = 1, phaseCycles = 0 })));
            throw new Exception("Invalid CPU wave accepted.");
        }
        catch (McpException) { }
        Wait(LiberaFxMcpTools.SetCpuRibbonWidthWave(provider, cpu.Id.ToString("D"),
            JsonSerializer.SerializeToElement(new { amplitude = 0.25, distanceCycles = 2, cyclesPerSecond = -1, phaseCycles = 1 })));
        Require(ParticleTopology.Read(cpu.Parameters)!.WidthWave is
            { Amplitude: 0.25, DistanceCycles: 2, CyclesPerSecond: -1, PhaseCycles: 1 },
            "MCP writes the same CPU wave settings.");
        pane.ToggleCpuRibbonWaveCommand.Execute(null);
        Require(ParticleTopology.Read(cpu.Parameters) is { Version: ParticleTopology.WidthProfileVersion, WidthWave: null },
            "Disabling wave preserves the explicit static width profile.");
        pane.RemoveCpuRibbonWidthProfileCommand.Execute(null);
        Require(ParticleTopology.Read(cpu.Parameters) is
            { Version: ParticleTopology.DiagnosticVersion, Width: 1, WidthCurve: null, WidthWave: null },
            "Removing the profile explicitly restores legacy Single settings.");
        graph.SetCpuRibbonDiagnostic(cpu, false);
        using (var historyOnly = new MemoryStream())
        {
            new ProjectFileService().SaveAsync(historyOnly, graph).GetAwaiter().GetResult();
            historyOnly.Position = 0;
            var document = JsonNode.Parse(historyOnly)!;
            Require(document["FormatVersion"]!.GetValue<int>() == 26,
                "An identified wave in history requires project format 26.");
            document["FormatVersion"] = 20;
            using var downgraded = new MemoryStream(System.Text.Encoding.UTF8.GetBytes(document.ToJsonString()));
            MustReject(() => ProjectDocumentReader.LoadAsync(downgraded).GetAwaiter().GetResult());
        }
        var gpu = GpuParticleEditorService.Create(graph);
        try { Wait(LiberaFxMcpTools.SetCpuRibbonDiagnostic(provider, gpu.Id.ToString("D"), true)); throw new Exception("GPU diagnostic accepted."); }
        catch (McpException) { }
        try { Wait(LiberaFxMcpTools.SetCpuRibbonWidthProfile(provider, gpu.Id.ToString("D"), 1)); throw new Exception("GPU width profile accepted."); }
        catch (McpException) { }
        try { graph.SetParticleTopology(gpu, ParticleTopology.Encode(new ParticleTopologySettings(
            ParticleTopology.WidthProfileVersion, ParticleTopologyMode.SequentialDiagnostic, ParticleRibbonMode.Single, 1)
            { WidthCurve = CpuRibbonWidthProfile.Identity(1).Curve })); throw new Exception("GPU topology accepted CPU width profile."); }
        catch (InvalidOperationException) { }
        static void MustReject(Action action)
        {
            try { action(); throw new Exception("Invalid diagnostic was accepted."); }
            catch (InvalidDataException) { }
        }
    }

    private static void VerifyWidthProfile()
    {
        var profile = CpuRibbonWidthProfile.Identity(2);
        Require(profile.Curve.Keys.Count == 1 && profile.Curve.Keys[0].Value == 1,
            "A width-only profile has an explicit identity curve.");
        static void Reject(CpuRibbonWidthProfile value)
        {
            try { CpuRibbonWidthProfile.Validate(value); throw new Exception("Invalid width profile was accepted."); }
            catch (InvalidDataException) { }
        }
        Reject(profile with { WidthScale = double.NaN });
        Reject(profile with { WidthScale = 10001 });
        Reject(profile with { Curve = new([]) });
        var key = profile.Curve.Keys[0];
        Reject(profile with { Curve = new([key with { TimeSeconds = 1.01 }]) });
        Reject(profile with { Curve = new([key with { Value = -1 }]) });
        Reject(profile with { Curve = new([key with { InWeight = 0 }]) });
        Reject(profile with { Curve = new(Enumerable.Range(0, 33)
            .Select(i => key with { Id = Guid.NewGuid(), TimeSeconds = i / 32.0 }).ToArray()) });
        var encoded = ParticleTopology.Encode(new ParticleTopologySettings(ParticleTopology.WidthProfileVersion,
            ParticleTopologyMode.SequentialDiagnostic, ParticleRibbonMode.Single, 2) { WidthCurve = profile.Curve });
        var unknown = JsonNode.Parse(encoded.GetRawText())!;
        unknown["widthCurve"]!["wave"] = 1;
        try { ParticleTopology.Parse(JsonSerializer.SerializeToElement(unknown)); throw new Exception("Unknown wave field accepted."); }
        catch (InvalidDataException) { }
        var invalidWeight = JsonNode.Parse(encoded.GetRawText())!;
        invalidWeight["widthCurve"]!["keys"]![0]!["InWeight"] = "bad";
        try { ParticleTopology.Parse(JsonSerializer.SerializeToElement(invalidWeight)); throw new Exception("Invalid weight accepted."); }
        catch (InvalidDataException) { }
        try { ParticleTopology.Encode(new ParticleTopologySettings(ParticleTopology.WidthWaveVersion,
            ParticleTopologyMode.SequentialDiagnostic, ParticleRibbonMode.Single, 1)
            { WidthCurve = profile.Curve, WidthWave = new(0, 0, 0, 1.01) }); throw new Exception("Invalid wave accepted."); }
        catch (InvalidDataException) { }
    }

    private static void VerifyTypedSettings(JsonElement draft)
    {
        var settings = ParticleTopology.Parse(draft)!;
        var encoded = ParticleTopology.Encode(settings);
        Require(settings is { Version: 1, Topology: ParticleTopologyMode.Trail, Ribbon: ParticleRibbonMode.Cross, Width: 2.5 } &&
            encoded.GetProperty("topology").GetString() == "Trail" && encoded.GetProperty("ribbon").GetString() == "Cross" &&
            ParticleTopology.Parse(encoded) == settings,
            "Typed settings preserve the existing version 1 string wire format.");
        var other = new ParticleTopologySettings(1, ParticleTopologyMode.Chain, ParticleRibbonMode.Single, 10000);
        Require(ParticleTopology.Parse(ParticleTopology.Encode(other)) == other,
            "Chain, Single and the maximum width survive typed encoding.");
        var id = Guid.NewGuid();
        var identified = other with { TopologyId = id, TopologyName = "Water" };
        Require(ParticleTopology.Parse(ParticleTopology.Encode(identified)) == identified &&
            settings.TopologyId == Guid.Empty && !encoded.TryGetProperty("topologyId", out _),
            "Topology identities round-trip without changing legacy settings.");
        RejectInvalid(() => ParticleTopology.Parse(JsonSerializer.SerializeToElement(new
        {
            version = 1, topology = "Chain", ribbon = "Single", width = 1, topologyId = Guid.Empty
        })), "An explicit empty topology identity must be rejected.");
        RejectInvalid(() => ParticleTopology.Encode(other with { TopologyName = "Missing identity" }),
            "A display name requires an identified topology.");
        foreach (var invalid in new[]
        {
            settings with { Version = 2 }, settings with { Topology = (ParticleTopologyMode)99 },
            settings with { Ribbon = (ParticleRibbonMode)99 }, settings with { Width = -0.5 },
            settings with { Width = 10001 }, settings with { Width = double.NaN },
            settings with { Width = double.PositiveInfinity }
        })
            RejectInvalid(() => ParticleTopology.Encode(invalid), "Invalid particle topology settings.");
    }

    private static void VerifyPackageTopologyBoundary(GraphNodeSnapshot clean, GraphNodeSnapshot draft)
    {
        var package = new SpawnableGroupPackage([], []) { RootGpuContainers = [clean] };
        var binary = SpawnableGroupPackageBinary.Serialize(package);
        Require(SpawnableGroupPackageBinary.Deserialize(binary).RootGpuContainers.Count == 1,
            "A legacy package without a draft remains readable.");
        Reject(() => SpawnableGroupPackageBinary.Serialize(package with { RootGpuContainers = [draft] }));
        var template = new SpawnableTemplate(Guid.NewGuid(), Guid.NewGuid(), [], [], [], [clean]);
        var templatePackage = new SpawnableGroupPackage([], [template]);
        Reject(() => SpawnableGroupPackageBinary.Serialize(templatePackage with
        {
            Templates = [template with { GpuContainers = [draft] }]
        }));

        var options = new JsonSerializerOptions(JsonSerializerDefaults.Web)
        {
            Converters = { new JsonStringEnumConverter() }
        };
        var cleanJson = JsonSerializer.SerializeToUtf8Bytes(new[] { clean }, options);
        Reject(() => SpawnableGroupPackageBinary.Deserialize(Inject(binary, draft)));
        Reject(() => SpawnableGroupPackageBinary.Deserialize(Inject(SpawnableGroupPackageBinary.Serialize(templatePackage), draft)));
        var setting = draft.Parameters!.Single(item => item.Id == ParticleTopology.ParameterId);
        var duplicate = draft with
        {
            Parameters = [.. draft.Parameters!.Where(item => item.Id != ParticleTopology.ParameterId),
                setting with { Value = ParticleTopology.Encode(null) }, setting]
        };
        RejectInvalid(() => SpawnableGroupPackageBinary.Serialize(package with { RootGpuContainers = [duplicate] }),
            "Duplicate particle topology parameter");
        RejectInvalid(() => SpawnableGroupPackageBinary.Deserialize(Inject(binary, duplicate)),
            "Duplicate particle topology parameter");

        byte[] Inject(byte[] source, GraphNodeSnapshot injectedNode)
        {
            var draftJson = JsonSerializer.SerializeToUtf8Bytes(new[] { injectedNode }, options);
            var offset = source.AsSpan().IndexOf(cleanJson);
            Require(offset >= sizeof(int) &&
                BinaryPrimitives.ReadInt32LittleEndian(source.AsSpan(offset - sizeof(int))) == cleanJson.Length,
                "The GPU metadata blob must be present in the fixture.");
            var injected = new byte[source.Length - cleanJson.Length + draftJson.Length];
            source.AsSpan(0, offset).CopyTo(injected);
            draftJson.AsSpan().CopyTo(injected.AsSpan(offset));
            source.AsSpan(offset + cleanJson.Length).CopyTo(injected.AsSpan(offset + draftJson.Length));
            BinaryPrimitives.WriteInt32LittleEndian(injected.AsSpan(offset - sizeof(int)), draftJson.Length);
            BinaryPrimitives.WriteInt64LittleEndian(injected.AsSpan(8), injected.Length);
            return injected;
        }
    }

    private static void VerifyRemovedGpuContainer()
    {
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        var particle = GpuParticleEditorService.Create(graph);
        using var vm = new GpuWorkspaceViewModel(graph, particle.Id);
        graph.DeleteNode(particle);
        Require(vm.TopologyStatus == GpuTopologyStatus.ContainerMissing && !vm.TryCompile(out _),
            "A removed GPU container reports a typed block rather than compiling stale state.");
    }

    private static void VerifyGroupLoad(GroupAsset group, byte[] bytes)
    {
        var directory = Path.Combine(Environment.CurrentDirectory, "build", "topology-group-" + Guid.NewGuid().ToString("N"));
        Directory.CreateDirectory(directory);
        try
        {
            var path = Path.Combine(directory, group.Id.ToString("N") + GroupAssetLibrary.FileExtension);
            File.WriteAllBytes(path, bytes);
            var library = new GroupAssetLibrary(directory);
            Require(GraphSnapshot.ContentEquals(group.Graph, library.Load(group.Id).Graph),
                "Group format 6 loads its topology draft.");
            var downgraded = JsonNode.Parse(bytes)!;
            downgraded["FormatVersion"] = 5;
            File.WriteAllText(path, downgraded.ToJsonString());
            try { library.Load(group.Id); throw new Exception("Version 5 group draft loaded."); }
            catch (InvalidDataException ex) { Require(ex.Message.Contains("format 6"), "Version 5 group draft fails with a format diagnostic."); }
        }
        finally { Directory.Delete(directory, recursive: true); }
    }

    private static void VerifySpawnableDraftRejection(JsonElement draft)
    {
        foreach (var gpu in new[] { false, true })
        {
            var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
            var spawnable = graph.CreateNode(GraphNodeKind.SpawnableGroup);
            Require(graph.EnterGraph(spawnable), "Spawnable group must be navigable.");
            var particle = gpu ? GpuParticleEditorService.Create(graph) :
                graph.CreateNode(GraphNodeDefinition.Core.Single(d => d.TypeName == "CpuParticle").Kind);
            graph.SetParticleTopology(particle, draft);
            var snapshot = graph.CreateSnapshot();
            GraphValidator.ValidateDocument(snapshot);
            var issue = ParticleTopology.DescribeDrafts(snapshot).Single();
            Require(issue.NodeId == particle.Id && issue.ContainerPath.SequenceEqual([spawnable.Id]) &&
                issue.Backend == (gpu ? ParticleTopologyBackend.GPU : ParticleTopologyBackend.CPU) &&
                issue.Settings is { Topology: ParticleTopologyMode.Trail, Ribbon: ParticleRibbonMode.Cross },
                "Nested Spawnable diagnostics preserve typed settings and CPU/GPU scope.");
            if (gpu)
                Require(GpuProgramDeliveryService.Validate(graph.CreateCurrentSnapshot()).Any(item =>
                    item.NodeId == particle.Id && item.Diagnostic.Code == "ParticleTopologyUnsupported"),
                    "GPU preflight reports a topology draft in its Spawnable scope.");
            Reject(() => SpawnableGroupPackage.Compile(snapshot));
        }
    }

    private static void VerifyGpuExportNotice(GraphWorkspaceViewModel graph, Guid nodeId)
    {
        var text = LocalizationService.Shared;
        var language = text.SelectedLanguage;
        var view = new GpuWorkspaceView();
        view.Open(graph, nodeId);
        var window = new Window { Content = view, Width = 900, Height = 700 };
        window.Show();
        try
        {
            foreach (var id in new[] { "en", "ja" })
            {
                text.SelectedLanguage = text.Languages.Single(item => item.Id == id);
                Dispatcher.UIThread.RunJobs();
                view.FindControl<Button>("ExportSourceButton")!.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
                Dispatcher.UIThread.RunJobs();
                Require(view.FindControl<TextBlock>("Status")!.Text == text.Get("Particle.TopologyCompileUnsupported"),
                    "GPU source export reports the draft in the current language without opening a file picker.");
            }
        }
        finally { window.Close(); view.CloseWorkspace(); text.SelectedLanguage = language; }
    }

    private static void VerifyInspectorNotification(JsonElement draft)
    {
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        var cpu = graph.CreateNode(GraphNodeDefinition.Core.Single(d => d.TypeName == "CpuParticle").Kind);
        graph.SelectNode(cpu);
        using var pane = new NodePropertiesPaneViewModel(new ActiveGraphProvider(graph));
        var view = new NodePropertiesView { DataContext = pane };
        var window = new Window { Content = view, Width = 600, Height = 800 };
        var text = LocalizationService.Shared;
        var language = text.SelectedLanguage;
        var notifications = 0;
        pane.PropertyChanged += (_, e) =>
        {
            if (e.PropertyName == nameof(NodePropertiesPaneViewModel.HasUnsupportedParticleTopology)) notifications++;
        };
        window.Show();
        try
        {
            Pump();
            var warning = view.FindControl<TextBlock>("ParticleTopologyDraftWarning")!;
            Require(!warning.IsEffectivelyVisible && !pane.HasUnsupportedParticleTopology, "Inspector starts without a draft warning.");
            graph.SetParticleTopology(graph.GetNode(cpu.Id), draft);
            Pump();
            Require(notifications > 0 && pane.HasUnsupportedParticleTopology && warning.IsEffectivelyVisible &&
                !view.FindControl<ContentControl>("ParticleTopologyHost")!.IsVisible,
                "Inspector is notified and displays an authored topology draft.");
            foreach (var id in new[] { "en", "ja" })
            {
                text.SelectedLanguage = text.Languages.Single(item => item.Id == id);
                Pump();
                var button = view.FindControl<Button>("RemoveParticleTopologyDraft")!;
                Require(warning.Text == text.Get("Particle.TopologyDraftWarning") &&
                    Equals(button.Content, text.Get("Particle.TopologyRemoveDraft")) &&
                    AutomationProperties.GetName(button) == text.Get("Particle.TopologyRemoveDraft") &&
                    AutomationProperties.GetHelpText(button) == text.Get("Particle.TopologyRemoveHelp"),
                    "Inspector draft warning updates with the selected language.");
            }
            var remove = view.FindControl<Button>("RemoveParticleTopologyDraft")!;
            graph.SetNodeLocked(graph.GetNode(cpu.Id), true);
            Pump();
            Require(!remove.IsEnabled && AutomationProperties.GetHelpText(remove) == text.Get("Particle.TopologyRemoveUnavailable"),
                "Locked nodes cannot have their topology draft removed.");
            graph.SetNodeLocked(graph.GetNode(cpu.Id), false);
            graph.SetParameterLocked(graph.GetNode(cpu.Id), ParticleTopology.ParameterId, true);
            Pump();
            Require(!remove.IsEnabled, "A locked topology parameter cannot be removed.");
            graph.SetParameterLocked(graph.GetNode(cpu.Id), ParticleTopology.ParameterId, false);
            Pump();
            Require(remove.IsEnabled, "Unlocking the parameter restores draft removal.");
            remove.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
            Pump();
            Require(!pane.HasUnsupportedParticleTopology && !warning.IsEffectivelyVisible &&
                ParticleTopology.Read(graph.GetNode(cpu.Id).Parameters) is null,
                "Inspector removes the draft without exposing unsupported authoring.");
            Require(graph.History.Undo(), "Removing a draft must be undoable.");
            Pump();
            Require(pane.HasUnsupportedParticleTopology && warning.IsEffectivelyVisible, "Undo restores the Inspector warning.");
            Require(graph.History.Redo(), "Draft removal must be redoable.");
            Pump();
            Require(!pane.HasUnsupportedParticleTopology && !warning.IsEffectivelyVisible, "Redo removes the draft again.");
        }
        finally { window.Close(); text.SelectedLanguage = language; }

        void Pump() { Dispatcher.UIThread.RunJobs(); window.UpdateLayout(); Dispatcher.UIThread.RunJobs(); }
    }

    private static void VerifyGpuDraftRemoval(GraphWorkspaceViewModel graph, Guid nodeId)
    {
        var view = new GpuWorkspaceView();
        view.Open(graph, nodeId);
        var window = new Window { Content = view, Width = 900, Height = 700 };
        var text = LocalizationService.Shared;
        var language = text.SelectedLanguage;
        window.Show();
        try
        {
            Pump();
            Button Remove() => view.GetLogicalDescendants().OfType<Button>()
                .Single(item => item.Name == "RemoveParticleTopologyDraft");
            foreach (var id in new[] { "en", "ja" })
            {
                text.SelectedLanguage = text.Languages.Single(item => item.Id == id);
                Pump();
                Require(Equals(Remove().Content, text.Get("Particle.TopologyRemoveDraft")) &&
                    AutomationProperties.GetName(Remove()) == text.Get("Particle.TopologyRemoveDraft"),
                    "GPU Flow localizes its accessible removal action.");
            }
            Require(!view.Workspace!.TryCompile(out _) &&
                view.FindControl<TextBlock>("Status")!.Text == text.Get("Particle.TopologyCompileUnsupported"),
                "GPU validation explains that the draft blocks compilation.");
            text.SelectedLanguage = text.Languages.Single(item => item.Id == "en");
            Pump();
            Require(view.FindControl<TextBlock>("Status")!.Text == text.Get("Particle.TopologyCompileUnsupported"),
                "GPU validation status updates when the language changes.");
            graph.SetNodeLocked(graph.GetNode(nodeId), true);
            Pump();
            Require(!Remove().IsEnabled && AutomationProperties.GetHelpText(Remove()) == text.Get("Particle.TopologyRemoveUnavailable"),
                "GPU Flow updates removal availability when a node is locked.");
            graph.SetNodeLocked(graph.GetNode(nodeId), false);
            Pump();
            Require(Remove().IsEnabled, "GPU Flow restores removal when unlocked.");
            graph.SetParameterLocked(graph.GetNode(nodeId), ParticleTopology.ParameterId, true);
            Pump();
            Require(!Remove().IsEnabled, "GPU Flow respects a locked topology parameter.");
            graph.SetParameterLocked(graph.GetNode(nodeId), ParticleTopology.ParameterId, false);
            Pump();
            Remove().RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
            Pump();
            Require(ParticleTopology.Read(graph.GetNode(nodeId).Parameters) is null &&
                !view.GetLogicalDescendants().OfType<Button>().Any(item => item.Name == "RemoveParticleTopologyDraft") &&
                view.FindControl<TextBlock>("Status")!.Text == "",
                "GPU Flow removes the draft and its warning.");
            Require(graph.History.Undo(), "GPU draft removal must be undoable.");
            Pump();
            Require(ParticleTopology.Read(graph.GetNode(nodeId).Parameters) is not null && Remove().IsEnabled,
                "Undo restores the GPU draft and removal action.");
        }
        finally { window.Close(); view.CloseWorkspace(); text.SelectedLanguage = language; }

        void Pump() { Dispatcher.UIThread.RunJobs(); window.UpdateLayout(); Dispatcher.UIThread.RunJobs(); }
    }

    private static void VerifyEditor(GraphWorkspaceViewModel graph, Guid nodeId)
    {
        var text = LocalizationService.Shared;
        var originalLanguage = text.SelectedLanguage;
        var first = new ParticleTopologyEditorView(graph, nodeId);
        var second = new ParticleTopologyEditorView(graph, nodeId);
        var host = new StackPanel();
        host.Children.Add(first); host.Children.Add(second);
        var window = new Window { Content = host, Width = 700, Height = 800 };
        window.Show();
        try
        {
            Pump();
            ComboBox Choice(ParticleTopologyEditorView view, string name) =>
                view.GetLogicalDescendants().OfType<ComboBox>().Single(item => item.Name == name);
            var snapshot = graph.CreateSnapshot();
            foreach (var language in new[] { "en", "ja" })
            {
                text.SelectedLanguage = text.Languages.Single(item => item.Id == language);
                Pump();
                Require(Choice(first, "TopologyMode").SelectedItem is ComboBoxItem { Tag: "Chain" } &&
                    Choice(second, "RibbonMode").SelectedItem is ComboBoxItem { Tag: "Single" },
                    "Both mounted views retain the same draft while switching language.");
            }
            Require(GraphSnapshot.ContentEquals(snapshot, graph.CreateSnapshot()), "Language changes do not edit the document.");
            var width = first.GetLogicalDescendants().OfType<TextBox>().Single(item => item.Name == "RibbonWidth");
            TextBlock Error() => first.GetLogicalDescendants().OfType<TextBlock>().Single(item => item.Name == "TopologyError");
            Require(AutomationProperties.GetHelpText(Choice(first, "TopologyMode")) == text.Get("Particle.TopologyPresetHelp") &&
                AutomationProperties.GetHelpText(Choice(first, "RibbonMode")) == text.Get("Particle.RibbonShapeHelp") &&
                AutomationProperties.GetHelpText(width) == text.Get("Particle.RibbonWidthHelp"),
                "Draft controls expose localized explanations to assistive technology.");
            width.Text = (-0.5).ToString(CultureInfo.CurrentCulture);
            first.GetLogicalDescendants().OfType<Button>().Single(item => item.Name == "ApplyTopology")
                .RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
            Require(GraphSnapshot.ContentEquals(snapshot, graph.CreateSnapshot()) &&
                Error().Text == text.Get("Particle.TopologyInvalid") &&
                AutomationProperties.GetHelpText(width) == text.Get("Particle.TopologyInvalid"),
                "Invalid UI width gives an accessible explanation without editing the graph.");
            var invalidText = width.Text;
            text.SelectedLanguage = text.Languages.Single(item => item.Id == "en");
            Pump();
            Require(width.Text == invalidText && Error().Text == text.Get("Particle.TopologyInvalid") &&
                AutomationProperties.GetHelpText(width) == text.Get("Particle.TopologyInvalid"),
                "Language changes preserve invalid input and translate its accessible explanation.");
            width.Text = 1.ToString(CultureInfo.CurrentCulture);
            first.GetLogicalDescendants().OfType<Button>().Single(item => item.Name == "ApplyTopology")
                .RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
            Require(GraphSnapshot.ContentEquals(snapshot, graph.CreateSnapshot()) && Error().Text == "" &&
                AutomationProperties.GetHelpText(width) == text.Get("Particle.RibbonWidthHelp"),
                "A successful no-op clears a stale validation error.");
            text.SelectedLanguage = text.Languages.Single(item => item.Id == "ja");
            Pump();
            width.Text = 3.5.ToString(CultureInfo.CurrentCulture);
            var mode = Choice(first, "TopologyMode");
            mode.SelectedItem = mode.Items.OfType<ComboBoxItem>().Single(item => (string?)item.Tag == "Trail");
            var ribbon = Choice(first, "RibbonMode");
            ribbon.SelectedItem = ribbon.Items.OfType<ComboBoxItem>().Single(item => (string?)item.Tag == "Cross");
            text.SelectedLanguage = text.Languages.Single(item => item.Id == "en");
            Pump();
            Require(width.Text == 3.5.ToString(CultureInfo.CurrentCulture) &&
                Choice(first, "TopologyMode").SelectedItem is ComboBoxItem { Tag: "Trail" } &&
                Choice(first, "RibbonMode").SelectedItem is ComboBoxItem { Tag: "Cross" },
                "Language changes retain uncommitted topology controls.");
            first.GetLogicalDescendants().OfType<Button>().Single(item => item.Name == "ApplyTopology")
                .RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
            Pump();
            Require(ParticleTopology.Read(graph.GetNode(nodeId).Parameters) is
                    { Topology: ParticleTopologyMode.Trail, Ribbon: ParticleRibbonMode.Cross, Width: 3.5 } &&
                Choice(second, "RibbonMode").SelectedItem is ComboBoxItem { Tag: "Cross" },
                "UI edits use shared workspace history and refresh another view.");
            using (var read = JsonDocument.Parse(Wait(LiberaFxMcpTools.ReadParticleTopology(
                       new ActiveGraphProvider(graph), nodeId.ToString("D"))))
                Require(read.RootElement.GetProperty("draft").GetProperty("topology").GetString() == "Trail" &&
                    read.RootElement.GetProperty("draft").GetProperty("ribbon").GetString() == "Cross" &&
                    read.RootElement.GetProperty("draft").GetProperty("width").GetDouble() == 3.5,
                    "MCP reads the UI-authored draft without changing its values.");
            using (var stream = new MemoryStream())
            {
                new ProjectFileService().SaveAsync(stream, graph).GetAwaiter().GetResult();
                stream.Position = 0;
                var saved = ProjectDocumentReader.LoadAsync(stream).GetAwaiter().GetResult();
                Require(ParticleTopology.Read(saved.Graph.Nodes.Single(node => node.Id == nodeId).Parameters) is
                    { Topology: ParticleTopologyMode.Trail, Ribbon: ParticleRibbonMode.Cross, Width: 3.5 },
                    "UI-authored settings survive project save and load.");
            }
            Require(graph.History.Undo(), "The topology UI edit is undoable.");
            Pump();
            Require(Choice(first, "TopologyMode").SelectedItem is ComboBoxItem { Tag: "Chain" } &&
                Choice(second, "RibbonMode").SelectedItem is ComboBoxItem { Tag: "Single" },
                "Undo refreshes both views.");
            mode = Choice(first, "TopologyMode");
            mode.SelectedItem = mode.Items.OfType<ComboBoxItem>().Single(item => (string?)item.Tag == "");
            Require(!Choice(first, "RibbonMode").IsEnabled && !width.IsEnabled,
                "Choosing None disables the irrelevant shape and width fields.");
            first.GetLogicalDescendants().OfType<Button>().Single(item => item.Name == "ApplyTopology")
                .RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
            Pump();
            Require(ParticleTopology.Read(graph.GetNode(nodeId).Parameters) is null && graph.History.Undo(),
                "Saving None removes the draft as one undoable edit.");
            Pump();
            Require(ParticleTopology.Read(graph.GetNode(nodeId).Parameters) is { Topology: ParticleTopologyMode.Chain },
                "Undo restores the removed draft.");
        }
        finally { window.Close(); text.SelectedLanguage = originalLanguage; }

        void Pump() { Dispatcher.UIThread.RunJobs(); window.UpdateLayout(); Dispatcher.UIThread.RunJobs(); }
    }

    private static string Wait(Task<string> task)
    {
        while (!task.IsCompleted) Dispatcher.UIThread.RunJobs();
        return task.GetAwaiter().GetResult();
    }

    private static void Reject(Action action)
    {
        try { action(); throw new Exception("Topology draft compiled silently."); }
        catch (InvalidDataException ex) { Require(ex.Message.Contains("Trail/Chain"), "Compilation reports the unsupported draft."); }
    }

    private static void RejectInvalid(Action action, string message)
    {
        try { action(); throw new Exception("Invalid topology was accepted."); }
        catch (InvalidDataException ex) { Require(ex.Message.Contains(message), "Invalid topology reports its cause."); }
    }

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }
}
