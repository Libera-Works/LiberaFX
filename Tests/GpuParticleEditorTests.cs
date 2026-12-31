using System.Text.Json;
using System.Text.Json.Nodes;
using System.Buffers.Binary;
using System.Security.Cryptography;
using Avalonia.Controls;
using Avalonia.Threading;
using Avalonia.Platform;
using Avalonia.LogicalTree;
using ModelContextProtocol;
using LiberaFx.Converter.Gpu;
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
using LiberaFx.Converter.Cpu;
using LiberaFx.Services.Project;

namespace LiberaFx.Tests;

internal static class GpuParticleEditorTests
{
    // #109: a Scalability node has five values, more than any other saved node.
    private static void ScalabilityNodeChecks()
    {
        var graph = new GraphWorkspaceViewModel(new());
        var particle = GpuParticleEditorService.Create(graph);
        GpuParticleEditorService.Apply(graph, particle.Id, [new() { Action = "add", KernelId = "update",
            Node = new() { Id = "tiers", Op = GpuOp.Scalability, Type = GpuType.Float, Value = [0.25, 0.5, 1, 1, 1] } }], requireValid: true);
        Check(GpuParticleEditorService.ReadProgram(graph.CreateSnapshot().Nodes.Single(n => n.Id == particle.Id)).Kernels
            .Single(k => k.Id == "update").Nodes.Single(n => n.Id == "tiers").Value.Count == 5, "A GPU Particle keeps a Scalability node");
    }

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
        var scalarNodes = new[] { "Truncate", "Smoothstep", "InverseLerp", "Step", "Ease" }.Select(typeName =>
        {
            var def = GraphNodeDefinition.All.Single(d => d.Namespace == "LiberaFx" && d.TypeName == typeName);
            return new GraphNodeSnapshot(Guid.NewGuid(), def.Kind, def.Name, 300, 300, def.PortType, def.PortCategory);
        }).ToArray();
        var scalarEdges = child.Connections.Where(e => !(e.TargetNodeId == output.Id && e.TargetPortId == "size")).ToList();
        var timeDef = GraphNodeDefinition.All.Single(d => d.Namespace == "LiberaFx" && d.TypeName == "Time");
        var timeNode = new GraphNodeSnapshot(Guid.NewGuid(), timeDef.Kind, "Time", 200, 300, timeDef.PortType, timeDef.PortCategory);
        var toVec2Def = GraphNodeDefinition.All.Single(d => d.Namespace == "LiberaFx" && d.TypeName == "ScalarToVector2");
        var toVec2 = new GraphNodeSnapshot(Guid.NewGuid(), toVec2Def.Kind, toVec2Def.Name, 400, 300, toVec2Def.PortType, toVec2Def.PortCategory);
        scalarEdges.Add(new(timeNode.Id, scalarNodes[0].Id, "a"));
        scalarEdges.Add(new(scalarNodes[0].Id, scalarNodes[1].Id, "a", "value"));
        scalarEdges.Add(new(scalarNodes[1].Id, scalarNodes[2].Id, "a", "value"));
        scalarEdges.Add(new(scalarNodes[2].Id, scalarNodes[3].Id, "a", "value"));
        scalarEdges.Add(new(scalarNodes[3].Id, scalarNodes[4].Id, "t", "value"));
        scalarEdges.Add(new(scalarNodes[4].Id, toVec2.Id, "a", "value"));
        scalarEdges.Add(new(toVec2.Id, output.Id, "size"));
        var scalarCompiled = renderer with { ChildGraph = child with { Nodes = [.. child.Nodes, timeNode, .. scalarNodes, toVec2], Connections = scalarEdges } };
        Check(GpuRenderGraph.Compile(scalarCompiled, state).Outputs.Count == 5, "All scalar math nodes in a GPU Render Graph compile to GPU bytecode");
        var withId = renderer with { ChildGraph = child with { Connections = [.. child.Connections.Where(e =>
            !(e.TargetNodeId == output.Id && e.TargetPortId == "size")), new(particle.Id, output.Id, "size", "id")] } };
        try
        {
            GpuRenderGraph.Compile(withId, state);
            Check(false, "Particles that do not keep the number of their birth have no Render Particle ID");
        }
        catch (GpuValidationException error) when (error.Message.Contains("Render Particle ID", StringComparison.Ordinal)) { }
        Check(GpuRenderGraph.Compile(withId, state with { Program = GpuBirthNumber.Keep(state.Program) }).Outputs.Count == 5, "Render Particle ID runs on the GPU (#562)");
        Check(GraphNodeDefinition.Find(renderer.Kind) is { } definition &&
            RenderGraphSchema.PlacementError(definition.Kind, NodePlace.Effect) is not null && !RenderNodeSchema.IsRenderNode(definition),
            "GPU renderers are owned by the GPU flow, not placed by hand or compiled as engine draw nodes");
    }

    /// <summary>GPU offers the same Sprite / Model renderers as CPU; a renderer switch keeps its node and graph.</summary>
    private static void GpuSpriteAnimationRendererChecks(GraphWorkspaceViewModel graph, GpuWorkspaceViewModel vm, Guid container)
    {
        var before = vm.State.Program.Flow.Count;
        vm.AddFlow(FlowKind.RenderSprite, GpuSpriteRenderer.Sprite);
        var flow = vm.State.Program.Flow.Last();
        var gpu = graph.CreateSnapshot().Nodes.Single(n => n.Id == container);
        var renderer = GpuRenderGraph.Renderer(gpu.ChildGraph, flow.Id);
        Check(vm.State.Program.Flow.Count == before + 1 && flow.Resource is null &&
            vm.State.RendererSettings[flow.Id].Renderer == GpuSpriteRenderer.Sprite &&
            renderer?.Kind == GpuRenderGraph.SpriteRendererKind &&
            GpuParticleEditorService.RendererTypeName(vm.State, flow) == "GPU Sprite Renderer",
            "Adding a GPU Sprite renderer creates its renderer node, with no texture of its own");
        GpuRenderGraph.Validate(gpu);
        Check(GpuRenderGraph.Compile(renderer!, vm.State).Outputs.Count == 5, "The GPU Sprite renderer uses the Sprite Render Graph contract");
        vm.Edit(new() { Action = "renderer", NodeId = flow.Id, SpriteRenderer = GpuSpriteRenderer.Model });
        var switched = GpuRenderGraph.Renderer(graph.CreateSnapshot().Nodes.Single(n => n.Id == container).ChildGraph, flow.Id)!;
        Check(switched.Id == renderer!.Id && switched.Kind == GpuRenderGraph.ModelRendererKind,
            "Switching the GPU renderer type keeps its node");
        graph.History.Undo();
        Check(GpuRenderGraph.Renderer(graph.CreateSnapshot().Nodes.Single(n => n.Id == container).ChildGraph, flow.Id)?.Kind ==
            GpuRenderGraph.SpriteRendererKind, "Renderer type switch is undoable");
        vm.Edit(new() { Action = "flow-remove", NodeId = flow.Id });
        Check(GpuRenderGraph.Renderer(graph.CreateSnapshot().Nodes.Single(n => n.Id == container).ChildGraph, flow.Id) is null,
            "Removing the step removes its GPU Sprite renderer");
    }

    private static void Check(bool value, string message) { if (!value) throw new Exception(message); }
    private static void VerifyFlowVisualization()
    {
        // The bundled GPU samples show no unsupported-relationship warnings (sprites take their look from a material).
        foreach (var sample in new[] { GpuSamples.CreateCurlTurbulence(), GpuSamples.CreateCurlCloud() })
            Check(GpuFlowVisualization.Create(new() { Program = sample }).Steps.All(step => step.UnsupportedReasons.Count == 0),
                "GPU samples have no unsupported relationships");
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
                Resources = [new() { Id = "billboardTexture", Kind = ResourceKind.Texture2D }],
                Flow = program.Flow.Select(flow => flow.Id == "renderStep"
                    ? flow with { Kind = FlowKind.ComputePass, Resource = "billboardTexture" }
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
            new() { Id = "matrix", Op = GpuOp.ReadUniform, Uniform = "emitterMatrix", Type = GpuType.Matrix },
            new() { Id = "delta", Op = GpuOp.ReadUniform, Uniform = "emitterDeltaMatrix", Type = GpuType.Matrix },
            new() { Id = "consumer", Op = GpuOp.DecomposeTransform, Type = GpuType.Float3, ComponentIndex = 0, Inputs = ["matrix"] }
        ] };
        var matrixLayout = GpuGraphLayout.CreatePositions(matrixInputs);
        Check(matrixLayout.Count == 1 && matrixLayout.ContainsKey(GpuParticleEditorService.Key("matrixInputs", "consumer")),
            "Emitter Matrix uniforms belong to the stage input card, not standalone node layout.");
    }
    // Only GPU program version 1 is read (docs/design/format-versions.md); the removed experimental
    // ribbon states are refused, not migrated.
    private static void VerifyOldProgramVersionsRejected()
    {
        var sample = GpuSamples.CreateEmitter(128);
        var rendererId = Guid.NewGuid();
        var topologyId = Guid.NewGuid();
        var spriteId = Guid.NewGuid();
        JsonElement Legacy(int version)
        {
            var program = JsonSerializer.SerializeToNode(sample with { Resources = [], SpawnRate = 10 }, GpuParticleEditorService.Json)!.AsObject();
            program["version"] = version;
            var flow = program["flow"]!.AsArray();
            flow.RemoveAt(2);
            flow.Add(new JsonObject { ["id"] = "privateRibbon", ["kind"] = "RenderRibbon", ["rendererId"] = rendererId.ToString("D"),
                ["topologyId"] = version == 3 ? topologyId.ToString("D") : null });
            if (version == 3)
            {
                program["sharedTopology"] = new JsonObject { ["id"] = topologyId.ToString("D"), ["name"] = "Topology" };
                flow.Add(new JsonObject { ["id"] = "sharedSprite", ["kind"] = "RenderSprite", ["rendererId"] = spriteId.ToString("D"),
                    ["topologyId"] = topologyId.ToString("D") });
            }
            var state = new JsonObject
            {
                ["program"] = program, ["positions"] = new JsonObject(), ["drafts"] = new JsonObject(),
                ["resourceAssetPaths"] = new JsonObject(), ["rendererSettings"] = new JsonObject(),
                ["ribbonMode"] = "Cross", ["ribbonRendererName"] = "Trail Ribbon",
                ["ribbonTrail"] = new JsonObject { ["maxParticles"] = 128, ["maxPoints"] = 8, ["minDistance"] = 0.1 }
            };
            if (version == 3) state["sharedSpriteRendererName"] = "Sparks";
            return JsonSerializer.SerializeToElement(state);
        }
        foreach (var version in new[] { 2, 3 })
            Check(!GpuParticleEditorService.IsStateValue(Legacy(version)),
                $"A GPU state of program version {version} (the removed experimental ribbon) is not read.");
    }

    // #208: Collide Shape's Inspector turns Radius from Size on with a factor, and off again without a trace.
    private static void VerifyCollideRadius()
    {
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        var container = GpuParticleEditorService.Create(graph);
        var view = new GpuWorkspaceView();
        view.Open(graph, container.Id);
        var workspace = view.Workspace!;
        workspace.EnterKernel(workspace.State.Program.Kernels.Single(kernel => kernel.Stage == KernelStage.Update).Id);
        var id = workspace.Add(GpuOp.CollideShape, GpuType.Float3).Id;
        typeof(GpuWorkspaceView).GetMethod("SelectVisualNode", System.Reflection.BindingFlags.Instance | System.Reflection.BindingFlags.NonPublic)!.Invoke(view, [id, false]);
        GpuNode Node() => GpuParticleEditorService.ReadProgram(graph.GetNode(container.Id)).Kernels.SelectMany(kernel => kernel.Nodes).Single(node => node.Id == id);
        IEnumerable<T> Controls<T>() where T : Avalonia.Controls.Control =>
            view.FindControl<StackPanel>("NodeInspector")!.GetLogicalDescendants().OfType<T>();
        CheckBox Choice() => Controls<CheckBox>().Single(box => box.Name == "CollideRadiusFromSize");
        Check(Choice().IsChecked == false && Node().RadiusFromSize is null && !Controls<NumericUpDown>().Any(box => box.Name == "CollideSizeFactor"),
            "A new Collide Shape reads the radius of its settings.");
        Choice().IsChecked = true;
        Check(Node().RadiusFromSize == 1, "The choice starts with factor 1.");
        Controls<NumericUpDown>().Single(box => box.Name == "CollideSizeFactor").Value = 1.5m;
        Check(Node() is { RadiusFromSize: 1.5, Value: [0, 0] }, "The factor is kept and the shape stays.");
        Choice().IsChecked = false;
        Check(Node().RadiusFromSize is null, "Off removes the factor.");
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
        Check(graph.GetNode(node.Id).Definition.InputPorts!.Single(port => port.Id == GpuRenderGraph.RendererPin(graph.CreateSnapshot().Nodes.Single(n => n.Id == node.Id)).Pin)
                .Name.Contains("Flame Sprite", StringComparison.Ordinal),
            "The renderer's outer Material pin must show the authored renderer name.");
        var after = graph.CreateSnapshot();
        Check(graph.History.Undo() && GraphSnapshot.ContentEquals(before, graph.CreateSnapshot()) &&
            graph.History.Redo() && GraphSnapshot.ContentEquals(after, graph.CreateSnapshot()), "Renderer rename must undo and redo atomically.");
        using (var stream = new MemoryStream())
        {
            new ProjectFileService().SaveAsync(stream, graph).GetAwaiter().GetResult(); stream.Position = 0;
            var loaded = ProjectDocumentReader.LoadAsync(stream).GetAwaiter().GetResult().Graph;
            Check(SavedGraph.Same(after, loaded), "Renderer names must survive save/load.");
        }
        try { GpuParticleEditorService.SetRendererName(graph, node.Id, flow.Id, "bad\nname"); throw new Exception("Control characters accepted."); }
        catch (ArgumentException) { }
        Check(GraphSnapshot.ContentEquals(after, graph.CreateSnapshot()), "An invalid rename must leave the graph intact.");
        view.CloseWorkspace();
    }

    public static void Run()
    {
        ScalabilityNodeChecks();
        Fluid2DAuthoringTests.Run();
        VerifyFlowVisualization();
        VerifyOldProgramVersionsRejected();
        VerifySpriteRendererNames();
        using (var cpuCapabilities = JsonDocument.Parse(LiberaFxMcpTools.ParticleCapabilities()))
        using (var gpuCapabilities = JsonDocument.Parse(GpuParticleMcpTools.Describe()))
        {
            var cpuTrail = cpuCapabilities.RootElement.GetProperty("trailChain");
            var gpuTrail = gpuCapabilities.RootElement.GetProperty("trailChain");
            foreach (var field in new[] { "authoring", "compilation", "playback" })
                Check(!cpuTrail.GetProperty(field).GetBoolean() && !gpuTrail.GetProperty(field).GetBoolean(),
                    "MCP must not claim unsupported CPU or GPU Trail/Chain " + field);
            // #155: the CPU Ribbon Renderer is the dedicated ribbon renderer; no other Ribbon/Trail/Chain renderer exists.
            Check(!GraphNodeDefinition.Core.Any(definition => definition.IsCpuRenderer &&
                    definition.TypeName != LiberaFx.Models.Graph.RibbonRendererSchema.CpuKindName &&
                    new[] { "Ribbon", "Trail", "Chain" }.Any(name =>
                        definition.TypeName.Contains(name, StringComparison.OrdinalIgnoreCase))) &&
                gpuCapabilities.RootElement.GetProperty("flowKinds").EnumerateArray().All(kind =>
                    kind.GetString() is not ("RenderRibbon" or "RenderTrail" or "RenderChain")),
                "Unsupported Trail/Chain renderers must not be offered as authoring kinds");
            // #392: every renderer of every engine definition, with its answers.
            var renderers = gpuCapabilities.RootElement.GetProperty("renderers");
            Check(renderers.EnumerateObject().Select(item => item.Name).SequenceEqual(EngineTargets.Definitions
                    .SelectMany(engine => engine.Renderers!.Select(renderer => engine.Id + "/" + renderer.Id))) &&
                renderers.GetProperty("Unity/builtin").GetProperty("sceneDepth").GetString() == "yes" &&
                renderers.GetProperty("Godot/forwardPlus").GetProperty("sceneDepth").GetString() == "yes" &&
                renderers.GetProperty("Godot/compatibility").GetProperty("gpuParticles").GetString() == "no: leftOut",
                "gpu_describe answers for every engine from the engine definitions");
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
        Check(render.Resource is null && vm.State.ResourceAssetPaths.Count == 0 &&
            vm.State.RendererSettings[render.Id] is { SizeScale: 1, Material: "builtin:default-sprite-alpha" },
            "New GPU starter uses canonical metres and the built-in sprite material, with no texture of its own");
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
                .Any(instruction => instruction.Opcode == GpuInstructionOpcode.Random),
            "Authored GPU shape compiles to existing Random/math operations");
        var shapeJson = GpuParticleEditorService.Export(vm.State, "json");
        var shapePackets = GpuParticleEditorService.Export(vm.State, "packets");
        Check(GpuCompiler.Parse(shapeJson).Flow.Single(flow => flow.Kind == FlowKind.Spawn)
                .SpawnShape is { Kind: GpuSpawnShapeKind.Sphere, Radius: 2.5 } &&
            shapePackets.Contains("\"base64\"", StringComparison.Ordinal),
            "GPU workspace preserves authored shape in JSON and exports its register packets");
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
        vm.Edit(new() { Action = "renderer", NodeId = render.Id, Material = "builtin:default-sprite-alpha", SizeScale = 120 });
        var rendererDelivery = GpuProgramDeliveryService.Create(new([graph.CreateSnapshot().Nodes.Single(n => n.Id == container.Id)], []), 76).Single();
        Check(rendererDelivery.RendererBindingsVersion == LiberaFx.Models.FormatVersions.GpuRendererBindings &&
            rendererDelivery.RendererBindings.Single() is { Renderer: "builtin:sprite", Material: "builtin:default-sprite-alpha", SizeScale: 120,
                RenderGraph: { Stride: 15, Outputs.Count: 5 } },
            "Authored GPU material and draw size reach live/export renderer bindings with the compiled Render Graph");
        Check(rendererDelivery.RendererBindings.Single().SoftParticles is null, "A GPU sprite has no soft particles by default");
        {
            // #219 the built-in material's soft particles and camera fade reach the binding (metres).
            var gpuNode = graph.CreateSnapshot().Nodes.Single(n => n.Id == container.Id);
            var softNode = gpuNode with
            {
                ChildGraph = gpuNode.ChildGraph! with
                {
                    Nodes = gpuNode.ChildGraph.Nodes.Select(node => !GpuRenderGraph.IsRenderer(node.Kind) ? node : node with
                    {
                        Parameters = [.. node.Parameters ?? [],
                            new(LiberaFx.Services.Sprite.SpriteSoftParticles.DistanceId, "float", JsonSerializer.SerializeToElement(.4)),
                            new(LiberaFx.Services.Sprite.SpriteSoftParticles.FadeLengthId, "float", JsonSerializer.SerializeToElement(7d))]
                    }).ToArray()
                }
            };
            var softDelivery = GpuProgramDeliveryService.Create(new([softNode], []), 77).Single();
            Check(softDelivery.RendererBindings.Single().SoftParticles is { Distance: .4, CameraFadeStart: 0, CameraFadeLength: 7 },
                "A GPU sprite's Soft distance and Camera fade reach its renderer binding");
        }
        GpuRenderGraphChecks(graph, container.Id, render.Id);
        history.Undo();
        Check(vm.State.RendererSettings[render.Id] == new GpuRendererSettings(SizeScale: 1),
            "GPU renderer configuration is undoable");
        Check(render.Resource is null && vm.State.Program.Resources.Count == 0, "A GPU sprite step has no texture of its own (textures come through the material)");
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
        Check(vm.TryCompile(out var compiled) && compiled!.RegisterKernels.SelectMany(k => k.Instructions).Any(i => i.Opcode == GpuInstructionOpcode.Constant && i.Immediate.X == 17), "Graph edit reflected in packets");
        Check(notified.SetEquals([container.Id]), "Program change events isolate containers");
        Check(!compiled!.RuntimeExecuted && compiled.Purpose == CompilationPurpose.SourceExport, "Offline source-only status");
        var delivery = GpuProgramDeliveryService.Create(new GraphSnapshot([graph.CreateSnapshot().Nodes.Single(n => n.Id == container.Id)], []), 77).Single();
        Check(delivery.NodeId == container.Id && delivery.ProgramSequence == 77 &&
            delivery.Metadata.ContentHash == compiled.ContentHash &&
            delivery.RegisterKernels.Count == 2 &&
            delivery.RegisterKernels.Select(k => k.Base64).SequenceEqual(compiled.RegisterKernels.Select(k => Convert.ToBase64String(k.SerializeLittleEndian()))),
            "Backend delivery matches edited packets, IR/hash and sequence");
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
                LocalizationService.Shared.Get("PointSet.EmitShape"));
        Check(new[] { "Spawn", "Update", "GPU Sprite Renderer" }.All(kind =>
                flowLabels.Any(text => text.Contains(kind, StringComparison.Ordinal))),
            "The actual flow view presents every authored stage");
        Check(emitterShapePicker.SelectedItem as string == LocalizationService.Shared.Get("Gpu.EmitterShape.Point") &&
            emitterShapePicker.Items.Count == 4,
            "The Spawn card offers one point and three new shapes (#192), separately from RenderSprite");
        Check(!flowLabels.Contains(GpuFlowVisualization.Create(view.Workspace.State).Summary) &&
              !flowLabels.Contains(LocalizationService.Shared.Get("Gpu.ResourcesTargets")),
            "The GPU particle flow has no low-level resource list or source-validation summary");
        view.Workspace.EnterKernel(view.Workspace.State.Program.Kernels.Single(k => k.Stage == KernelStage.Update).Id);
        Check(view.FindControl<Avalonia.Controls.Canvas>("NodeCanvas")!.Children.Count > 0, "Actual visual graph nodes");
        var nodeLabels = view.FindControl<Avalonia.Controls.Canvas>("NodeCanvas")!.GetLogicalDescendants()
            .OfType<TextBlock>().Select(block => block.Text ?? "").ToArray();
        Check(nodeLabels.Any(text => text.Contains("Position", StringComparison.Ordinal)) &&
            nodeLabels.Any(text => text.Contains("Color", StringComparison.Ordinal)) &&
            nodeLabels.Any(text => text.Contains("DeltaTime", StringComparison.Ordinal)) &&
            nodeLabels.All(text => !text.Contains("in0", StringComparison.Ordinal)),
            "GPU graph labels expose particle attributes, uniforms and semantic math inputs");
        // #182: Emitter Matrix and Delta Matrix are Matrix pins with the CPU Emitter Input's names; no row pins.
        Check(new[] { "emitterMatrix", "emitterDeltaMatrix", "discontinuityDeltaMatrix" }.All(key => nodeLabels.Any(label =>
                label.Contains(LocalizationService.Shared.Get("Gpu.Uniform." + key) + " (Matrix)", StringComparison.Ordinal))) &&
              nodeLabels.All(label => !label.Contains("Row 0", StringComparison.Ordinal)),
            "The Emitter State Input card shows Emitter Matrix, Delta Matrix and the Discontinuity Delta Matrix as Matrix pins, without rows.");
        foreach (var (language, expected) in new[] { ("en", "Kernel Graph"), ("ja", "カーネルグラフ") })
        {
            using var strings = AssetLoader.Open(new Uri($"avares://LiberaFx/Assets/Translations/Gpu.{language}.json"));
            var labels = JsonSerializer.Deserialize<Dictionary<string, string>>(strings)!;
            Check(labels["Gpu.Visual"] == expected, "Kernel Graph mode name: " + language);
            Check(labels.ContainsKey("Gpu.EmitterShape") && labels.ContainsKey("Gpu.EmitterShape.Point") &&
                labels.ContainsKey("Gpu.EmitterShapeHelp") && labels.ContainsKey("Gpu.EmitterShapeOld"),
                "GPU Spawn shape controls have complete " + language + " translations");
        }
        view.CloseWorkspace();
        Check(!view.IsVisible && graph.Nodes.Any(n => n.Id == other.Id), "Closing mode keeps CPU document");
        var shapeUiGraph = new GraphWorkspaceViewModel(new UndoRedoManager());
        var shapeUiContainer = GpuParticleEditorService.Create(shapeUiGraph);
        var shapeUiView = new GpuWorkspaceView();
        // A program from before #192 has a shape of its own; it can only be replaced.
        var oldShapeStep = GpuParticleEditorService.ReadProgram(shapeUiGraph.GetNode(shapeUiContainer.Id)).Flow.Single(flow => flow.Kind == FlowKind.Spawn);
        GpuParticleEditorService.Apply(shapeUiGraph, shapeUiContainer.Id, [new() { Action = "flow-update",
            Flow = oldShapeStep with { SpawnShape = new() { Kind = GpuSpawnShapeKind.Box } } }]);
        shapeUiView.Open(shapeUiGraph, shapeUiContainer.Id);
        var spawnFlowId = GpuParticleEditorService.ReadProgram(shapeUiGraph.GetNode(shapeUiContainer.Id)).Flow
            .Single(flow => flow.Kind == FlowKind.Spawn).Id;
        typeof(GpuWorkspaceView).GetMethod("InspectRenderFlow",
            System.Reflection.BindingFlags.Instance | System.Reflection.BindingFlags.NonPublic)!
            .Invoke(shapeUiView, [spawnFlowId]);
        ComboBox ShapePicker() => shapeUiView.FindControl<StackPanel>("NodeInspector")!
            .GetLogicalDescendants().OfType<ComboBox>().Single(combo =>
                Avalonia.Automation.AutomationProperties.GetName(combo) ==
                LocalizationService.Shared.Get("PointSet.EmitShape"));
        bool SaysOld() => shapeUiView.FindControl<StackPanel>("NodeInspector")!.GetLogicalDescendants().OfType<TextBlock>()
            .Any(block => block.Text == LocalizationService.Shared.Get("Gpu.EmitterShapeOld"));
        Check(SaysOld() && ShapePicker().SelectedItem as string != LocalizationService.Shared.Get("Gpu.EmitterShape.Point"), "The Spawn card says that the old shape no longer works");
        ShapePicker().SelectedItem = LocalizationService.Shared.Get("Gpu.EmitterShape.Point");
        Check(GpuParticleEditorService.ReadProgram(shapeUiGraph.GetNode(shapeUiContainer.Id)).Flow
                .Single(flow => flow.Kind == FlowKind.Spawn).SpawnShape is { Kind: GpuSpawnShapeKind.Point, PointSet: null },
            "Point replaces it");
        shapeUiView.CloseWorkspace();
        VerifyCollideRadius();
        WorkspaceNavigationTests.Run();
        VerifyMcp();
        GpuParticleDragTests.Run();
        var exportDirectory = Path.Combine(Environment.CurrentDirectory, "build", "gpu-export-" + Guid.NewGuid().ToString("N"));
        Directory.CreateDirectory(exportDirectory);
        try
        {
            var destination = Path.Combine(exportDirectory, "emitter.json");
            Complete(GpuParticleEditorService.WriteAtomicAsync(destination, compiled.CanonicalJson));
            Check(File.ReadAllText(destination) == compiled.CanonicalJson &&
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
        using (var card = JsonDocument.Parse(Complete(GpuParticleMcpTools.Create(provider))))
        {
            // #562: a Particle card on the GPU. Its kernels are there to read, and its graphs to edit.
            var cardId = card.RootElement.GetProperty("nodeId").GetString()!;
            Check(card.RootElement.GetProperty("stages").GetArrayLength() >= 2 && RunsOnSetting.OnGpu(graph.CreateSnapshot().Nodes.Single()), "MCP creates a Particle card on the GPU with its stages");
            using var read = JsonDocument.Parse(Complete(GpuParticleMcpTools.Read(provider, cardId)));
            Check(read.RootElement.GetProperty("diagnostics").GetArrayLength() == 0 && read.RootElement.GetProperty("state").GetProperty("program").GetProperty("kernels").GetArrayLength() == 2, "MCP reads the kernels of a card");
            using var made = JsonDocument.Parse(Complete(GpuParticleMcpTools.Compile(provider, cardId)));
            Check(made.RootElement.GetProperty("success").GetBoolean(), "MCP compiles the kernels of a card");
            Check(Complete(GpuParticleMcpTools.ExportBundle(provider, cardId)).Length > 100, "MCP exports the program of a card");
            foreach (var (told, call) in new (string, Func<Task<string>>)[]
            {
                ("libera_graph_enter", () => GpuParticleMcpTools.ApplyPlan(provider, cardId, "[]")), ("libera_graph_enter", () => GpuParticleMcpTools.Open(provider, cardId)),
                ("runs on the CPU", () => { graph.SetParameter(graph.GetNode(Guid.Parse(cardId)), RunsOnSetting.ParameterId, JsonSerializer.SerializeToElement(RunsOnSetting.Cpu)); return GpuParticleMcpTools.Read(provider, cardId); })
            })
            {
                try { Complete(call()); throw new Exception("A Particle card has no kernels to edit"); }
                catch (McpException refused) { Check(refused.Message.Contains(told), "MCP says where a card is edited: " + refused.Message); }
            }
            graph.DeleteNode(graph.GetNode(Guid.Parse(cardId)));
        }
        var id = GpuParticleEditorService.Create(graph).Id;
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
        Check(extCompiled!.Record.NamedNumbers == 4 && extCompiled.UnwrittenAttributes.Select(a => a.Id).SequenceEqual(["IsSpecial", "Phase", "UvOffset"]),
            "Heat and TargetPos take 4 words; attributes nothing writes take none (#225)");
        Check(JsonSerializer.Serialize(extCompiled.GetExportMetadata(), JsonSerializerOptions.Web).Contains("\"unwrittenAttributes\":[\"IsSpecial\",\"Phase\",\"UvOffset\"]"),
            "The compiled program names the attributes it does not store");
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
        Check(!extVm.TryCompile(out _) && extVm.Status.Contains("another particle by its ID"), "Read By ID is refused with its reason, no shader has code for it: " + extVm.Status);
        Check(!GpuNodeCards.IsListed(GpuOp.ReadAttributeById) && !GpuNodeCards.IsListed(GpuOp.ReadParticleFound), "The node list does not offer it.");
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
