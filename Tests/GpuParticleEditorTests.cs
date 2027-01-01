using System.Text.Json;
using System.Text.Json.Nodes;
using System.Buffers.Binary;
using System.Security.Cryptography;
using Avalonia.Threading;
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
    private static void GpuSpriteAnimationRendererChecks(GraphWorkspaceViewModel graph, GpuProgramUnderTest vm, Guid container)
    {
        var before = vm.State.Program.Flow.Count;
        AddSprite(vm);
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

    private static void AddSprite(GpuProgramUnderTest vm)
    {
        var step = new FlowStep { Id = "sprite_" + Guid.NewGuid().ToString("N"), Kind = FlowKind.RenderSprite };
        vm.Edit(new GpuEdit { Action = "flow-add", Flow = step, SpriteRenderer = GpuSpriteRenderer.Sprite });
    }

    private static void Check(bool value, string message) { if (!value) throw new Exception(message); }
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

    private static void VerifySpriteRendererNames()
    {
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        var node = GpuParticleEditorService.Create(graph);
        var original = GpuParticleEditorService.ReadState(node);
        var flow = original.Program.Flow.Single(item => item.Kind == FlowKind.RenderSprite);
        var before = graph.CreateSnapshot();
        GpuParticleEditorService.SetRendererName(graph, node.Id, flow.Id, "Flame Sprite");
        var renamed = GpuParticleEditorService.ReadState(graph.GetNode(node.Id));
        Check(renamed.RendererSettings[flow.Id].Name == "Flame Sprite" &&
            GpuCompiler.Serialize(renamed.Program) == GpuCompiler.Serialize(original.Program),
            "Renaming must preserve flow IDs, compute kernels and renderer bindings.");
        Check(graph.GetNode(node.Id).Definition.InputPorts!.Single(port => port.Id == GpuRenderGraph.RendererPin(graph.CreateSnapshot().Nodes.Single(n => n.Id == node.Id)).Pin)
                .Name.Contains("Flame Sprite", StringComparison.Ordinal),
            "The renderer's outer Material pin must show the authored renderer name.");
        var after = graph.CreateSnapshot();
        Check(graph.History.Undo() && GraphSnapshot.ContentEquals(before, graph.CreateSnapshot()) &&
            graph.History.Redo() && GraphSnapshot.ContentEquals(after, graph.CreateSnapshot()), "Renderer rename must undo and redo atomically.");
        try { GpuParticleEditorService.SetRendererName(graph, node.Id, flow.Id, "bad\nname"); throw new Exception("Control characters accepted."); }
        catch (ArgumentException) { }
        Check(GraphSnapshot.ContentEquals(after, graph.CreateSnapshot()), "An invalid rename must leave the graph intact.");
    }

    public static void Run()
    {
        ScalabilityNodeChecks();
        Fluid2DAuthoringTests.Run();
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
        var vm = new GpuProgramUnderTest(graph, container.Id);
        Check(vm.State.Program.Flow.Count == 3, "GPU flow starter");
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
        AddSprite(vm);
        Check(vm.TryCompile(out _), "Removed billboard can be re-added with valid texture binding");
        GpuSpriteAnimationRendererChecks(graph, vm, container.Id);
        var kernel = vm.State.Program.Kernels.Single(k => k.Stage == KernelStage.Update);
        KernelGraph Update() => vm.Kernel(KernelStage.Update);
        var value = new GpuNode { Id = "n_value", Op = GpuOp.Constant, Type = GpuType.Float, Value = [17] };
        var math = new GpuNode { Id = "n_sum", Op = GpuOp.Add, Type = GpuType.Float, Inputs = ["", ""] };
        vm.Edit(
            new() { Action = "add", KernelId = kernel.Id, Node = value },
            new() { Action = "add", KernelId = kernel.Id, Node = math },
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
        Check(!GpuParticleMcpTools.Describe().Contains("\"Signal\""), "GPU-only palette");
        var emitted = GpuDsl.Emit(Update());
        vm.Edit(new() { Action = "text", KernelId = kernel.Id, Text = emitted.Text });
        Check(Update().Nodes.Any(n => n.Id == math.Id), "Generated text preserves mapped IR IDs");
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
        Check(vm.TryCompile(out _) && Update().Writes.Single().Attribute == "Age", "Text lowers to same typed IR");
        var invalid = Update().Nodes.First(n => n.Op == GpuOp.Add);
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
        WorkspaceNavigationTests.Run();
        VerifyMcp();
        GraphGestureTests.Run();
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
        Console.WriteLine("GPU program graph/text, persistence, undo, atomic plans, diagnostics and source-export checks passed.");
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
        var extVm = new GpuProgramUnderTest(extGraph, extNode.Id);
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
        Check(extVm.TryCompile(out _), "A kernel reads another particle by its ID.");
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
