using System.Text.Json;
using System.Text.Json.Nodes;
using System.Buffers.Binary;
using System.Security.Cryptography;
using Avalonia.Controls;
using Avalonia.Threading;
using Avalonia.Platform;
using Avalonia.LogicalTree;
using ModelContextProtocol;
using LibraGpu.Core;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Models.Resources;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.Mcp;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;
using LiberaFx.ViewModels.Panels;
using LiberaFx.Views.Gpu;
using LiberaFx.Services.Compilation;
using LiberaFx.Services.Project;

namespace LiberaFx.Tests;

internal static class GpuParticleEditorTests
{
    private static void GpuRenderGraphChecks(GraphWorkspaceViewModel graph, Guid container, string flow)
    {
        var gpu = graph.CreateSnapshot().Nodes.Single(n => n.Id == container);
        var renderer = GpuRenderGraph.Renderer(gpu.ChildGraph, flow);
        Check(renderer is { ChildGraph: not null } && GpuRenderGraph.IsRenderer(renderer.Kind) &&
            renderer.ChildGraph!.Nodes.Any(n => n.Kind.Value == RenderGraphSchema.OutputKind),
            "Every GPU sprite step owns a GPU Sprite Renderer node with a default Render Graph");
        GpuRenderGraph.Validate(gpu);
        var state = GpuParticleEditorService.ReadState(gpu);
        var program = GpuRenderGraph.Compile(renderer!, state);
        var packet = Convert.FromBase64String(program.Base64);
        Check(packet[0] == (byte)'L' && BitConverter.ToUInt32(packet, 20) == (uint)KernelStage.Render &&
            program.Outputs.Select(o => (o.Id, o.Offset, o.Width)).SequenceEqual(
                GpuRenderKernel.SpriteOutputs.Select(o => (o.Id, o.Offset, o.Width))),
            "The default GPU Render Graph compiles to a Render-stage packet with the Sprite output row");
        // An authored graph with math and ID: math lowers, ID is rejected on GPU.
        var child = renderer!.ChildGraph!;
        var particle = child.Nodes.Single(n => n.Kind.Value == RenderGraphSchema.ParticleKind);
        var output = child.Nodes.Single(n => n.Kind.Value == RenderGraphSchema.OutputKind);
        var multiplyDefinition = GraphNodeDefinition.All.Single(d => d.Namespace == "LiberaFx" && d.TypeName == "MultiplyVector2");
        var multiply = new GraphNodeSnapshot(Guid.NewGuid(), multiplyDefinition.Kind, "Scale", 300, 300, multiplyDefinition.PortType,
            multiplyDefinition.PortCategory, Parameters: [new("b", "vector2", System.Text.Json.JsonSerializer.SerializeToElement(new[] { 3.0, 3.0 }))]);
        var edges = child.Connections.Where(e => !(e.TargetNodeId == output.Id && e.TargetPortId == "size")).ToList();
        edges.Add(new(particle.Id, multiply.Id, "a", "size"));
        edges.Add(new(multiply.Id, output.Id, "size"));
        var scaled = renderer with { ChildGraph = child with { Nodes = [.. child.Nodes, multiply], Connections = edges } };
        Check(GpuRenderGraph.Compile(scaled, state).Outputs.Count == 5, "Math nodes in a GPU Render Graph compile to GPU bytecode");
        var withId = renderer with { ChildGraph = child with { Connections = [.. child.Connections.Where(e =>
            !(e.TargetNodeId == output.Id && e.TargetPortId == "size")), new(particle.Id, output.Id, "size", "id")] } };
        try
        {
            GpuRenderGraph.Compile(withId, state);
            Check(false, "Render Particle ID must be rejected on GPU");
        }
        catch (InvalidDataException) { }
        Check(GraphNodeDefinition.Find(renderer.Kind) is { } definition &&
            RenderGraphSchema.PlacementError(definition.Kind, false) is not null && !RenderNodeSchema.IsRenderNode(definition),
            "GPU renderers are owned by the GPU flow, not placed by hand or compiled as engine draw nodes");
    }

    /// <summary>GPU offers the same Sprite / Sprite Animation renderer pair as CPU.</summary>
    private static void GpuSpriteAnimationRendererChecks(GraphWorkspaceViewModel graph, GpuWorkspaceViewModel vm, Guid container)
    {
        var before = vm.State.Program.Flow.Count;
        vm.AddFlow(FlowKind.RenderSprite, GpuSpriteRenderer.SpriteAnimation);
        var flow = vm.State.Program.Flow.Last();
        var gpu = graph.CreateSnapshot().Nodes.Single(n => n.Id == container);
        var renderer = GpuRenderGraph.Renderer(gpu.ChildGraph, flow.Id);
        Check(vm.State.Program.Flow.Count == before + 1 &&
            vm.State.RendererSettings[flow.Id].Renderer == GpuSpriteRenderer.SpriteAnimation &&
            renderer?.Kind == GpuRenderGraph.SpriteAnimationRendererKind &&
            GpuParticleEditorService.RendererTypeName(vm.State, flow) == "GPU Sprite Animation Renderer",
            "Adding a GPU Sprite Animation renderer creates its own renderer node type");
        GpuRenderGraph.Validate(gpu);
        Check(GpuRenderGraph.Compile(renderer!, vm.State).Outputs.Count == 5,
            "The GPU Sprite Animation renderer uses the same Sprite Render Graph contract");
        // Edit the graph, switch to Sprite: the node is retargeted and keeps the authored graph.
        var edited = renderer! with { ChildGraph = renderer.ChildGraph! with { Connections = renderer.ChildGraph.Connections
            .Where(e => e.TargetPortId != "right").ToArray() } };
        var owner = graph.GetNode(container);
        owner.SetChildGraphValue(owner.ChildGraph! with { Nodes = owner.ChildGraph.Nodes.Select(n => n.Id == edited.Id ? edited : n).ToArray() });
        vm.Edit(new() { Action = "renderer", NodeId = flow.Id, SpriteRenderer = GpuSpriteRenderer.Sprite });
        var switched = GpuRenderGraph.Renderer(graph.CreateSnapshot().Nodes.Single(n => n.Id == container).ChildGraph, flow.Id)!;
        Check(switched.Id == renderer.Id && switched.Kind == GpuRenderGraph.SpriteRendererKind &&
            switched.ChildGraph!.Connections.Count == edited.ChildGraph!.Connections.Count,
            "Switching the GPU renderer type keeps its node and Render Graph");
        graph.History.Undo();
        Check(GpuRenderGraph.Renderer(graph.CreateSnapshot().Nodes.Single(n => n.Id == container).ChildGraph, flow.Id)?.Kind ==
            GpuRenderGraph.SpriteAnimationRendererKind, "Renderer type switch is undoable");
        vm.Edit(new() { Action = "flow-remove", NodeId = flow.Id });
        Check(GpuRenderGraph.Renderer(graph.CreateSnapshot().Nodes.Single(n => n.Id == container).ChildGraph, flow.Id) is null,
            "Removing the step removes its GPU Sprite Animation renderer");
    }

