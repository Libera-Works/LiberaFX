using System.Text.Json;
using System.Text.Json.Nodes;
using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Graph;
using LiberaFx.Converter.Cpu;
using LiberaFx.Services.Gpu;

namespace LiberaFx.Tests;

// GPU Model Renderer: an engine model at each live GPU particle, drawn with engine instancing and placed
// by the renderer's GPU Render Graph. Its textures come only through its materials.
public static class GpuModelRendererTests
{
    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }

    // A GPU Particle whose render step is a Model step drawing the engine Cube.
    public static GraphSnapshot Sample(out GraphNodeSnapshot gpu)
    {
        var definition = GraphNodeDefinition.Find(GpuParticleEditorService.Kind)!;
        gpu = RenderGraphSchema.WithDefault(new GraphNodeSnapshot(Guid.NewGuid(), definition.Kind, definition.Name, 80, 80,
            definition.PortType, definition.PortCategory));
        var state = GpuParticleEditorService.ReadState(gpu);
        var program = state.Program;
        var flow = program.Flow.Single(item => item.Kind == FlowKind.RenderSprite);
        program.Flow[program.Flow.IndexOf(flow)] = flow with { Resource = null };
        state.RendererSettings[flow.Id] = new GpuRendererSettings(Renderer: GpuSpriteRenderer.Model);
        gpu = gpu with
        {
            Parameters = [.. (gpu.Parameters ?? []).Where(p => p.Id != GpuParticleEditorService.ParameterId),
                new(GpuParticleEditorService.ParameterId, "gpuState", JsonSerializer.SerializeToElement(state, GpuParticleEditorService.Json))]
        };
        // #181: the model comes through the renderer's Model pin on the GPU Particle (an Engine Model beside it).
        (gpu, var modelPin) = GpuRenderGraph.RendererPin(gpu, RendererInputs.ModelPort);
        var modelDefinition = GraphNodeDefinition.All.Single(item => item.TypeName == "EngineModel");
        var model = new GraphNodeSnapshot(Guid.NewGuid(), modelDefinition.Kind, "Cube", -200, 80, modelDefinition.PortType, modelDefinition.PortCategory,
            Parameters: [new("assetPath", "string", JsonSerializer.SerializeToElement(DirectDrawTests.Cube))]);
        return new([gpu, model], [new(model.Id, gpu.Id, modelPin, "value")]) { AutoDestroyWhenIdle = false };
    }

    /// <summary>#625: the same, every model mirrored by the scale of its Render Graph.</summary>
    public static GraphSnapshot MirroredSample()
    {
        var graph = Sample(out var gpu);
        gpu = gpu with { ChildGraph = gpu.ChildGraph! with { Nodes = [.. gpu.ChildGraph.Nodes.Select(node =>
            GpuRenderGraph.IsRenderer(node.Kind) ? SpawnablePackageBinaryTests.MirrorRenderScale(node) : node)] } };
        return graph with { Nodes = [.. graph.Nodes.Select(node => node.Id == gpu.Id ? gpu : node)] };
    }

    // #181: the same GPU Particle with a Procedural Model (its default box) on the Model pin instead of the Cube.
    public static GraphSnapshot ProceduralSample(out GraphNodeSnapshot gpu)
    {
        var graph = Sample(out gpu);
        var pin = GpuRenderGraph.RendererPin(gpu, RendererInputs.ModelPort).Pin;
        var definition = GraphNodeDefinition.All.Single(item => item.TypeName == "ProceduralModel");
        var procedural = new GraphNodeSnapshot(Guid.NewGuid(), definition.Kind, "Procedural", -200, 80,
            definition.PortType, definition.PortCategory);
        return graph with { Nodes = [gpu, procedural], Connections = [new(procedural.Id, gpu.Id, pin, "value")] };
    }

    public static void Run()
    {
        var graph = Sample(out var gpu);
        var renderer = gpu.ChildGraph!.Nodes.Single(node => GpuRenderGraph.IsRenderer(node.Kind));
        Require(GraphNodeDefinition.Find(renderer.Kind)!.TypeName == GpuRenderGraph.ModelRendererName &&
            renderer.Name == "GPU Model Renderer", "The Model step has a GPU Model Renderer node.");
        Require(GraphNodeDefinition.Find(renderer.Kind)!.Card(RendererCardContext.GpuParticle)?.Name == "GPU Model Renderer",
            "The GPU Model Renderer declares its GPU particle card.");

        using var payload = JsonDocument.Parse(SpawnableGroupPackage.Compile(graph).RootGpuPrograms);
        var binding = JsonNode.Parse(payload.RootElement.GetProperty("programs")[0].GetProperty("delivery")
            .GetProperty("rendererBindings")[0].GetRawText())!;
        Require((string)binding["renderer"]! == "builtin:model" && (string)binding["model"]!["assetPath"]! == DirectDrawTests.Cube &&
            binding["renderGraph"]!["outputs"]!.AsArray().Select(output => (string)output!["id"]!).Order()
                .SequenceEqual(["color", "position", "scale", "xAxis", "yAxis", "zAxis"]),
            "The Model step packages its model and its Render Graph outputs: " + binding.ToJsonString());

        // Textures come only through materials: a Model step never references a texture.
        var state = GpuParticleEditorService.ReadState(gpu);
        var flow = state.Program.Flow.Single(item => item.Kind == FlowKind.RenderSprite);
        var textured = state.Program with { Flow = [.. state.Program.Flow.Select(item => item.Id == flow.Id ? item with { Resource = "billboardTexture" } : item)] };
        var bad = graph with
        {
            Nodes = [gpu with
            {
                Parameters = [.. gpu.Parameters!.Where(p => p.Id != GpuParticleEditorService.ParameterId),
                    new(GpuParticleEditorService.ParameterId, "gpuState", JsonSerializer.SerializeToElement(state with { Program = textured }, GpuParticleEditorService.Json))]
            }]
        };
        try
        {
            SpawnableGroupPackage.Compile(bad);
            throw new InvalidOperationException("A Model step with its own texture was packaged.");
        }
        catch (Exception error) when (error is InvalidDataException or GpuValidationException) { }
        // #181: without a model on its Model pin, or with a Material pin that does not match the model, it is refused.
        static void Refused(GraphSnapshot graph, string message)
        {
            try { SpawnableGroupPackage.Compile(graph); }
            catch (InvalidDataException error) when (error.Message.Contains("Model pin", StringComparison.Ordinal) ||
                error.Message.Contains("Procedural Model", StringComparison.Ordinal)) { return; }
            throw new InvalidOperationException(message);
        }
        Refused(graph with { Nodes = [gpu], Connections = [] }, "A GPU Model Renderer without a model was packaged.");
        var proceduralDefinition = GraphNodeDefinition.All.Single(item => item.TypeName == "ProceduralModel");
        var procedural = new GraphNodeSnapshot(Guid.NewGuid(), proceduralDefinition.Kind, "Procedural", -200, 80,
            proceduralDefinition.PortType, proceduralDefinition.PortCategory);
        var pin = GpuRenderGraph.RendererPin(gpu, RendererInputs.ModelPort).Pin;
        // #181: a Procedural Model draws on the GPU too: no model asset, the scope's resource named, white without a material.
        static JsonNode Binding(GraphSnapshot graph)
        {
            using var document = JsonDocument.Parse(SpawnableGroupPackage.Compile(graph).RootGpuPrograms);
            return JsonNode.Parse(document.RootElement.GetProperty("programs")[0].GetProperty("delivery")
                .GetProperty("rendererBindings")[0].GetRawText())!;
        }
        var proceduralGraph = graph with { Nodes = [gpu, procedural], Connections = [new(procedural.Id, gpu.Id, pin, "value")] };
        var proceduralBinding = Binding(proceduralGraph);
        Require((string)proceduralBinding["renderer"]! == "builtin:model" && (string)proceduralBinding["model"]!["assetPath"]! == "" &&
            (Guid)proceduralBinding["proceduralModel"]! == procedural.Id && proceduralBinding["proceduralMaterial"] is null,
            "A GPU Model Renderer packages its Procedural Model: " + proceduralBinding.ToJsonString());
        var (gpuWithMaterial, materialPin) = GpuRenderGraph.RendererPin(gpu, RendererInputs.MaterialPort);
        var pixelsDefinition = GraphNodeDefinition.All.Single(item => item.TypeName == "ProceduralMaterial");
        var pixels = new GraphNodeSnapshot(Guid.NewGuid(), pixelsDefinition.Kind, "Pixels", -200, 240,
            pixelsDefinition.PortType, pixelsDefinition.PortCategory);
        // Its default recipe samples texture slot 0: a Procedural Texture feeds it.
        var textureDefinition = GraphNodeDefinition.All.Single(item => item.TypeName == "ProceduralTexture");
        var texture = new GraphNodeSnapshot(Guid.NewGuid(), textureDefinition.Kind, "Texture", -400, 240,
            textureDefinition.PortType, textureDefinition.PortCategory);
        var coloured = Binding(proceduralGraph with
        {
            Nodes = [gpuWithMaterial, procedural, pixels, texture],
            Connections = [new(procedural.Id, gpuWithMaterial.Id, pin, "value"), new(pixels.Id, gpuWithMaterial.Id, materialPin, "value"),
                new(texture.Id, pixels.Id, "texture0", "value")]
        });
        Require((string)coloured["material"]! == "builtin:procedural-material" && (Guid)coloured["proceduralMaterial"]! == pixels.Id &&
            (Guid)coloured["proceduralModel"]! == procedural.Id, "A Procedural Material colours the GPU Procedural Model: " + coloured.ToJsonString());
        var engineMaterial = TopologyLayerTests.RibbonEngineMaterial("/Game/LiberaTests/M_Model");
        // #380: an Engine Material on its one slot.
        var skinned = Binding(proceduralGraph with
        {
            Nodes = [gpuWithMaterial, procedural, engineMaterial],
            Connections = [new(procedural.Id, gpuWithMaterial.Id, pin, "value"), new(engineMaterial.Id, gpuWithMaterial.Id, materialPin, "value")]
        });
        Require((string)skinned["model"]!["assetPath"]! == "" && (Guid)skinned["proceduralModel"]! == procedural.Id && skinned["proceduralMaterial"] is null &&
            (string)skinned["model"]!["materials"]!.AsArray().Single()!["path"]! == "/Game/LiberaTests/M_Model",
            "An Engine Material draws the GPU Procedural Model: " + skinned.ToJsonString());
        // #380: on an Engine Model it replaces the model's own materials.
        var painted = Binding(graph with
        {
            Nodes = [gpuWithMaterial, graph.Nodes[1], pixels, texture],
            Connections = [new(graph.Nodes[1].Id, gpuWithMaterial.Id, pin, "value"), new(pixels.Id, gpuWithMaterial.Id, materialPin, "value"),
                new(texture.Id, pixels.Id, "texture0", "value")]
        });
        Require((string)painted["material"]! == "builtin:procedural-material" && (Guid)painted["proceduralMaterial"]! == pixels.Id && painted["proceduralModel"] is null &&
            (string)painted["model"]!["assetPath"]! != "" && painted["model"]!["materials"]!.AsArray().Count == 0,
            "A Procedural Material draws the GPU Engine Model: " + painted.ToJsonString());
        ProjectRenderer();
        Console.WriteLine("GPU Model Renderer tests passed.");
    }

    /// <summary>
    /// #302: a GPU renderer card of a project is refused by name; it was turned into the render step's own type (a Sprite)
    /// without a word. Neither the editor nor the converter changes the card.
    /// </summary>
    private static void ProjectRenderer()
    {
        var particle = GraphNodeDefinition.Find(GpuParticleEditorService.Kind)!;
        var gpu = RenderGraphSchema.WithDefault(new GraphNodeSnapshot(Guid.NewGuid(), particle.Kind, particle.Name, 80, 80,
            particle.PortType, particle.PortCategory)); // a Sprite step
        gpu = gpu with { ChildGraph = GpuRenderGraph.Synchronize(gpu.ChildGraph, GpuParticleEditorService.ReadState(gpu), gpu.Id) };
        SpawnableGroupPackage.Compile(new GraphSnapshot([gpu], []) { AutoDestroyWhenIdle = false });
        var typeId = Guid.NewGuid();
        var directory = Path.Combine(Path.GetTempPath(), "liberafx-gpu-renderer-test-" + typeId.ToString("N"));
        Directory.CreateDirectory(directory);
        try
        {
            File.WriteAllText(Path.Combine(directory, "renderer.json"), JsonSerializer.Serialize(new
            {
                schemaVersion = 1, typeId, @namespace = "LiberaFxTests", kind = "FutureGpuRenderer" + typeId.ToString("N"),
                name = "Future GPU Renderer", group = "Rendering", rendererTarget = "Gpu", portType = "Float", portCategory = "Parameter",
                inputPorts = new[] { new { id = RendererInputs.MaterialPort, name = "Material", portType = "Material", category = "Parameter" } },
                outputPorts = Array.Empty<object>(),
                parameters = new[] { new { id = GpuRenderGraph.FlowIdParameter, name = "Flow", type = "string", defaultValue = "" } },
                renderGraph = new
                {
                    outputs = new object[]
                    {
                        new { id = "position", name = "Position", portType = "FloatX3", space = "Position", @default = new { particle = "position" } }
                    }
                }
            }));
            var definitions = GraphNodeDefinition.LoadDirectory(directory, out var warnings);
            Require(warnings.Count == 0 && definitions.Count == 1, "The project's GPU renderer registers: " + string.Join(", ", warnings));
            var definition = definitions[0];
            var original = gpu.ChildGraph!.Nodes.Single(node => GpuRenderGraph.IsRenderer(node.Kind));
            var card = original with { Kind = definition.Kind, Name = definition.Name, ChildGraph = RenderGraphSchema.CreateDefault(definition.Kind) };
            var project = gpu with { ChildGraph = gpu.ChildGraph with { Nodes = [.. gpu.ChildGraph.Nodes.Select(node => node.Id == card.Id ? card : node)] } };
            var kept = GpuRenderGraph.Synchronize(project.ChildGraph, GpuParticleEditorService.ReadState(project), project.Id);
            Require(kept.Nodes.Single(node => GpuRenderGraph.IsRenderer(node.Kind)) is var same && same.Id == card.Id && same.Kind == definition.Kind,
                "The editor keeps a project's GPU renderer card as it is.");
            try
            {
                SpawnableGroupPackage.Compile(new GraphSnapshot([project], []) { AutoDestroyWhenIdle = false });
            }
            catch (InvalidDataException error) when (error.Message.Contains(definition.QualifiedName, StringComparison.Ordinal) &&
                error.Message.Contains(card.Id.ToString("D"), StringComparison.Ordinal) &&
                error.Message.Contains("Replace", StringComparison.Ordinal)) { return; }
            throw new InvalidOperationException("A project's GPU renderer was packaged as another kind.");
        }
        finally
        {
            Directory.Delete(directory, recursive: true);
        }
    }
}