    private static void Check(bool value, string message) { if (!value) throw new Exception(message); }
    private static void VerifyFlowVisualization()
    {
        var program = GpuSamples.CreateEmitter();
        var map = GpuFlowVisualization.Create(new() { Program = program });
        Check(map.SourceCompiled && map.Steps.Count == program.Flow.Count &&
            map.Steps.All(step => step.CompiledMetadata is not null),
            "Flow map uses the compiled source metadata while preserving authored flow steps");
        Check(map.Steps.Single(step => step.Flow.Id == "spawnStep").Inputs.Any(port =>
                port.Name == "emitterPosition" && port.Detail.Contains("external host uniform")) &&
            map.Transfers.Any(transfer => transfer.ProducerFlowId == "spawnStep" &&
                transfer.ConsumerFlowId == "updateStep" && transfer.Attribute == "Position" &&
                transfer.IsTypeCompatible && transfer.ProducerPrecedesConsumer),
            "Flow map distinguishes host uniforms and projects real attribute producer/consumer ports");
        Check(map.Transfers.All(transfer => transfer.ConsumerFlowId != "renderStep"),
            "Billboard rendering is not assigned invented particle-attribute consumers");

        var updateKernel = program.Kernels.Single(kernel => kernel.Id == "update");
        var disconnectedRead = new GpuNode
        {
            Id = "unusedSizeRead",
            Op = GpuOp.ReadAttribute,
            Type = GpuType.Float2,
            Attribute = "Size"
        };
        var withDisconnectedRead = program with
        {
            Kernels = program.Kernels.Select(kernel => kernel.Id == updateKernel.Id
                ? kernel with { Nodes = [.. kernel.Nodes, disconnectedRead] }
                : kernel).ToList()
        };
        var disconnectedMap = GpuFlowVisualization.Create(new() { Program = withDisconnectedRead });
        Check(disconnectedMap.Steps.Single(step => step.Flow.Id == "updateStep").Inputs.Any(port =>
                port.Name == "Size" && !port.IsReachableFromWrite) &&
            disconnectedMap.Transfers.All(transfer => transfer.Attribute != "Size"),
            "Unconnected reads are inspectable but do not fabricate cross-flow transfers");

        var reversed = GpuFlowVisualization.Create(new()
        {
            Program = program with { Flow = [program.Flow[1], program.Flow[0], program.Flow[2]] }
        });
        Check(!reversed.SourceCompiled &&
            reversed.Transfers.Any(transfer => transfer.Attribute == "Position" &&
                transfer.ProducerFlowId == "spawnStep" && transfer.ConsumerFlowId == "updateStep" &&
                !transfer.ProducerPrecedesConsumer),
            "Invalid authored order retains the real dependency and flags its direction rather than inventing execution");

        var unsupported = GpuFlowVisualization.Create(new()
        {
            Program = program with
            {
                Flow = program.Flow.Select(flow => flow.Id == "renderStep"
                    ? flow with { Kind = FlowKind.ComputePass }
                    : flow).ToList()
            }
        });
        var unsupportedStep = unsupported.Steps.Single(step => step.Flow.Id == "renderStep");
        Check(!unsupported.SourceCompiled && unsupportedStep.UnsupportedReasons.Count > 0 &&
            unsupportedStep.Inputs.Any(port => port.Name == "billboardTexture"),
            "Unsupported flow relationships and their authored resource bindings remain inspectable");
    }
    private static void VerifyDefaultLayout(GraphNodeViewModel container)
    {
        var state = GpuParticleEditorService.ReadState(container);
        foreach (var kernel in state.Program.Kernels)
        {
            var visible = kernel.Nodes.Where(n => !GpuGraphLayout.IsStageInputNode(n)).ToArray();
            foreach (var node in visible)
            {
                var position = state.Positions[GpuParticleEditorService.Key(kernel.Id, node.Id)];
                foreach (var input in node.Inputs.Where(id => visible.Any(n => n.Id == id)))
                    Check(state.Positions[GpuParticleEditorService.Key(kernel.Id, input)].X + 230 < position.X,
                        "Default GPU connections flow left to right with space for wires");
                foreach (var other in visible.Where(other => other.Id != node.Id))
                {
                    var otherPosition = state.Positions[GpuParticleEditorService.Key(kernel.Id, other.Id)];
                    Check(Math.Abs(position.X - otherPosition.X) >= 230 ||
                        position.Y + GpuGraphLayout.NodeHeight(node) <= otherPosition.Y ||
                        otherPosition.Y + GpuGraphLayout.NodeHeight(other) <= position.Y,
                        "Default GPU layout separates nodes including tall multi-input operations");
                }
            }
        }
        var history = new UndoRedoManager();
        var workspace = new GraphWorkspaceViewModel(history);
        var saved = GpuParticleEditorService.Create(workspace);
        using var vm = new GpuWorkspaceViewModel(workspace, saved.Id);
        var update = vm.State.Program.Kernels.Single(k => k.Stage == KernelStage.Update);
        vm.EnterKernel(update.Id);
        var first = update.Nodes[0];
        var key = GpuParticleEditorService.Key(update.Id, first.Id);
        workspace.SetParameter(saved, GpuParticleEditorService.ParameterId,
            JsonSerializer.SerializeToElement(vm.State with { Positions = [] }, GpuParticleEditorService.Json));
        Check(vm.GetPosition(first) == GpuGraphLayout.CreatePositions(update)[key],
            "Legacy GPU state without saved coordinates uses dependency layout");
        vm.Edit(new() { Action = "move", KernelId = update.Id, NodeId = first.Id, Position = new(987, 654) });
        var before = JsonSerializer.Serialize(vm.State.Positions, GpuParticleEditorService.Json);
        using (var reopened = new GpuWorkspaceViewModel(workspace, saved.Id))
        {
            reopened.EnterKernel(update.Id);
            Check(reopened.GetPosition(first) == new GpuPosition(987, 654),
                "Opening a GPU workspace preserves manually saved coordinates");
        }
        var program = GpuCompiler.Serialize(vm.State.Program);
        vm.ArrangeNodes();
        var arranged = GpuGraphLayout.CreatePositions(update);
        Check(update.Nodes.Where(n => !GpuGraphLayout.IsStageInputNode(n)).All(n => vm.GetPosition(n) == arranged[GpuParticleEditorService.Key(update.Id, n.Id)]) &&
            GpuCompiler.Serialize(vm.State.Program) == program, "Explicit arrangement changes layout only");
        history.Undo();
        Check(JsonSerializer.Serialize(vm.State.Positions, GpuParticleEditorService.Json) == before,
            "One undo restores the entire prior GPU arrangement");
        history.Redo();
        Check(update.Nodes.Where(n => !GpuGraphLayout.IsStageInputNode(n)).All(n => vm.GetPosition(n) == arranged[GpuParticleEditorService.Key(update.Id, n.Id)]),
            "Redo restores the arranged GPU graph");
        var draft = new KernelGraph { Id = "draft", Nodes =
        [
            new() { Id = "a", Op = GpuOp.Add, Inputs = ["b", "missing"] },
            new() { Id = "b", Op = GpuOp.Add, Inputs = ["a"] },
            new() { Id = "unused", Op = GpuOp.Constant }
        ] };
        var draftBefore = JsonSerializer.Serialize(draft);
        Check(GpuGraphLayout.CreatePositions(draft).Count == 3 && JsonSerializer.Serialize(draft) == draftBefore,
            "Cyclic, disconnected and missing-input drafts remain editable without IR mutation");
        var matrixInputs = new KernelGraph { Id = "matrixInputs", Nodes =
        [
            .. Enumerable.Range(0, 4).Select(row => new GpuNode
                { Id = $"row{row}", Op = GpuOp.ReadUniform, Uniform = $"emitterRow{row}", Type = GpuType.Float4 }),
            new() { Id = "consumer", Op = GpuOp.Add, Type = GpuType.Float4, Inputs = ["row0", "row1"] }
        ] };
        var matrixLayout = GpuGraphLayout.CreatePositions(matrixInputs);
        Check(matrixLayout.Count == 1 && matrixLayout.ContainsKey(GpuParticleEditorService.Key("matrixInputs", "consumer")),
            "Emitter Matrix row uniforms belong to the stage input card, not standalone node layout.");
    }
    private static void VerifyPrivateRibbonIdentity()
    {
        var history = new UndoRedoManager();
        var graph = new GraphWorkspaceViewModel(history);
        var node = GpuParticleEditorService.Create(graph);
        var sample = GpuSamples.CreateEmitter(128);
        var renderer = GpuParticleEditorService.NewPrivateRibbonRenderer("privateRibbon");
        var state = new GpuEditorState
        {
            Program = sample with
            {
                Version = 2, Resources = [],
                Flow = [sample.Flow[0] with { SpawnShape = null }, sample.Flow[1], renderer]
            }
        };
        graph.SetParameter(node, GpuParticleEditorService.ParameterId,
            JsonSerializer.SerializeToElement(state, GpuParticleEditorService.Json));
        var savedId = renderer.RendererId;
        var before = graph.CreateSnapshot();
        try
        {
            GpuParticleEditorService.Apply(graph, node.Id,
                [new GpuEdit { Action = "flow-add", Flow = GpuParticleEditorService.NewPrivateRibbonRenderer("another") }]);
            throw new Exception("General GPU edit accepted private renderer creation.");
        }
        catch (ArgumentException) { }
        Check(GraphSnapshot.ContentEquals(before, graph.CreateSnapshot()),
            "General UI/MCP edit cannot create private renderers");
        history.Undo();
        Check(GpuParticleEditorService.ReadState(graph.GetNode(node.Id)).Program.Version == 1,
            "Undo restores pre-private GPU source without silently upgrading it");
        history.Redo();
        Check(GpuParticleEditorService.ReadState(graph.GetNode(node.Id)).Program.Flow[2].RendererId == savedId,
            "Redo restores the saved renderer UUID");
        var snapshot = graph.CreateSnapshot();
        var reopened = new GraphWorkspaceViewModel(new UndoRedoManager());
        reopened.InitializeFromSnapshot(JsonSerializer.Deserialize<GraphSnapshot>(JsonSerializer.Serialize(snapshot))!);
        Check(GpuParticleEditorService.ReadState(reopened.GetNode(node.Id)).Program.Flow[2].RendererId == savedId,
            "Source serialization retains renderer UUID");
        graph.PasteSnapshot(snapshot, 400, 0);
        var copy = graph.CreateSnapshot().Nodes.Single(n => n.Id != node.Id);
        var copiedId = GpuParticleEditorService.ReadState(copy).Program.Flow[2].RendererId;
        Check(copiedId is not null && copiedId != savedId && copiedId != Guid.Empty,
            "Copy receives a new renderer UUID instead of aliasing the original");
        history.Undo();
        history.Redo();
        Check(GpuParticleEditorService.ReadState(graph.CreateSnapshot().Nodes.Single(n => n.Id == copy.Id))
            .Program.Flow[2].RendererId == copiedId, "Paste redo retains the copy UUID");
        using var stream = new MemoryStream();
        new ProjectFileService().SaveAsync(stream, graph).GetAwaiter().GetResult();
        using var document = JsonDocument.Parse(stream.ToArray());
        Check(document.RootElement.GetProperty("FormatVersion").GetInt32() >= 16,
            "Private source requires an explicit newer project format");
        var old = JsonNode.Parse(stream.ToArray())!;
        old["FormatVersion"] = 15;
        using var downgraded = new MemoryStream(System.Text.Encoding.UTF8.GetBytes(old.ToJsonString()));
        try
        {
            new ProjectFileService().LoadAsync(downgraded).GetAwaiter().GetResult();
            throw new Exception("Old project format accepted private source.");
        }
        catch (InvalidDataException) { }
        history.Undo();
        history.Undo();
        using var historyOnly = new MemoryStream();
        new ProjectFileService().SaveAsync(historyOnly, graph).GetAwaiter().GetResult();
        using var historyDocument = JsonDocument.Parse(historyOnly.ToArray());
        Check(historyDocument.RootElement.GetProperty("FormatVersion").GetInt32() >= 16,
            "Private source in a redo history branch retains its format requirement");
        try
        {
            GroupAssetLibrary.SerializeAsset(new(6, Guid.NewGuid(), "private", 1, false, snapshot));
            throw new Exception("Old group format accepted private source.");
        }
        catch (InvalidDataException) { }
        _ = GroupAssetLibrary.SerializeAsset(new(7, Guid.NewGuid(), "private", 1, false, snapshot));
    }

    private static void VerifyRibbonAddFromDefaultEmitter()
    {
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        var node = GpuParticleEditorService.Create(graph);
        var view = new GpuWorkspaceView();
        void AddRibbonFromMenu()
        {
            var add = view.FindControl<StackPanel>("FlowPanel")!.GetLogicalDescendants().OfType<Button>()
                .Single(button => button.Content as string == LocalizationService.Shared.Get("Cpu.Flow.AddRenderer"));
            var item = ((MenuFlyout)add.Flyout!).Items.OfType<MenuItem>()
                .Single(menu => menu.Header as string == LocalizationService.Shared.Get("Gpu.SharedRibbonAdd"));
            item.RaiseEvent(new Avalonia.Interactivity.RoutedEventArgs(MenuItem.ClickEvent));
        }
        var initial = GpuParticleEditorService.ReadState(node);
        GpuParticleEditorService.Apply(graph, node.Id, [new() { Action = "flow-update", Flow = initial.Program.Flow[0] with
            { SpawnShape = new() { Kind = GpuSpawnShapeKind.Box, HalfExtents = [1, 1, 1] } } }]);
        view.Open(graph, node.Id);
        var before = graph.CreateSnapshot();
        AddRibbonFromMenu();
        Check(GraphSnapshot.ContentEquals(before, graph.CreateSnapshot()) &&
            view.FindControl<TextBlock>("Status")!.Text!.Contains("unmodified", StringComparison.Ordinal),
            "Unsupported Ribbon inputs must show a reason without crashing or changing the graph.");
        view.CloseWorkspace();
        Check(graph.History.Undo(), "Restore the original emitter shape.");
        node = graph.GetNode(node.Id);
        Check(GpuParticleEditorService.ReadState(node).Program.SpawnRate is null,
            "The regression fixture must use the new Emission graph instead of a legacy explicit rate.");
        before = graph.CreateSnapshot();
        var emission = ParticleEmission.Stage(node.ChildGraph)!.ChildGraph!;
        view.Open(graph, node.Id);
        AddRibbonFromMenu();
        var state = GpuParticleEditorService.ReadState(graph.GetNode(node.Id));
        Check(state.Program.Version == 3 && state.Program.SharedTopology is not null && state.Program.Capacity == initial.Program.Capacity &&
            state.Program.Capacity > 256 &&
            GraphSnapshot.ContentEquals(emission, ParticleEmission.Stage(graph.GetNode(node.Id).ChildGraph)!.ChildGraph!),
            "Ribbon creation must resolve the default Emission rate while preserving the editable host graph.");
        var after = graph.CreateSnapshot();
        Check(graph.History.Undo() && GraphSnapshot.ContentEquals(before, graph.CreateSnapshot()) &&
            graph.History.Redo() && GraphSnapshot.ContentEquals(after, graph.CreateSnapshot()),
            "Adding Ribbon from the menu must remain one undoable edit.");
        GpuParticleEditorService.SetSharedSpriteRendererName(graph, node.Id, "Sparks");
        var material = graph.GetNode(node.Id).Definition.InputPorts!.Single(port => port.Id == "proceduralMaterial");
        Check(material.Name == "GPU Sprite Renderer · Sparks: Material", "Material pins must follow their renderer name.");
        var sprite = GpuParticleEditorService.ReadState(graph.GetNode(node.Id)).Program.Flow.Single(flow => flow.Kind == FlowKind.RenderSprite);
        typeof(GpuWorkspaceView).GetMethod("InspectRenderFlow", System.Reflection.BindingFlags.Instance | System.Reflection.BindingFlags.NonPublic)!
            .Invoke(view, [sprite.Id]);
        Check(!view.FindControl<StackPanel>("NodeInspector")!.GetLogicalDescendants().OfType<ComboBox>()
            .Any(combo => Avalonia.Automation.AutomationProperties.GetName(combo) == LocalizationService.Shared.Get("Gpu.BillboardTextureResource")),
            "Material-based renderer controls must not show the old billboard texture resource picker.");
        view.CloseWorkspace();
    }

    private static void VerifySpriteRendererNames()
    {
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        var node = GpuParticleEditorService.Create(graph);
        var original = GpuParticleEditorService.ReadState(node);
        var flow = original.Program.Flow.Single(item => item.Kind == FlowKind.RenderSprite);
        var before = graph.CreateSnapshot();
        var view = new GpuWorkspaceView();
        view.Open(graph, node.Id);
        typeof(GpuWorkspaceView).GetMethod("InspectRenderFlow", System.Reflection.BindingFlags.Instance | System.Reflection.BindingFlags.NonPublic)!
            .Invoke(view, [flow.Id]);
        var editor = view.FindControl<StackPanel>("NodeInspector")!.GetLogicalDescendants().OfType<TextBox>()
            .Single(box => box.Name == "GpuRendererNameEditor");
        editor.Text = "Flame Sprite";
        editor.RaiseEvent(new Avalonia.Input.KeyEventArgs { RoutedEvent = Avalonia.Input.InputElement.KeyDownEvent, Key = Avalonia.Input.Key.Enter });
        var renamed = GpuParticleEditorService.ReadState(graph.GetNode(node.Id));
        Check(renamed.RendererSettings[flow.Id].Name == "Flame Sprite" &&
            GpuCompiler.Serialize(renamed.Program) == GpuCompiler.Serialize(original.Program),
            "Renaming through the inspector must preserve flow IDs, compute kernels and renderer bindings.");
        Check(graph.GetNode(node.Id).Definition.InputPorts!.Single(port => port.Id == "proceduralMaterial").Name.Contains("Flame Sprite", StringComparison.Ordinal),
            "The outer Material pin must show the authored renderer name.");
        var after = graph.CreateSnapshot();
        Check(graph.History.Undo() && GraphSnapshot.ContentEquals(before, graph.CreateSnapshot()) &&
            graph.History.Redo() && GraphSnapshot.ContentEquals(after, graph.CreateSnapshot()), "Renderer rename must undo and redo atomically.");
        using (var stream = new MemoryStream())
        {
            new ProjectFileService().SaveAsync(stream, graph).GetAwaiter().GetResult(); stream.Position = 0;
            var loaded = ProjectDocumentReader.LoadAsync(stream).GetAwaiter().GetResult().Graph;
            Check(GraphSnapshot.ContentEquals(after, loaded), "Renderer names must survive save/load.");
        }
        try { GpuParticleEditorService.SetRendererName(graph, node.Id, flow.Id, "bad\nname"); throw new Exception("Control characters accepted."); }
        catch (ArgumentException) { }
        Check(GraphSnapshot.ContentEquals(after, graph.CreateSnapshot()), "An invalid rename must leave the graph intact.");
        GpuParticleEditorService.AddSharedRibbonToBillboard(graph, node.Id);
        var shared = GpuParticleEditorService.ReadState(graph.GetNode(node.Id));
        Check(shared.SharedSpriteRendererName == "Flame Sprite", "Adding a shared Ribbon must preserve the Sprite renderer name.");
        view.CloseWorkspace();
    }

    private static void VerifySharedGpuTopology()
    {
        var history = new UndoRedoManager();
        var graph = new GraphWorkspaceViewModel(history);
        var node = GpuParticleEditorService.Create(graph);
        GpuParticleEditorService.Apply(graph, node.Id,
            [new() { Action = "capacity", Capacity = 128 }, new() { Action = "spawn-rate", SpawnRate = 10 }]);
        var before = graph.CreateSnapshot();
        var originalFlowId = GpuParticleEditorService.ReadState(node).Program.Flow[2].Id;
        GpuParticleEditorService.AddSharedRibbonToBillboard(graph, node.Id);
        var after = graph.CreateSnapshot();
        var state = GpuParticleEditorService.ReadState(graph.GetNode(node.Id));
        var p = state.Program;
        var topology = p.SharedTopology?.Id ?? Guid.Empty;
        Check(p.Version == 3 && topology != Guid.Empty &&
            p.Flow[3].Id == originalFlowId && p.Flow[2].TopologyId == topology &&
            p.Flow[3].TopologyId == topology && p.Flow[2].RendererId != p.Flow[3].RendererId,
            "Shared GPU authoring retains the Sprite flow and distinct topology and renderer identities.");
        using var canonical = JsonDocument.Parse(GpuCompiler.CompilePrivateRibbon(p).CanonicalJson);
        using var metadata = JsonDocument.Parse(GpuCompiler.CompilePrivateRibbon(p).ExportMetadataJson(ShaderFormat.Usf));
        Check(canonical.RootElement.GetProperty("sharedTopology").GetProperty("id").GetGuid() == topology &&
            metadata.RootElement.GetProperty("version").GetInt32() == 7 &&
            !metadata.RootElement.TryGetProperty("sharedTopology", out _) &&
            metadata.RootElement.GetProperty("flow")[2].GetProperty("topologyId").GetGuid() == topology &&
            metadata.RootElement.GetProperty("flow")[3].GetProperty("topologyId").GetGuid() == topology,
            "Version 3 canonical and version 7 metadata preserve the shared topology contract.");
        var partial = p with { Flow = [p.Flow[0], p.Flow[1], p.Flow[2], p.Flow[3] with { TopologyId = null }] };
        try { GpuCompiler.CompilePrivateRibbon(partial); throw new Exception("Partial shared topology accepted."); }
        catch (GpuValidationException) { }
        Check(!GpuParticleEditorService.IsStateValue(JsonSerializer.SerializeToElement(state with { Program = partial },
            GpuParticleEditorService.Json)), "An incomplete shared GPU topology cannot be persisted.");
        Check(history.Undo() && GraphSnapshot.ContentEquals(before, graph.CreateSnapshot()) &&
            history.Redo() && GraphSnapshot.ContentEquals(after, graph.CreateSnapshot()),
            "Shared GPU authoring is one undoable edit.");
        using (var stream = new MemoryStream())
        {
            new ProjectFileService().SaveAsync(stream, graph).GetAwaiter().GetResult();
            var saved = JsonNode.Parse(stream.ToArray())!;
            Check(saved["FormatVersion"]!.GetValue<int>() >= 26, "Shared GPU topology requires project format 26.");
            saved["FormatVersion"] = 25;
            using var downgraded = new MemoryStream(System.Text.Encoding.UTF8.GetBytes(saved.ToJsonString()));
            try { ProjectDocumentReader.LoadAsync(downgraded).GetAwaiter().GetResult(); throw new Exception("Old project accepted shared topology."); }
            catch (InvalidDataException) { }
        }
        graph.PasteSnapshot(after, 400, 0);
        var copy = GpuParticleEditorService.ReadState(graph.CreateSnapshot().Nodes.Single(n => n.Id != node.Id)).Program;
        Check(copy.SharedTopology!.Id != topology && copy.Flow[2].RendererId != p.Flow[2].RendererId &&
            copy.Flow[3].RendererId != p.Flow[3].RendererId && copy.Flow[2].TopologyId == copy.SharedTopology.Id &&
            copy.Flow[3].TopologyId == copy.SharedTopology.Id, "A copied shared GPU topology remaps all identities.");

        var draftHistory = new UndoRedoManager();
        var draftGraph = new GraphWorkspaceViewModel(draftHistory);
        var draftNode = GpuParticleEditorService.Create(draftGraph);
        GpuParticleEditorService.Apply(draftGraph, draftNode.Id,
            [new() { Action = "capacity", Capacity = 128 }, new() { Action = "spawn-rate", SpawnRate = 10 }]);
        draftGraph.CreateParticleTopologyDraft(draftNode);
        draftGraph.SetParticleTopologyDraftName(draftNode, "Path");
        var draftSnapshot = draftGraph.CreateSnapshot();
        var draftId = ParticleTopology.Read(draftNode.Parameters)!.TopologyId;
        using (var stream = new MemoryStream())
        {
            new ProjectFileService().SaveAsync(stream, draftGraph).GetAwaiter().GetResult();
            var saved = JsonNode.Parse(stream.ToArray())!;
            Check(saved["FormatVersion"]!.GetValue<int>() >= 26, "GPU topology drafts must use the identified topology format.");
            stream.Position = 0;
            Check(GraphSnapshot.ContentEquals(draftSnapshot,
                ProjectDocumentReader.LoadAsync(stream).GetAwaiter().GetResult().Graph),
                "GPU topology draft identity survives save and load.");
        }
        try { ParticleTopology.RejectUnsupported(draftSnapshot); throw new Exception("Draft was exported."); }
        catch (InvalidDataException) { }
        var cloneHistory = new UndoRedoManager();
        var cloneGraph = new GraphWorkspaceViewModel(cloneHistory);
        cloneGraph.PasteSnapshot(draftSnapshot, 0, 0);
        var copiedDraft = ParticleTopology.Read(cloneGraph.CreateSnapshot().Nodes.Single().Parameters)!;
        Check(copiedDraft.TopologyId != Guid.Empty && copiedDraft.TopologyId != draftId &&
            copiedDraft.TopologyName == "Path", "Copying a GPU topology draft must create a new identity and retain its name.");
        GpuParticleEditorService.AddSharedRibbonToBillboard(draftGraph, draftNode.Id);
        var attached = GpuParticleEditorService.ReadState(draftNode).Program;
        Check(attached.SharedTopology is { Name: "Path" } && attached.SharedTopology.Id == draftId &&
            ParticleTopology.Read(draftNode.Parameters) is null, "Attaching GPU consumers must promote the same draft identity.");
        Check(draftHistory.Undo() && GraphSnapshot.ContentEquals(draftSnapshot, draftGraph.CreateSnapshot()) &&
            draftHistory.Redo(), "GPU topology promotion must be one undoable edit.");
        draftNode = draftGraph.GetNode(draftNode.Id);
        GpuParticleEditorService.RemoveSharedRibbonSprite(draftGraph, draftNode.Id);
        Check(ParticleTopology.Read(draftNode.Parameters)?.TopologyId == draftId,
            "Removing a GPU consumer must retain the topology as an unexportable draft.");
        GpuParticleEditorService.AddSharedRibbonSprite(draftGraph, draftNode.Id);
        Check(GpuParticleEditorService.ReadState(draftNode).Program.SharedTopology?.Id == draftId,
            "Reattaching the GPU Sprite must retain the topology identity.");
    }

    private static void VerifyGpuRibbonDiagnostic()
    {
        var history = new UndoRedoManager();
        var graph = new GraphWorkspaceViewModel(history);
        var node = GpuParticleEditorService.Create(graph);
        GpuParticleEditorService.Apply(graph, node.Id, [new() { Action = "capacity", Capacity = 128 }]);
        var untouched = graph.CreateSnapshot();
        try { GpuParticleEditorService.EnableRibbonDiagnostic(graph, node.Id); throw new Exception("Missing explicit rate accepted."); }
        catch (InvalidDataException) { }
        Check(GraphSnapshot.ContentEquals(untouched, graph.CreateSnapshot()),
            "Rejected diagnostic creation does not change the graph.");
        GpuParticleEditorService.Apply(graph, node.Id,
            [new() { Action = "spawn-rate", SpawnRate = 10 }]);
        var before = graph.CreateSnapshot();
        GpuParticleEditorService.EnableRibbonDiagnostic(graph, node.Id);
        var enabled = graph.CreateSnapshot();
        var program = GpuParticleEditorService.ReadState(graph.GetNode(node.Id)).Program;
        var rendererId = program.Flow[2].RendererId;
        Check(program.Version == 2 && rendererId is not null &&
            program.Flow[2].Kind == FlowKind.RenderRibbon && program.Resources.Count == 0,
            "The explicit GPU diagnostic retains a saved renderer identity without material resources.");
        Check(history.Undo() && GraphSnapshot.ContentEquals(before, graph.CreateSnapshot()) &&
            history.Redo() && GraphSnapshot.ContentEquals(enabled, graph.CreateSnapshot()),
            "GPU diagnostic creation is one undoable edit.");
        GpuParticleEditorService.SetRibbonRendererName(graph, node.Id, "Ribbon A");
        var named = graph.CreateSnapshot();
        Check(GpuParticleEditorService.ReadState(graph.GetNode(node.Id)).RibbonRendererName == "Ribbon A" &&
            GpuParticleEditorService.ReadState(graph.GetNode(node.Id)).Program.Flow[2].RendererId == rendererId &&
            history.Undo() && GraphSnapshot.ContentEquals(enabled, graph.CreateSnapshot()) &&
            history.Redo() && GraphSnapshot.ContentEquals(named, graph.CreateSnapshot()),
            "Renderer display names persist and undo independently of the stable renderer identity.");
        try { GpuCompiler.Compile(program); throw new Exception("Normal GPU compilation accepted diagnostic source."); }
        catch (GpuValidationException) { }
        var project = new EngineProjectIdentity("Unreal", Guid.NewGuid());
        Check(ExperimentalGpuRibbonDiagnostic.ValidateGraphProfile(enabled, node.Id).Program.Version == 2,
            "The GPU diagnostic preflight accepts the same root graph as its writer.");
        try { ExperimentalGpuRibbonDiagnostic.ValidateGraphProfile(enabled with { Nodes = [] }, node.Id); throw new Exception("Invalid diagnostic graph passed preflight."); }
        catch (InvalidDataException) { }
        var (bytes, manifest) = ExperimentalGpuRibbonDiagnostic.Compile(enabled, project, node.Id);
        Check(bytes.AsSpan(0, 4).SequenceEqual("LFXP"u8) &&
            BinaryPrimitives.ReadUInt16LittleEndian(bytes.AsSpan(4, 2)) == 8 &&
            BinaryPrimitives.ReadUInt16LittleEndian(bytes.AsSpan(6, 2)) == 24 &&
            BinaryPrimitives.ReadInt64LittleEndian(bytes.AsSpan(8, 8)) == bytes.Length &&
            BinaryPrimitives.ReadUInt32LittleEndian(bytes.AsSpan(16, 4)) == 1 &&
            BinaryPrimitives.ReadUInt32LittleEndian(bytes.AsSpan(20, 4)) == 0 &&
            BinaryPrimitives.ReadUInt32LittleEndian(bytes.AsSpan(24, 4)) == bytes.Length - 28,
            "GPU diagnostic uses the versioned LFXP envelope.");
        using var payload = JsonDocument.Parse(bytes.AsMemory(28));
        using var companion = JsonDocument.Parse(manifest);
        var descriptor = payload.RootElement.GetProperty("descriptor");
        var source = payload.RootElement.GetProperty("program");
        Check(payload.RootElement.GetProperty("format").GetString() == "LFGD-PIE" &&
            payload.RootElement.EnumerateObject().Count() == 4 &&
            descriptor.EnumerateObject().Count() == 18 &&
            source.EnumerateObject().Count() == 7 &&
            companion.RootElement.EnumerateObject().Count() == 7 &&
            descriptor.GetProperty("rendererId").GetGuid() == rendererId &&
            descriptor.GetProperty("diagnosticContract").GetString() == ExperimentalGpuRibbonDiagnostic.Contract &&
            !descriptor.TryGetProperty("materialResourceId", out _) &&
            !source.TryGetProperty("rendererBindings", out _) &&
            source.GetProperty("registerKernels").GetArrayLength() == 2 &&
            companion.RootElement.GetProperty("packageSha256").GetString() == Convert.ToHexString(SHA256.HashData(bytes)).ToLowerInvariant() &&
            companion.RootElement.GetProperty("diagnosticContract").GetString() == ExperimentalGpuRibbonDiagnostic.Contract,
            "GPU PIE source, renderer and exact package hash are separated from material delivery.");
        try { ExperimentalGpuRibbonDiagnostic.Compile(enabled, new("Unity", project.ProjectId), node.Id); throw new Exception("Wrong engine accepted."); }
        catch (InvalidDataException) { }
        try { ExperimentalGpuRibbonDiagnostic.Compile(enabled with { Nodes = [] }, project, node.Id); throw new Exception("Wrong root accepted."); }
        catch (InvalidDataException) { }
        GpuParticleEditorService.SetRibbonMode(graph, node.Id, "Cross");
        var cross = graph.CreateSnapshot();
        var crossState = GpuParticleEditorService.ReadState(graph.GetNode(node.Id));
        Check(crossState.RibbonMode == "Cross" && crossState.Program.Flow[2].RendererId == rendererId &&
            GpuParticleEditorService.ContainsCrossRibbonSource(cross),
            "GPU Cross preserves the renderer identity and records explicit mode.");
        var (crossBytes, crossManifest) = ExperimentalGpuRibbonDiagnostic.Compile(cross, project, node.Id);
        using var crossPayload = JsonDocument.Parse(crossBytes.AsMemory(28));
        using var crossCompanion = JsonDocument.Parse(crossManifest);
        Check(BinaryPrimitives.ReadUInt16LittleEndian(crossBytes.AsSpan(4, 2)) == 10 &&
            crossPayload.RootElement.GetProperty("descriptor").GetProperty("mode").GetString() == "Cross" &&
            crossPayload.RootElement.GetProperty("program").GetProperty("canonicalJson").GetString() ==
                source.GetProperty("canonicalJson").GetString() &&
            crossCompanion.RootElement.GetProperty("packageSha256").GetString() ==
                Convert.ToHexString(SHA256.HashData(crossBytes)).ToLowerInvariant(),
            "GPU Cross PIE uses v10 without modifying the canonical Single source.");
        Check(history.Undo() && GraphSnapshot.ContentEquals(named, graph.CreateSnapshot()) &&
            history.Redo() && GraphSnapshot.ContentEquals(cross, graph.CreateSnapshot()),
            "GPU Ribbon mode is one undoable edit.");
        using (var stream = new MemoryStream())
        {
            new ProjectFileService().SaveAsync(stream, graph).GetAwaiter().GetResult();
            stream.Position = 0;
            var document = JsonNode.Parse(stream)!;
            Check(document["FormatVersion"]!.GetValue<int>() >= 18, "GPU Cross requires project format 18.");
            document["FormatVersion"] = 17;
            using var downgraded = new MemoryStream(System.Text.Encoding.UTF8.GetBytes(document.ToJsonString()));
            try { ProjectDocumentReader.LoadAsync(downgraded).GetAwaiter().GetResult(); throw new Exception("Old project accepted GPU Cross."); }
            catch (InvalidDataException) { }
        }
        GpuParticleEditorService.SetRibbonMode(graph, node.Id, "Single");
        var profile = new GpuRibbonWidthProfile(0, [
            new(0, 0, 0, 2, 1.0 / 3.0 + 5e-10, 0.4, 2),
            new(1, 3, -1, 0, 0.6, 0.3, 1)
        ]);
        var wave = new GpuRibbonWidthWave(1, 2, -10, 1);
        GpuParticleEditorService.SetRibbonWidthProfile(graph, node.Id, profile, wave);
        var profiled = graph.CreateSnapshot();
        var (profileBytes, profileManifest) = ExperimentalGpuRibbonDiagnostic.Compile(profiled, project, node.Id);
        using (var data = JsonDocument.Parse(profileBytes.AsMemory(28)))
        using (var companionData = JsonDocument.Parse(profileManifest))
        {
            var desc = data.RootElement.GetProperty("descriptor");
            Check(BinaryPrimitives.ReadUInt16LittleEndian(profileBytes.AsSpan(4, 2)) == 12 &&
                desc.EnumerateObject().Count() == 20 && desc.GetProperty("mode").GetString() == "Single" &&
                desc.GetProperty("widthProfile").GetProperty("widthScale").GetDouble() == 0 &&
                desc.GetProperty("widthProfile").GetProperty("keys")[0].GetProperty("inWeight").GetDouble() == profile.Keys[0].InWeight &&
                desc.GetProperty("widthWave").GetProperty("cyclesPerSecond").GetDouble() == -10 &&
                data.RootElement.GetProperty("program").GetProperty("canonicalJson").GetString() == source.GetProperty("canonicalJson").GetString() &&
                companionData.RootElement.GetProperty("packageSha256").GetString() == Convert.ToHexString(SHA256.HashData(profileBytes)).ToLowerInvariant(),
                "GPU v12 preserves exact profile/wave and canonical program.");
        }
        Check(history.Undo() && !GpuParticleEditorService.ContainsRibbonWidthProfile(graph.CreateSnapshot()) &&
            history.Redo() && GraphSnapshot.ContentEquals(profiled, graph.CreateSnapshot()),
            "GPU width and wave are one undoable edit.");
        using (var stream = new MemoryStream())
        {
            new ProjectFileService().SaveAsync(stream, graph).GetAwaiter().GetResult();
            stream.Position = 0;
            var document = JsonNode.Parse(stream)!;
            Check(document["FormatVersion"]!.GetValue<int>() >= 20, "GPU width requires project format 20.");
            document["FormatVersion"] = 19;
            using var downgraded = new MemoryStream(System.Text.Encoding.UTF8.GetBytes(document.ToJsonString()));
            try { ProjectDocumentReader.LoadAsync(downgraded).GetAwaiter().GetResult(); throw new Exception("Old project accepted GPU profile."); }
            catch (InvalidDataException) { }
        }
        try { GroupAssetLibrary.SerializeAsset(new(10, Guid.NewGuid(), "width", 1, false, profiled)); throw new Exception("Old group accepted GPU profile."); }
        catch (InvalidDataException) { }
        _ = GroupAssetLibrary.SerializeAsset(new(11, Guid.NewGuid(), "width", 1, false, profiled));
        static void RejectWidth(Action action)
        {
            try { action(); throw new Exception("Invalid GPU profile accepted."); }
            catch (InvalidDataException) { }
        }
        RejectWidth(() => GpuParticleEditorService.SetRibbonWidthProfile(graph, node.Id,
            profile with { Keys = [] }, wave));
        RejectWidth(() => GpuParticleEditorService.SetRibbonWidthProfile(graph, node.Id,
            profile with { Keys = [profile.Keys[0], profile.Keys[1] with { Distance = 1e-50 }] }, wave));
        RejectWidth(() => GpuParticleEditorService.SetRibbonWidthProfile(graph, node.Id,
            profile with { Keys = [profile.Keys[0], profile.Keys[1] with { Distance = 1e-40 }] }, wave));
        RejectWidth(() => GpuParticleEditorService.SetRibbonWidthProfile(graph, node.Id,
            profile with { Keys = [profile.Keys[0] with { Distance = 0.5 }, profile.Keys[1] with { Distance = 0.5 + 1e-10 }] }, wave));
        RejectWidth(() => GpuParticleEditorService.SetRibbonWidthProfile(graph, node.Id, profile, wave with { Amplitude = 1.1 }));
        var provider = new ActiveGraphProvider(graph);
        var mcpWave = JsonSerializer.SerializeToElement(new { amplitude = 0.25, distanceCycles = 1, cyclesPerSecond = -2, phaseCycles = 0 });
        var mcpTask = GpuParticleMcpTools.SetRibbonWidthProfile(provider, node.Id.ToString("D"), null, mcpWave);
        Wait(mcpTask);
        _ = mcpTask.GetAwaiter().GetResult();
        var mcpState = GpuParticleEditorService.ReadState(graph.GetNode(node.Id));
        Check(mcpState.RibbonWidthProfile?.Keys.Count == 1 && mcpState.RibbonWidthProfile.Keys[0].Value == 1 &&
            mcpState.RibbonWidthWave?.CyclesPerSecond == -2,
            "GPU wave-only MCP edits explicitly create an identity curve.");
        GpuParticleEditorService.SetRibbonWidthProfile(graph, node.Id, profile, null);
        var (staticProfileBytes, _) = ExperimentalGpuRibbonDiagnostic.Compile(graph.CreateSnapshot(), project, node.Id);
        using (var staticPayload = JsonDocument.Parse(staticProfileBytes.AsMemory(28)))
            Check(staticPayload.RootElement.GetProperty("descriptor").GetProperty("widthWave").ValueKind == JsonValueKind.Null,
                "GPU width-only descriptor explicitly carries a null wave.");
        GpuParticleEditorService.SetRibbonWidthProfile(graph, node.Id, null, null);
        var (legacyAfterWidth, _) = ExperimentalGpuRibbonDiagnostic.Compile(graph.CreateSnapshot(), project, node.Id);
        Check(legacyAfterWidth.AsSpan().SequenceEqual(bytes), "Removing GPU width profile restores exact legacy v8 bytes.");
        try { GroupAssetLibrary.SerializeAsset(new(8, Guid.NewGuid(), "cross", 1, false, cross)); throw new Exception("Old group accepted GPU Cross."); }
        catch (InvalidDataException) { }
        _ = GroupAssetLibrary.SerializeAsset(new(9, Guid.NewGuid(), "cross", 1, false, cross));
        GpuParticleEditorService.SetRibbonMode(graph, node.Id, "Single");
        var (singleAgain, _) = ExperimentalGpuRibbonDiagnostic.Compile(graph.CreateSnapshot(), project, node.Id);
        Check(singleAgain.AsSpan().SequenceEqual(bytes), "Returning to Single preserves its exact v8 delivery.");
        using (var stream = new MemoryStream())
        {
            new ProjectFileService().SaveAsync(stream, graph).GetAwaiter().GetResult();
            stream.Position = 0;
            var document = JsonNode.Parse(stream)!;
            Check(document["FormatVersion"]!.GetValue<int>() >= 20,
                "GPU width in history still requires project format 20.");
            document["FormatVersion"] = 19;
            using var downgraded = new MemoryStream(System.Text.Encoding.UTF8.GetBytes(document.ToJsonString()));
            try { ProjectDocumentReader.LoadAsync(downgraded).GetAwaiter().GetResult(); throw new Exception("Old project accepted GPU width history."); }
            catch (InvalidDataException) { }
        }
    }

    private static void VerifyGpuRibbonTrail()
    {
        var oversizedGraph = new GraphWorkspaceViewModel(new UndoRedoManager());
        var oversizedNode = GpuParticleEditorService.Create(oversizedGraph);
        GpuParticleEditorService.Apply(oversizedGraph, oversizedNode.Id,
            [new() { Action = "capacity", Capacity = 128 }, new() { Action = "spawn-rate", SpawnRate = 10 }]);
        GpuParticleEditorService.EnableRibbonDiagnostic(oversizedGraph, oversizedNode.Id);
        GpuParticleEditorService.Apply(oversizedGraph, oversizedNode.Id,
            [new() { Action = "capacity", Capacity = 1_000_001 }]);
        oversizedGraph.SelectNode(oversizedNode);
        using (var oversizedPane = new NodePropertiesPaneViewModel(new ActiveGraphProvider(oversizedGraph)))
            Check(oversizedPane.ShowGpuTrailCapacityWarning && !oversizedPane.CanChangeGpuRibbonTrail,
                "The inspector explains why a capacity above 1,000,000 cannot become a Trail.");

        var history = new UndoRedoManager();
        var graph = new GraphWorkspaceViewModel(history);
        var node = GpuParticleEditorService.Create(graph);
        GpuParticleEditorService.Apply(graph, node.Id,
            [new() { Action = "capacity", Capacity = 64 }, new() { Action = "spawn-rate", SpawnRate = 10 }]);
        GpuParticleEditorService.EnableRibbonDiagnostic(graph, node.Id);
        var chain = graph.CreateSnapshot();
        var project = new EngineProjectIdentity("Unreal", Guid.NewGuid());
        var (oldBytes, _) = ExperimentalGpuRibbonDiagnostic.Compile(chain, project, node.Id);
        var provider = new ActiveGraphProvider(graph);
        graph.SelectNode(node);
        using var pane = new NodePropertiesPaneViewModel(provider);
        Check(pane.CanChangeGpuRibbonTrail && !pane.HasGpuRibbonTrail && pane.GpuTrailCapacity == "64" &&
            !pane.ShowRibbonDiagnosticAction && !pane.ShowRibbonDiagnosticLocked,
            "The GPU inspector offers Trail at the current capacity without a stale enable or lock action.");
        Complete(GpuParticleMcpTools.SetRibbonTrail(provider, node.Id.ToString("D"), true, 64, 8, 0.0001));
        var trail = graph.CreateSnapshot();
        Check(pane.HasGpuRibbonTrail && pane.GpuTrailMaxPoints == "8",
            "GPU Inspector follows Trail changes made through MCP.");
        Check(history.Undo() && GraphSnapshot.ContentEquals(chain, graph.CreateSnapshot()) &&
            history.Redo() && GraphSnapshot.ContentEquals(trail, graph.CreateSnapshot()),
            "GPU Trail enable is one undoable edit.");
        node = graph.GetNode(node.Id);
        var state = GpuParticleEditorService.ReadState(graph.GetNode(node.Id));
        Check(state.RibbonTrail == new GpuRibbonTrailSettings(64, 8, 0.0001),
            "GPU Trail preserves exact minimum-distance double.");
        var stateJson = JsonSerializer.SerializeToNode(state, GpuParticleEditorService.Json)!.AsObject();
        stateJson["ribbonTrail"]!["extra"] = 1;
        using (var malformed = JsonDocument.Parse(stateJson.ToJsonString()))
            Check(!GpuParticleEditorService.IsStateValue(malformed.RootElement), "Unknown Trail settings are rejected.");
        var (bytes, manifest) = ExperimentalGpuRibbonDiagnostic.Compile(trail, project, node.Id);
        using (var payload = JsonDocument.Parse(bytes.AsMemory(28)))
        using (var companion = JsonDocument.Parse(manifest))
        {
            var descriptor = payload.RootElement.GetProperty("descriptor");
            Check(BinaryPrimitives.ReadUInt16LittleEndian(bytes.AsSpan(4, 2)) == 14 &&
                payload.RootElement.EnumerateObject().Count() == 4 && descriptor.EnumerateObject().Count() == 21 &&
                descriptor.GetProperty("policy").GetString() == "gpu-particle-trail-root-spawn-update-v1" &&
                descriptor.GetProperty("widthProfile").ValueKind == JsonValueKind.Null &&
                descriptor.GetProperty("widthWave").ValueKind == JsonValueKind.Null &&
                descriptor.GetProperty("trail").EnumerateObject().Count() == 3 &&
                descriptor.GetProperty("trail").GetProperty("minDistance").GetDouble() == 0.0001 &&
                payload.RootElement.GetProperty("program").EnumerateObject().Count() == 7 &&
                companion.RootElement.EnumerateObject().Count() == 7 &&
                companion.RootElement.GetProperty("packageSha256").GetString() == Convert.ToHexString(SHA256.HashData(bytes)).ToLowerInvariant(),
                "GPU Trail v14 uses exact purpose, settings and full-carrier hash without an implicit profile.");
        }
        try { GpuParticleEditorService.SetRibbonTrail(graph, node.Id, new(63, 8, 0.1)); throw new Exception("Mismatched Trail accepted."); }
        catch (InvalidDataException) { }
        try { GpuParticleEditorService.SetRibbonTrail(graph, node.Id, new(64, 1, 0.1)); throw new Exception("Invalid Trail point limit accepted."); }
        catch (InvalidDataException) { }
        try { GpuParticleEditorService.SetRibbonTrail(graph, node.Id, new(64, 8, 0.000099)); throw new Exception("Invalid Trail distance accepted."); }
        catch (InvalidDataException) { }
        try { GpuParticleEditorService.Apply(graph, node.Id, [new() { Action = "capacity", Capacity = 32 }]); throw new Exception("Capacity silently changed Trail."); }
        catch (InvalidOperationException) { }
        Check(GraphSnapshot.ContentEquals(trail, graph.CreateSnapshot()), "Invalid GPU Trail edits are atomic.");
        try { GpuParticleEditorService.Export(state, "json"); throw new Exception("Ordinary export accepted GPU Trail."); }
        catch (InvalidDataException) { }
        try { ExperimentalGpuRibbonDiagnostic.Compile(trail, new("Unity", project.ProjectId), node.Id); throw new Exception("Unity accepted Unreal GPU Trail."); }
        catch (InvalidDataException) { }
        graph.SetNodeLocked(node, true);
        try { GpuParticleEditorService.SetRibbonTrail(graph, node.Id, null); throw new Exception("Locked Trail changed."); }
        catch (InvalidOperationException) { }
        graph.SetNodeLocked(node, false);
        GpuParticleEditorService.SetRibbonMode(graph, node.Id, "Cross");
        GpuParticleEditorService.SetRibbonWidthProfile(graph, node.Id, GpuRibbonWidthProfile.Identity(), new(0.5, 1, 1, 0));
        Check(GpuParticleEditorService.ReadState(graph.GetNode(node.Id)).RibbonTrail == state.RibbonTrail,
            "Mode and width edits preserve per-particle Trail.");
        var (waveBytes, _) = ExperimentalGpuRibbonDiagnostic.Compile(graph.CreateSnapshot(), project, node.Id);
        using (var wavePayload = JsonDocument.Parse(waveBytes.AsMemory(28)))
        {
            var desc = wavePayload.RootElement.GetProperty("descriptor");
            Check(desc.GetProperty("mode").GetString() == "Cross" &&
                desc.GetProperty("widthProfile").ValueKind == JsonValueKind.Object &&
                desc.GetProperty("widthWave").ValueKind == JsonValueKind.Object,
                "GPU Trail diagnostic preserves explicit profile, wave and Cross.");
        }
        using (var stream = new MemoryStream())
        {
            new ProjectFileService().SaveAsync(stream, graph).GetAwaiter().GetResult();
            stream.Position = 0;
            var document = JsonNode.Parse(stream)!;
            Check(document["FormatVersion"]!.GetValue<int>() >= 23, "GPU Trail requires project format 23.");
            document["FormatVersion"] = 22;
            using var downgraded = new MemoryStream(System.Text.Encoding.UTF8.GetBytes(document.ToJsonString()));
            try { ProjectDocumentReader.LoadAsync(downgraded).GetAwaiter().GetResult(); throw new Exception("Old project accepted GPU Trail."); }
            catch (InvalidDataException) { }
        }
        try { GroupAssetLibrary.SerializeAsset(new(13, Guid.NewGuid(), "Trail", 1, false, trail)); throw new Exception("Old group accepted GPU Trail."); }
        catch (InvalidDataException) { }
        _ = GroupAssetLibrary.SerializeAsset(new(14, Guid.NewGuid(), "Trail", 1, false, trail));
        GpuParticleEditorService.SetRibbonWidthProfile(graph, node.Id, null, null);
        GpuParticleEditorService.SetRibbonMode(graph, node.Id, "Single");
        GpuParticleEditorService.SetRibbonTrail(graph, node.Id, null);
        var (chainAgain, _) = ExperimentalGpuRibbonDiagnostic.Compile(graph.CreateSnapshot(), project, node.Id);
        Check(chainAgain.AsSpan().SequenceEqual(oldBytes), "Explicit Chain restores exact legacy bytes.");
        using var historyStream = new MemoryStream();
        new ProjectFileService().SaveAsync(historyStream, graph).GetAwaiter().GetResult();
        historyStream.Position = 0;
        using var historyDocument = JsonDocument.Parse(historyStream);
        Check(historyDocument.RootElement.GetProperty("FormatVersion").GetInt32() >= 23,
            "GPU Trail in history still requires project format 23.");
    }

    public static void Run()
    {
        Fluid2DAuthoringTests.Run();
        VerifyFlowVisualization();
        VerifyPrivateRibbonIdentity();
        VerifySharedGpuTopology();
        VerifyRibbonAddFromDefaultEmitter();
        VerifySpriteRendererNames();
        VerifyGpuRibbonDiagnostic();
        VerifyGpuRibbonTrail();
        using (var cpuCapabilities = JsonDocument.Parse(LiberaFxMcpTools.ParticleCapabilities()))
        using (var gpuCapabilities = JsonDocument.Parse(GpuParticleMcpTools.Describe()))
        {
            var cpuTrail = cpuCapabilities.RootElement.GetProperty("trailChain");
            var gpuTrail = gpuCapabilities.RootElement.GetProperty("trailChain");
            foreach (var field in new[] { "authoring", "compilation", "playback" })
                Check(!cpuTrail.GetProperty(field).GetBoolean() && !gpuTrail.GetProperty(field).GetBoolean(),
                    "MCP must not claim unsupported CPU or GPU Trail/Chain " + field);
            Check(!GraphNodeDefinition.Core.Any(definition => definition.IsCpuRenderer &&
                    new[] { "Ribbon", "Trail", "Chain" }.Any(name =>
                        definition.TypeName.Contains(name, StringComparison.OrdinalIgnoreCase))) &&
                gpuCapabilities.RootElement.GetProperty("flowKinds").EnumerateArray().All(kind =>
                    kind.GetString() is not ("RenderRibbon" or "RenderTrail" or "RenderChain")),
                "Unsupported Trail/Chain renderers must not be offered as authoring kinds");
        }
        var history = new UndoRedoManager();
        var graph = new GraphWorkspaceViewModel(history);
        var container = GpuParticleEditorService.Create(graph);
        VerifyDefaultLayout(container);
        Check(container.Parameters?.Any(p => p.Id == "gpuState") == true, "Creation persists actual IR, not transient registry/default");
        var other = GpuParticleEditorService.Create(graph, 400, 80);
        var notified = new HashSet<Guid>();
        graph.GpuProgramChanged += (_, id) => notified.Add(id);
        var otherBefore = JsonSerializer.Serialize(GpuParticleEditorService.ReadState(other), GpuParticleEditorService.Json);
        using var vm = new GpuWorkspaceViewModel(graph, container.Id);
        Check(vm.Kernel is null && vm.State.Program.Flow.Count == 3, "GPU flow starter");
        var render = vm.State.Program.Flow.Single(f => f.Kind == FlowKind.RenderSprite);
        Check(vm.State.ResourceAssetPaths[render.Resource!] == "builtin:white" &&
            vm.State.RendererSettings[render.Id].SizeScale == 1, "New GPU starter uses canonical metres and binds a builtin billboard");
        var spawn = vm.State.Program.Flow.Single(flow => flow.Kind == FlowKind.Spawn);
        Check(spawn.SpawnShape?.Kind == GpuSpawnShapeKind.Point,
            "New GPU Spawn explicitly exposes Point independently of the billboard renderer");
        var selectedShape = new GpuSpawnShapeSettings
        {
            Kind = GpuSpawnShapeKind.Sphere,
            Radius = 2.5
        };
        vm.Edit(new() { Action = "flow-update", Flow = spawn with { SpawnShape = selectedShape } });
        Check(vm.TryCompile(out var shapedProgram) && shapedProgram!.RegisterKernels
                .Single(kernel => kernel.Stage == KernelStage.Spawn).Instructions
                .Any(instruction => instruction.Opcode == GpuInstructionOpcode.Random) &&
            shapedProgram.EmitUnityCompute().Text.Contains("LibraGpuRandom(") &&
            shapedProgram.EmitUsf().Text.Contains("LibraGpuRandom(") &&
            shapedProgram.EmitHlslInclude().Text.Contains("LibraGpuRandom("),
            "Authored GPU shape compiles to existing Random/math operations in every exported shader format");
        var shapeJson = GpuParticleEditorService.Export(vm.State, "json");
        var shapeShaders = new[] { "usf", "hlsl", "compute" }
            .Select(format => GpuParticleEditorService.Export(vm.State, format)).ToArray();
        Check(GpuCompiler.Parse(shapeJson).Flow.Single(flow => flow.Kind == FlowKind.Spawn)
                .SpawnShape is { Kind: GpuSpawnShapeKind.Sphere, Radius: 2.5 } &&
            shapeShaders.All(source => source.Contains("LibraGpuRandom(") && source.Contains("LibraGpuPow(")),
            "GPU workspace preserves authored shape in JSON and lowers it through every source export");
        var authoredShapeSnapshot = graph.CreateSnapshot();
        var loadedShapeGraph = new GraphWorkspaceViewModel(new UndoRedoManager());
        loadedShapeGraph.InitializeFromSnapshot(JsonSerializer.Deserialize<GraphSnapshot>(
            JsonSerializer.Serialize(authoredShapeSnapshot))!);
        Check(GpuParticleEditorService.ReadProgram(loadedShapeGraph.GetNode(container.Id)).Flow
                .Single(flow => flow.Kind == FlowKind.Spawn).SpawnShape is
                { Kind: GpuSpawnShapeKind.Sphere, Radius: 2.5, HalfExtents: [1, 1, 1] },
            "GPU Spawn shape survives graph snapshot save/load");
        history.Undo();
        Check(vm.State.Program.Flow.Single(flow => flow.Kind == FlowKind.Spawn).SpawnShape?.Kind == GpuSpawnShapeKind.Point,
            "Undo restores the prior GPU Spawn shape");
        history.Redo();
        Check(vm.State.Program.Flow.Single(flow => flow.Kind == FlowKind.Spawn).SpawnShape is
                { Kind: GpuSpawnShapeKind.Sphere, Radius: 2.5, HalfExtents: [1, 1, 1] },
            "Redo restores the authored GPU Spawn shape and parameters");
        history.Undo();
        vm.Edit(new() { Action = "renderer", NodeId = render.Id, Material = "builtin:unlit-additive", SizeScale = 120 });
        var rendererDelivery = GpuProgramDeliveryService.Create(new([graph.CreateSnapshot().Nodes.Single(n => n.Id == container.Id)], []), 76).Single();
        Check(rendererDelivery.RendererBindingsVersion == 5 &&
            rendererDelivery.RendererBindings.Single() is { Renderer: "builtin:sprite", Material: "builtin:unlit-additive", SizeScale: 120,
                RenderGraph: { Stride: 15, Outputs.Count: 5 } },
            "Authored GPU material and draw size reach live/export renderer bindings with the compiled Render Graph");
        GpuRenderGraphChecks(graph, container.Id, render.Id);
        history.Undo();
        Check(vm.State.RendererSettings[render.Id] == new GpuRendererSettings(SizeScale: 1),
            "GPU renderer configuration is undoable");
        GpuParticleEditorService.AssignBillboardTexture(graph, graph.GetNode(container.Id),
            new EngineAsset("/Game/Textures/T_Test.T_Test", "T_Test", "texture", "Unreal"));
        Check(vm.State.ResourceAssetPaths[render.Resource!] == "/Game/Textures/T_Test.T_Test",
            "Content texture assignment updates GPU billboard binding");
        history.Undo();
        Check(vm.State.ResourceAssetPaths[render.Resource!] == "builtin:white", "Undo restores the prior GPU texture");
        vm.Edit(new() { Action = "flow-remove", NodeId = render.Id });
        vm.AddFlow(FlowKind.RenderSprite);
        Check(vm.TryCompile(out _), "Removed billboard can be re-added with valid texture binding");
        GpuSpriteAnimationRendererChecks(graph, vm, container.Id);
        var kernel = vm.State.Program.Kernels.Single(k => k.Stage == KernelStage.Update);
        vm.EnterKernel(kernel.Id);
        var value = vm.Add(GpuOp.Constant, GpuType.Float);
        var math = vm.Add(GpuOp.Add, GpuType.Float);
        vm.Edit(
            new() { Action = "update", KernelId = kernel.Id, Node = value with { Value = [17] } },
            new() { Action = "connect", KernelId = kernel.Id, NodeId = math.Id, Input = 0, SourceId = value.Id },
            new() { Action = "connect", KernelId = kernel.Id, NodeId = math.Id, Input = 1, SourceId = value.Id },
            new() { Action = "move", KernelId = kernel.Id, NodeId = math.Id, Position = new(450, 330) },
            new() { Action = "write", KernelId = kernel.Id, Write = new("test_age", "Age", math.Id) });
        Check(vm.TryCompile(out var compiled) && compiled!.EmitUsf().Text.Contains("17.0"), "Graph edit reflected in source");
        Check(notified.SetEquals([container.Id]), "Program change events isolate containers");
        Check(!compiled!.RuntimeExecuted && compiled.Purpose == CompilationPurpose.SourceExport, "Offline source-only status");
        var delivery = GpuProgramDeliveryService.Create(new GraphSnapshot([graph.CreateSnapshot().Nodes.Single(n => n.Id == container.Id)], []), 77).Single();
        Check(delivery.NodeId == container.Id && delivery.ProgramSequence == 77 &&
            delivery.Metadata.ContentHash == compiled.ContentHash &&
            delivery.Metadata.SourceHash == compiled.EmitUsf().ContentHash && delivery.RegisterKernels.Count == 2 &&
            delivery.ShaderSource.Contains("17.0"), "Backend delivery matches edited source, IR/hash and sequence");
        Check(vm.Palette.All(p => Enum.IsDefined(p.Op)) && !GpuParticleMcpTools.Describe().Contains("\"Signal\""), "GPU-only palette");
        var emitted = GpuDsl.Emit(vm.Kernel!);
        vm.Edit(new() { Action = "text", KernelId = kernel.Id, Text = emitted.Text });
        Check(vm.Kernel!.Nodes.Any(n => n.Id == math.Id), "Generated text preserves mapped IR IDs");
        var beforeBad = GpuCompiler.Serialize(vm.State.Program);
        vm.Edit(new() { Action = "text", KernelId = kernel.Id, Text = "@Position = float3(;" });
        Check(GpuCompiler.Serialize(vm.State.Program) == beforeBad && vm.State.Drafts.ContainsKey(kernel.Id), "Invalid text retains original IR");
        Check(!vm.TryCompile(out _) && vm.Diagnostics.Any(d => d.Span is not null), "Text span diagnostics/export blocked");
        var snapshot = graph.CreateSnapshot();
        GraphValidator.Validate(snapshot);
        var serialized = JsonSerializer.Serialize(snapshot);
        var loaded = new GraphWorkspaceViewModel(new UndoRedoManager());
        loaded.InitializeFromSnapshot(JsonSerializer.Deserialize<GraphSnapshot>(serialized)!);
        var loadedState = GpuParticleEditorService.ReadState(loaded.GetNode(container.Id));
        Check(loadedState.Drafts[kernel.Id].Text == "@Position = float3(;" &&
            loadedState.Positions[GpuParticleEditorService.Key(kernel.Id, math.Id)] == new GpuPosition(450, 330), "Save/load IDs, layout, invalid text");
        history.Undo();
        Check(!GpuParticleEditorService.ReadState(graph.GetNode(container.Id)).Drafts.ContainsKey(kernel.Id), "Undo restores text and IR");
        history.Redo();
        Check(GpuParticleEditorService.ReadState(graph.GetNode(container.Id)).Drafts.ContainsKey(kernel.Id), "Redo restores invalid text");
        var atomicBefore = graph.CreateSnapshot();
        try
        {
            GpuParticleEditorService.Apply(graph, container.Id,
                [new() { Action = "capacity", Capacity = 8000 }, new() { Action = "unknown" }]);
            throw new Exception("Bad plan accepted");
        }
        catch (ArgumentException) { }
        Check(GraphSnapshot.ContentEquals(atomicBefore, graph.CreateSnapshot()), "MCP atomic plan rollback");
        try
        {
            GpuParticleEditorService.Apply(graph, container.Id, [new() { Action = "capacity", Capacity = 8000 }], requireValid: true);
            throw new Exception("Invalid text plan accepted with requireValid");
        }
        catch (GpuValidationException) { }
        Check(GraphSnapshot.ContentEquals(atomicBefore, graph.CreateSnapshot()), "Strict MCP plan rolls back on diagnostic");
        try
        {
            GpuParticleEditorService.Apply(graph, container.Id, [new() { Action = "capacity", Capacity = uint.MaxValue }]);
            throw new Exception("Capacity limit accepted");
        }
        catch (ArgumentException) { }
        Check(GraphSnapshot.ContentEquals(atomicBefore, graph.CreateSnapshot()), "Capacity limit rollback");
        vm.Edit(new() { Action = "discard-draft", KernelId = kernel.Id });
        vm.Edit(new() { Action = "text", KernelId = kernel.Id, Text = "@Age = param(\"time\") + 3;" });
        Check(vm.TryCompile(out _) && vm.Kernel!.Writes.Single().Attribute == "Age", "Text lowers to same typed IR");
        var invalid = vm.Kernel!.Nodes.First(n => n.Op == GpuOp.Add);
        vm.Edit(new() { Action = "update", KernelId = kernel.Id, Node = invalid with { Type = GpuType.Bool } });
        Check(graph.TypeProblems.Any(p => p.Node.Id == container.Id && p.Message.Contains(invalid.Id)), "Node-specific GPU diagnostics in Problems");
        Check(otherBefore == JsonSerializer.Serialize(GpuParticleEditorService.ReadState(graph.GetNode(other.Id)), GpuParticleEditorService.Json), "Container isolation");
        Check(VfxProgram.Compile(graph.CreateSnapshot()).Instructions.Count == 0, "CPU ignores GPU containers, validates independently");
        var futureGraph = new GraphWorkspaceViewModel(new UndoRedoManager());
        var futureNode = GpuParticleEditorService.Create(futureGraph);
        var futureState = GpuParticleEditorService.Apply(futureGraph, futureNode.Id,
            [new() { Action = "resource", Resource = new() { Id = "future_tex", Kind = ResourceKind.StorageTexture2D, Width = 16, Height = 16 } }]);
        Check(GpuParticleEditorService.Diagnostics(futureState).Any(d => d.Message.Contains("resource", StringComparison.OrdinalIgnoreCase) ||
            d.Message.Contains("texture", StringComparison.OrdinalIgnoreCase)), "Unsupported storage texture fails independently of other graph errors");
        var request = Guid.Empty;
        graph.GpuEditorRequested += (_, id) => request = id;
        graph.OpenGpuEditor(graph.GetNode(container.Id));
        Check(request == container.Id, "GPU entry routing");
        var view = new GpuWorkspaceView();
        view.Open(graph, other.Id);
        Check(view.Workspace!.Kernel is null && view.IsVisible, "Actual flow view opens");
        var flowLabels = view.FindControl<StackPanel>("FlowPanel")!.GetLogicalDescendants()
            .OfType<TextBlock>().Select(block => block.Text ?? "").ToArray();
        typeof(GpuWorkspaceView).GetMethod("InspectRenderFlow",
            System.Reflection.BindingFlags.Instance | System.Reflection.BindingFlags.NonPublic)!
            .Invoke(view, [view.Workspace.State.Program.Flow.Single(flow => flow.Kind == FlowKind.Spawn).Id]);
        var emitterShapePicker = view.FindControl<StackPanel>("NodeInspector")!.GetLogicalDescendants()
            .OfType<ComboBox>().Single(combo =>
                Avalonia.Automation.AutomationProperties.GetName(combo) ==
                LocalizationService.Shared.Get("Gpu.EmitterShape"));
        Check(new[] { "Spawn", "Update", "GPU Sprite Renderer" }.All(kind =>
                flowLabels.Any(text => text.Contains(kind, StringComparison.Ordinal))),
            "The actual flow view presents every authored stage");
        Check(emitterShapePicker.SelectedItem is ComboBoxItem { Content: "Point" } &&
            emitterShapePicker.Items.OfType<ComboBoxItem>().Count() == 4,
            "The Spawn card presents all initial-emission shapes, separately from RenderSprite");
        Check(flowLabels.Contains(GpuFlowVisualization.Create(view.Workspace.State).Summary),
            "The flow view presents the source-validation summary without claiming runtime execution");
        view.Workspace.EnterKernel(view.Workspace.State.Program.Kernels.Single(k => k.Stage == KernelStage.Update).Id);
        Check(view.FindControl<Avalonia.Controls.Canvas>("NodeCanvas")!.Children.Count > 0, "Actual visual graph nodes");
        var nodeLabels = view.FindControl<Avalonia.Controls.Canvas>("NodeCanvas")!.GetLogicalDescendants()
            .OfType<TextBlock>().Select(block => block.Text ?? "").ToArray();
        Check(nodeLabels.Any(text => text.Contains("Position", StringComparison.Ordinal)) &&
            nodeLabels.Any(text => text.Contains("Color", StringComparison.Ordinal)) &&
            nodeLabels.Any(text => text.Contains("DeltaTime", StringComparison.Ordinal)) &&
            nodeLabels.All(text => !text.Contains("in0", StringComparison.Ordinal)),
            "GPU graph labels expose particle attributes, uniforms and semantic math inputs");
        Check(Enumerable.Range(0, 4).All(row => nodeLabels.Any(label =>
                label.Contains(LocalizationService.Shared.Get($"Gpu.Uniform.emitterRow{row}"), StringComparison.Ordinal))),
            "The stage input card exposes all four localized Emitter Matrix rows.");
        foreach (var (language, expected) in new[] { ("en", "Kernel Graph"), ("ja", "カーネルグラフ") })
        {
            using var strings = AssetLoader.Open(new Uri($"avares://LiberaFx/Assets/Translations/Gpu.{language}.json"));
            var labels = JsonSerializer.Deserialize<Dictionary<string, string>>(strings)!;
            Check(labels["Gpu.Visual"] == expected, "Kernel Graph mode name: " + language);
            Check(labels.ContainsKey("Gpu.EmitterShape") && labels.ContainsKey("Gpu.EmitterShape.Box") &&
                labels.ContainsKey("Gpu.EmitterShape.Sphere") && labels.ContainsKey("Gpu.EmitterShape.Circle") &&
                labels.ContainsKey("Gpu.EmitterShapeHelp") && labels.ContainsKey("Gpu.EmitterRadius"),
                "GPU Spawn shape controls have complete " + language + " translations");
        }
        view.CloseWorkspace();
        Check(!view.IsVisible && graph.Nodes.Any(n => n.Id == other.Id), "Closing mode keeps CPU document");
        var shapeUiGraph = new GraphWorkspaceViewModel(new UndoRedoManager());
        var shapeUiContainer = GpuParticleEditorService.Create(shapeUiGraph);
        var shapeUiView = new GpuWorkspaceView();
        shapeUiView.Open(shapeUiGraph, shapeUiContainer.Id);
        var spawnFlowId = GpuParticleEditorService.ReadProgram(shapeUiGraph.GetNode(shapeUiContainer.Id)).Flow
            .Single(flow => flow.Kind == FlowKind.Spawn).Id;
        typeof(GpuWorkspaceView).GetMethod("InspectRenderFlow",
            System.Reflection.BindingFlags.Instance | System.Reflection.BindingFlags.NonPublic)!
            .Invoke(shapeUiView, [spawnFlowId]);
        ComboBox ShapePicker() => shapeUiView.FindControl<StackPanel>("NodeInspector")!
            .GetLogicalDescendants().OfType<ComboBox>().Single(combo =>
                Avalonia.Automation.AutomationProperties.GetName(combo) ==
                LocalizationService.Shared.Get("Gpu.EmitterShape"));
        ShapePicker().SelectedItem = ShapePicker().Items.OfType<ComboBoxItem>()
            .Single(item => item.Tag is GpuSpawnShapeKind.Box);
        var boxInputs = shapeUiView.FindControl<StackPanel>("NodeInspector")!
            .GetLogicalDescendants().OfType<TextBox>().Where(input => new[] {
                "Gpu.EmitterHalfExtentX", "Gpu.EmitterHalfExtentY", "Gpu.EmitterHalfExtentZ" }.Any(key =>
                Avalonia.Automation.AutomationProperties.GetName(input) == LocalizationService.Shared.Get(key))).ToArray();
        Check(boxInputs.Length == 3, "Selecting Box reveals all three half-extents: " + string.Join(", ",
            boxInputs.Select(input => Avalonia.Automation.AutomationProperties.GetName(input) + "=" + input.Text)));
        boxInputs[0].Text = "2";
        boxInputs[1].Text = "3";
        boxInputs[2].Text = "4";
        var applyShape = shapeUiView.FindControl<StackPanel>("NodeInspector")!
            .GetLogicalDescendants().OfType<Button>().Single(button =>
                button.Content as string == LocalizationService.Shared.Get("Gpu.ApplyEmitterShape"));
        applyShape.RaiseEvent(new Avalonia.Interactivity.RoutedEventArgs(Button.ClickEvent));
        Check(GpuParticleEditorService.ReadProgram(shapeUiGraph.GetNode(shapeUiContainer.Id)).Flow
                .Single(flow => flow.Kind == FlowKind.Spawn).SpawnShape is
                { Kind: GpuSpawnShapeKind.Box, HalfExtents: [2, 3, 4] },
            "The Spawn card shape selector and apply control persist Box dimensions");
        shapeUiView.CloseWorkspace();
        WorkspaceNavigationTests.Run();
        VerifyMcp();
        GpuParticleDragTests.Run();
        var exportDirectory = Path.Combine(Environment.CurrentDirectory, "build", "gpu-export-" + Guid.NewGuid().ToString("N"));
        Directory.CreateDirectory(exportDirectory);
        try
        {
            var destination = Path.Combine(exportDirectory, "emitter.usf");
            Complete(GpuParticleEditorService.WriteAtomicAsync(destination, delivery.ShaderSource));
            Check(File.ReadAllText(destination) == delivery.ShaderSource &&
                !File.ReadAllBytes(destination).Take(3).SequenceEqual(new byte[] { 0xef, 0xbb, 0xbf }) &&
                Directory.GetFiles(exportDirectory).Length == 1, "Atomic UTF8 source export, no staging files");
        }
        finally { Directory.Delete(exportDirectory, recursive: true); }
        GraphTypeDiagnosticsTests.Run();
        Console.WriteLine("GPU workspace graph/text, persistence, undo, atomic plans, diagnostics and source-export checks passed.");
    }
    private static void VerifyMcp()
    {
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        var provider = new ActiveGraphProvider(graph);
        using var created = JsonDocument.Parse(Complete(GpuParticleMcpTools.Create(provider)));
        var id = created.RootElement.GetProperty("nodeId").GetGuid();
        var kernel = GpuParticleEditorService.ReadProgram(graph.GetNode(id)).Kernels.Single(k => k.Stage == KernelStage.Update).Id;
        var before = graph.CreateSnapshot();
        var plan = JsonSerializer.Serialize(new GpuEdit[]
        {
            new() { Action = "capacity", Capacity = 6000 },
            new() { Action = "text", KernelId = kernel, Text = "@Age = 12;" }
        }, GpuParticleEditorService.Json);
        Complete(GpuParticleMcpTools.ApplyPlan(provider, id.ToString(), plan, requireValid: true));
        using var compiled = JsonDocument.Parse(Complete(GpuParticleMcpTools.Compile(provider, id.ToString())));
        Check(compiled.RootElement.GetProperty("success").GetBoolean() &&
            !compiled.RootElement.GetProperty("runtimeExecuted").GetBoolean() &&
            compiled.RootElement.GetProperty("source").ValueKind == JsonValueKind.Null, "Actual MCP compile returns simple source-only DTO, opt-in source");
        graph.History.Undo();
        Check(GraphSnapshot.ContentEquals(before, graph.CreateSnapshot()), "Actual MCP plan is a single atomic undo step");
        try
        {
            Complete(GpuParticleMcpTools.ApplyPlan(provider, id.ToString(), """[{"action":"capacity","capacity":9000},{"action":"unknown"}]"""));
            throw new Exception("Invalid MCP plan accepted");
        }
        catch (McpException) { }
        Check(GraphSnapshot.ContentEquals(before, graph.CreateSnapshot()), "Actual MCP failure leaves graph unchanged");

        var extGraph = new GraphWorkspaceViewModel(new UndoRedoManager());
        var extNode = GpuParticleEditorService.Create(extGraph);
        using var extVm = new GpuWorkspaceViewModel(extGraph, extNode.Id);
        extVm.Edit(
            new() { Action = "attribute-add", Attribute = new("Heat", GpuType.Float) },
            new() { Action = "attribute-add", Attribute = new("TargetPos", GpuType.Float3) },
            new() { Action = "attribute-add", Attribute = new("UvOffset", GpuType.Float2) },
            new() { Action = "attribute-add", Attribute = new("Phase", GpuType.Int) },
            new() { Action = "attribute-add", Attribute = new("IsSpecial", GpuType.Bool) });
        var updateKernel = extVm.State.Program.Kernels.First(k => k.Stage == KernelStage.Update);
        extVm.Edit(
            new() { Action = "add", KernelId = updateKernel.Id, Node = new() { Id = "c_heat", Op = GpuOp.Constant, Type = GpuType.Float, Value = [42.5] } },
            new() { Action = "add", KernelId = updateKernel.Id, Node = new() { Id = "c_tpos", Op = GpuOp.Constant, Type = GpuType.Float3, Value = [1, 2, 3] } },
            new() { Action = "write", KernelId = updateKernel.Id, Write = new("w_heat", "Heat", "c_heat") },
            new() { Action = "write", KernelId = updateKernel.Id, Write = new("w_tpos", "TargetPos", "c_tpos") });
        Check(extVm.TryCompile(out var extCompiled), "Extended custom attributes compile");
        var hlsl = extCompiled!.EmitHlslInclude(new ShaderBindings()).Text;
        Check(hlsl.Contains("LibraGpuCustomBuffer", StringComparison.Ordinal) &&
              hlsl.Contains("LibraGpuCustomStride = 8u", StringComparison.Ordinal),
            "Extended custom attributes emit extended buffer and stride");
        extVm.Edit(new() { Action = "attribute-rename", NodeId = "Heat", Text = "Thermal" });
        Check(extVm.State.Program.Attributes.Any(a => a.Id == "Thermal") &&
              extVm.State.Program.Kernels.First(k => k.Stage == KernelStage.Update).Writes.Any(w => w.Attribute == "Thermal"),
            "Renaming custom attribute updates declarations and writes");
        extVm.Edit(
            new() { Action = "add", KernelId = updateKernel.Id, Node = new() { Id = "u_pid", Op = GpuOp.ReadUniform, Type = GpuType.Float, Uniform = "particleId" } },
            new() { Action = "add", KernelId = updateKernel.Id, Node = new() { Id = "c_one", Op = GpuOp.Constant, Type = GpuType.Float, Value = [1] } },
            new() { Action = "add", KernelId = updateKernel.Id, Node = new() { Id = "prev_id", Op = GpuOp.Sub, Type = GpuType.Float, Inputs = ["u_pid", "c_one"] } },
            new() { Action = "add", KernelId = updateKernel.Id, Node = new() { Id = "read_prev_pos", Op = GpuOp.ReadAttributeById, Type = GpuType.Float3, Attribute = "Position", Inputs = ["prev_id"] } },
            new() { Action = "add", KernelId = updateKernel.Id, Node = new() { Id = "read_prev_exists", Op = GpuOp.ReadParticleFound, Type = GpuType.Bool, Inputs = ["prev_id"] } },
            new() { Action = "write", KernelId = updateKernel.Id, Write = new(updateKernel.Writes.FirstOrDefault(w => w.Attribute == "Position")?.Id ?? "w_pos", "Position", "read_prev_pos") },
            new() { Action = "write", KernelId = updateKernel.Id, Write = new(updateKernel.Writes.FirstOrDefault(w => w.Attribute == "Alive")?.Id ?? "w_alive", "Alive", "read_prev_exists") });
        Check(extVm.TryCompile(out var idReadCompiled), "ParticleId and ReadAttributeById compile cleanly: " + extVm.Status);
        var idReadHlsl = idReadCompiled!.EmitHlslInclude(new ShaderBindings()).Text;
        Check(idReadHlsl.Contains("float(particleIndex)", StringComparison.Ordinal) &&
              idReadHlsl.Contains("LibraGpuReadById_Position(", StringComparison.Ordinal) &&
              idReadHlsl.Contains("LibraGpuParticleExistsById(", StringComparison.Ordinal),
            "HLSL emits particleId and ReadById helpers");
        extVm.Edit(new() { Action = "attribute-remove", NodeId = "TargetPos" });
        Check(!extVm.State.Program.Attributes.Any(a => a.Id == "TargetPos") &&
              extVm.State.Program.Kernels.First(k => k.Stage == KernelStage.Update).Writes.All(w => w.Attribute != "TargetPos"),
            "Removing custom attribute cleans up writes");
    }
    private static T Complete<T>(Task<T> task)
    {
        Wait(task);
        return task.GetAwaiter().GetResult();
    }
    private static void Complete(Task task) { Wait(task); task.GetAwaiter().GetResult(); }
    private static void Wait(Task task)
    {
        if (task.IsCompleted) return;
        var frame = new DispatcherFrame();
        using var timeout = new CancellationTokenSource(TimeSpan.FromSeconds(10));
        using var registration = timeout.Token.Register(() => Dispatcher.UIThread.Post(() => frame.Continue = false));
        _ = task.ContinueWith(_ => Dispatcher.UIThread.Post(() => frame.Continue = false), TaskScheduler.Default);
        Dispatcher.UIThread.PushFrame(frame);
        if (!task.IsCompleted) throw new TimeoutException("GPU MCP validation timed out.");
    }
}
