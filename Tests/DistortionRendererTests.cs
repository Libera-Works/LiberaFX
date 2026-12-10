using System.Text.Json;
using System.Text.Json.Nodes;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Compilation;
using LiberaFx.Services.Gpu;
using LiberaGpu.Core;

namespace LiberaFx.Tests;

// Distortion Renderer (docs/design/post-process.md §1.2, #112): one card per place (CPU particle, GPU particle,
// Direct Draw) declared in node JSON, camera-facing quads placed by the sprite Render Graph contract, lowered
// into cpuParticles / rendererBindings entries with target "distortion".
public static class DistortionRendererTests
{
    private const string NormalTexture = "/Game/LiberaFx/Textures/T_ShockNormal.T_ShockNormal";
    private const string MaterialPath = "builtin:distortion";

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }

    private static GraphNodeDefinition Definition(string typeName) =>
        GraphNodeDefinition.All.Single(item => item.Namespace == "LiberaFx" && item.TypeName == typeName);

    private static GraphNodeSnapshot Node(string typeName, double x = 0, double y = 0, GraphSnapshot? child = null,
        IReadOnlyList<NodeParameterSnapshot>? parameters = null)
    {
        var definition = Definition(typeName);
        return new(Guid.NewGuid(), definition.Kind, definition.Name, x, y, definition.PortType, definition.PortCategory,
            ChildGraph: child, Parameters: parameters);
    }

    /// <summary>An Engine Material (path builtin:distortion) whose schema has a Normal texture, or a Color input only.</summary>
    private static GraphNodeSnapshot Material(bool withNormal)
    {
        var parameters = withNormal
            ? new[] { new EngineMaterialParameter("Normal", "texture", JsonSerializer.SerializeToElement(NormalTexture)) }
            : [new EngineMaterialParameter("Color", "vector", JsonSerializer.SerializeToElement(new[] { 1d, 1, 1, 1 }))];
        var schema = RenderNodeSchema.EncodeMaterials([new EngineMaterial(0, MaterialPath, "Distortion", parameters)]);
        return Node("EngineMaterial", 0, 300, parameters: [new("materialSchema", "string", JsonSerializer.SerializeToElement(schema))]);
    }

    private static GraphNodeSnapshot Card(string place, IReadOnlyList<NodeParameterSnapshot>? parameters = null)
    {
        var definition = Definition("CpuParticleDistortionRenderer");
        return RenderGraphSchema.WithDefault(new GraphNodeSnapshot(Guid.NewGuid(), definition.Kind, definition.Card(place)!.Name,
            720, 80, definition.PortType, definition.PortCategory, Parameters: parameters));
    }

    // The renderer graph of a CPU particle or Direct Draw: the Distortion card and the Material input on its pin.
    private static GraphSnapshot CardGraph(GraphNodeSnapshot card, out string materialPin)
    {
        var input = Node("CpuParticleInputMaterial", 480, 220);
        materialPin = CpuParticleSchema.PortId(input.Id);
        return new([card, input], [new(input.Id, card.Id, "material", "value")]);
    }

    /// <summary>A CPU particle (10 per second plus 4 at start) drawn by a CPU Distortion Renderer.</summary>
    public static GraphSnapshot CpuSample(out GraphNodeSnapshot system, bool material = false, bool normal = true,
        IReadOnlyList<NodeParameterSnapshot>? parameters = null)
    {
        var particle = Definition("CpuParticle");
        var defaults = CpuParticleSchema.CreateChild(particle.Kind);
        var cards = CardGraph(Card(RendererCardContext.CpuParticle, parameters), out var pin);
        var stages = defaults.Nodes.Where(node => CpuParticleSchema.IsStage(node.Kind)).ToArray();
        system = new GraphNodeSnapshot(Guid.NewGuid(), particle.Kind, "Shock wave particles", 400, 80, particle.PortType, particle.PortCategory,
            ChildGraph: new([ParticleEmission.Create(Guid.NewGuid(), 10, 4), .. stages, .. cards.Nodes], cards.Connections));
        if (!material) return new([system], []) { AutoDestroyWhenIdle = false };
        var materialNode = Material(normal);
        return new([materialNode, system], [new(materialNode.Id, system.Id, pin, "value")]) { AutoDestroyWhenIdle = false };
    }

    /// <summary>A Direct Draw at (1, 2, 3) with one Direct Distortion Renderer: one 1 m quad, colour alpha 1.</summary>
    public static GraphSnapshot DirectSample(out GraphNodeSnapshot draw, bool material = false)
    {
        var cards = CardGraph(Card(RendererCardContext.DirectDraw), out var pin);
        draw = Node(DirectDrawSchema.KindName, 400, 80, cards);
        var matrix = Node("MatrixCompose", 80, 80, parameters:
        [
            new("row0", "vector4", JsonSerializer.SerializeToElement(new double[] { 1, 0, 0, 1 })),
            new("row1", "vector4", JsonSerializer.SerializeToElement(new double[] { 0, 1, 0, 2 })),
            new("row2", "vector4", JsonSerializer.SerializeToElement(new double[] { 0, 0, 1, 3 }))
        ]);
        var nodes = new List<GraphNodeSnapshot> { matrix, draw };
        var edges = new List<GraphConnectionSnapshot> { new(matrix.Id, draw.Id, "drawMatrix", "value") };
        if (material)
        {
            var materialNode = Material(true);
            nodes.Add(materialNode);
            edges.Add(new(materialNode.Id, draw.Id, pin, "value"));
        }
        return new(nodes, edges) { AutoDestroyWhenIdle = false };
    }

    /// <summary>The default GPU particle with its render step switched to a GPU Distortion Renderer.</summary>
    public static GraphSnapshot GpuSample(out GraphNodeSnapshot gpu, bool material = false, bool normal = true)
    {
        var definition = GraphNodeDefinition.Find(GpuParticleEditorService.Kind)!;
        gpu = RenderGraphSchema.WithDefault(new GraphNodeSnapshot(Guid.NewGuid(), definition.Kind, definition.Name, 80, 80,
            definition.PortType, definition.PortCategory));
        var state = GpuParticleEditorService.ReadState(gpu);
        var program = state.Program;
        var flow = program.Flow.Single(item => item.Kind == FlowKind.RenderSprite);
        program.Flow[program.Flow.IndexOf(flow)] = flow with { Resource = null };
        state.RendererSettings[flow.Id] = new GpuRendererSettings(Renderer: GpuSpriteRenderer.Distortion);
        gpu = gpu with
        {
            ChildGraph = GpuRenderGraph.Synchronize(gpu.ChildGraph, state, gpu.Id),
            Parameters = [.. (gpu.Parameters ?? []).Where(p => p.Id != GpuParticleEditorService.ParameterId),
                new(GpuParticleEditorService.ParameterId, "gpuState", JsonSerializer.SerializeToElement(state, GpuParticleEditorService.Json))]
        };
        if (!material) return new([gpu], []) { AutoDestroyWhenIdle = false };
        var materialNode = Material(normal);
        return new([materialNode, gpu], [new(materialNode.Id, gpu.Id, "proceduralMaterial", "value")]) { AutoDestroyWhenIdle = false };
    }

    /// <summary>Writes cpu-distortion.lfxp, gpu-distortion.lfxp and direct-distortion.lfxp (built-in ring, no material).</summary>
    public static void WriteFixtures(string directory)
    {
        Directory.CreateDirectory(directory);
        void Write(string file, GraphSnapshot graph) => File.WriteAllBytes(Path.Combine(directory, file),
            SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph)));
        Write("cpu-distortion.lfxp", CpuSample(out _));
        Write("gpu-distortion.lfxp", GpuSample(out _));
        Write("direct-distortion.lfxp", DirectSample(out _));
        foreach (var file in new[] { "cpu-distortion.lfxp", "gpu-distortion.lfxp", "direct-distortion.lfxp" })
            Require(new FileInfo(Path.Combine(directory, file)).Length > 0, $"{file} was written.");
    }

    public static void Run()
    {
        Definitions();
        Cpu();
        Direct();
        Gpu();
        Rejections();
    }

    private static void Definitions()
    {
        var cpu = Definition("CpuParticleDistortionRenderer");
        var gpu = Definition(GpuRenderGraph.DistortionRendererName);
        var sprite = Definition("CpuParticleSpriteDraw");
        Require(cpu.Card(RendererCardContext.CpuParticle)?.Name == "CPU Distortion Renderer" &&
            cpu.Card(RendererCardContext.DirectDraw)?.Name == "Direct Distortion Renderer" &&
            cpu.Card(RendererCardContext.GpuParticle) is null,
            "The CPU Distortion Renderer declares its cpuParticle and directDraw cards only.");
        Require(gpu.Card(RendererCardContext.GpuParticle)?.Name == "GPU Distortion Renderer" &&
            gpu.Card(RendererCardContext.CpuParticle) is null && gpu.Card(RendererCardContext.DirectDraw) is null,
            "The GPU Distortion Renderer declares its gpuParticle card only.");
        Require(cpu.IsCpuRenderer && !cpu.IsGpuRenderer && gpu.RendererTarget == "Gpu" && GpuRenderGraph.IsRenderer(gpu.Kind),
            "Each Distortion Renderer belongs to its own particle kind.");
        // Same placement outputs as the sprite renderers, so engines reuse their quad expansion.
        foreach (var definition in new[] { cpu, gpu })
        {
            Require(definition.RenderGraph!.Outputs.Select(output => (output.Id, output.PortType))
                    .SequenceEqual(sprite.RenderGraph!.Outputs.Select(output => (output.Id, output.PortType))),
                $"{definition.Name} declares the sprite Render Graph outputs.");
            Require(Default(definition, "strength") == 0.03 && Default(definition, "ringRadius") == 0.65 &&
                Default(definition, "ringWidth") == 0.25 &&
                new[] { "strength", "ringRadius", "ringWidth" }.All(id => definition.Parameters.Single(p => p.Id == id).DisplayNameKey is not null) &&
                definition.Parameters.All(p => p.Type != "texture" && !p.Id.Contains("texture", StringComparison.OrdinalIgnoreCase)),
                $"{definition.Name} has Strength / Ring Radius / Ring Width and no texture parameter (textures come through materials).");
        }
        Require(cpu.InputPorts!.Single().Id == "material" && cpu.InputPorts!.Single().PortType == "Material",
            "The CPU Distortion Renderer has a Material pin.");

        // + Add Renderer offers it where its card is declared, and nowhere else.
        var all = GraphNodeDefinition.All;
        string Label(RendererCard card) => card.Name;
        var cpuMenu = RendererCardContext.Offered(all, RendererCardContext.CpuParticle, Label);
        var directMenu = RendererCardContext.Offered(all, RendererCardContext.DirectDraw, Label);
        Require(cpuMenu.Contains(cpu) && directMenu.Contains(cpu) && !cpuMenu.Contains(gpu) && !directMenu.Contains(gpu) &&
            cpuMenu[0].TypeName == "CpuParticleSpriteDraw" && CpuParticleSchema.IsRibbonRenderer(cpuMenu[^1].Kind),
            "CPU and Direct Draw menus offer the CPU / Direct Distortion Renderer, sprite first and ribbon last.");
        Require(DirectDrawSchema.Card(cpu.Kind)?.Name == "Direct Distortion Renderer", "A Direct Draw accepts the distortion card.");

        // The GPU step type picks the GPU card's node, named by the card.
        var gpuGraph = GpuSample(out var gpuNode);
        var renderer = gpuNode.ChildGraph!.Nodes.Single(node => GpuRenderGraph.IsRenderer(node.Kind));
        var state = GpuParticleEditorService.ReadState(gpuNode);
        var flow = state.Program.Flow.Single(item => item.Kind == FlowKind.RenderSprite);
        Require(renderer.Kind == gpu.Kind && renderer.Name == "GPU Distortion Renderer" &&
            GpuParticleEditorService.RendererTypeName(state, flow) == "GPU Distortion Renderer" &&
            renderer.ChildGraph is { Nodes.Count: > 0 },
            "A Distortion step has a GPU Distortion Renderer node with its Render Graph.");
        GpuRenderGraph.Validate(gpuNode);
        _ = gpuGraph;
    }

    private static double Default(GraphNodeDefinition definition, string id) =>
        definition.Parameters.Single(p => p.Id == id).DefaultValue.GetDouble();

    private static JsonElement CpuDraw(GraphSnapshot graph)
    {
        var package = SpawnableGroupPackage.Compile(graph);
        using var scene = JsonDocument.Parse(package.RootRenderConfiguration);
        return scene.RootElement.GetProperty("cpuParticles").EnumerateArray().Single().Clone();
    }

    private static void RequireDistortion(JsonElement item, string label, double strength = 0.03)
    {
        var settings = item.GetProperty("distortion");
        Require(item.GetProperty("target").GetString() == "distortion" &&
            settings.GetProperty("strength").GetDouble() == strength &&
            settings.GetProperty("ringRadius").GetDouble() == 0.65 &&
            settings.GetProperty("ringWidth").GetDouble() == 0.25 &&
            item.GetProperty("renderGraph").ValueKind != JsonValueKind.Null,
            $"{label} carries target, strength, ringRadius, ringWidth and its Render Graph: {item.GetRawText()}");
    }

    private static void RequireNormal(JsonElement item, string label)
    {
        var normal = item.GetProperty("distortion").GetProperty("normalTexture");
        Require(normal.GetProperty("name").GetString() == "Normal" && normal.GetProperty("path").GetString() == NormalTexture &&
            item.GetProperty("materials")[0].GetProperty("path").GetString() == MaterialPath &&
            item.GetProperty("textures").EnumerateArray().Any(texture => texture.GetProperty("name").GetString() == "Normal"),
            $"{label} binds its Engine Material's Normal texture: {item.GetRawText()}");
    }

    private static void Cpu()
    {
        var item = CpuDraw(CpuSample(out var system));
        RequireDistortion(item, "CPU Distortion Renderer");
        Require(item.GetProperty("kind").GetString() == "distortion" && item.GetProperty("nodeId").GetGuid() == system.Id &&
            !item.GetProperty("distortion").TryGetProperty("normalTexture", out _) &&
            !item.TryGetProperty("materials", out _) && !item.TryGetProperty("textures", out _),
            "Without a material the CPU card draws the built-in ring.");
        // No sprite fields: a runtime without distortion support rejects the draw instead of drawing coloured quads.
        Require(!item.TryGetProperty("material", out _) && !item.TryGetProperty("blendMode", out _) &&
            !item.TryGetProperty("drawScale", out _), "A distortion draw is not readable as a sprite.");

        RequireNormal(CpuDraw(CpuSample(out _, material: true)), "CPU Distortion Renderer");
        var custom = CpuDraw(CpuSample(out _, parameters: [new("strength", "float", JsonSerializer.SerializeToElement(0.1))]));
        Require(custom.GetProperty("distortion").GetProperty("strength").GetDouble() == 0.1, "Strength reaches the payload.");
    }

    private static void Direct()
    {
        var graph = DirectSample(out var draw);
        CpuParticleSchema.ValidateContext(graph);
        var item = CpuDraw(graph);
        RequireDistortion(item, "Direct Distortion Renderer");
        Require(item.GetProperty("kind").GetString() == "distortion" && item.GetProperty("nodeId").GetGuid() == draw.Id &&
            item.GetProperty("drawMatrixRowNodeIds").GetArrayLength() == 4,
            "A Direct Draw lowers its distortion card into a one-particle CPU distortion draw with its Draw Matrix.");
        RequireNormal(CpuDraw(DirectSample(out _, material: true)), "Direct Distortion Renderer");
    }

    private static JsonElement GpuBinding(GraphSnapshot graph)
    {
        using var payload = JsonDocument.Parse(SpawnableGroupPackage.Compile(graph).RootGpuPrograms);
        return payload.RootElement.GetProperty("programs")[0].GetProperty("delivery").GetProperty("rendererBindings")
            .EnumerateArray().Single().Clone();
    }

    private static void Gpu()
    {
        var binding = GpuBinding(GpuSample(out _));
        RequireDistortion(binding, "GPU Distortion Renderer");
        var outputs = JsonNode.Parse(binding.GetProperty("renderGraph").GetRawText())!["outputs"]!.AsArray()
            .Select(output => (string)output!["id"]!).ToArray();
        Require(binding.GetProperty("renderer").GetString() == DistortionRendererCompilation.GpuRendererId &&
            binding.GetProperty("material").GetString() == DistortionRendererCompilation.GpuRendererId &&
            outputs.Order().SequenceEqual(["color", "position", "right", "size", "up"]) &&
            !binding.GetProperty("distortion").TryGetProperty("normalTexture", out _),
            "The GPU card packages builtin:distortion with the sprite Render Graph outputs: " + binding.GetRawText());
        var withMaterial = GpuBinding(GpuSample(out _, material: true));
        RequireNormal(withMaterial, "GPU Distortion Renderer");
        Require(withMaterial.GetProperty("material").GetString() == "builtin:engine-material",
            "With an Engine Material the GPU binding names the engine material.");
    }

    private static void RequireRejected(Func<object> compile, string expected, string label)
    {
        try
        {
            compile();
        }
        catch (Exception error) when (error.ToString().Contains(expected, StringComparison.Ordinal))
        {
            return;
        }
        throw new InvalidOperationException($"{label} must be rejected with '{expected}'.");
    }

    private static void Rejections()
    {
        RequireRejected(() => SpawnableGroupPackage.Compile(CpuSample(out _, material: true, normal: false)),
            "needs a texture parameter named 'Normal'", "A CPU card whose Engine Material has no Normal texture");
        RequireRejected(() => SpawnableGroupPackage.Compile(GpuSample(out _, material: true, normal: false)),
            "needs a texture parameter named 'Normal'", "A GPU card whose Engine Material has no Normal texture");
        RequireRejected(() => SpawnableGroupPackage.Compile(CpuSample(out _, parameters: [new("strength", "float", JsonSerializer.SerializeToElement(-0.1))])),
            "Strength must be between 0", "A negative strength");
        RequireRejected(() => SpawnableGroupPackage.Compile(CpuSample(out _, parameters: [new("ringRadius", "float", JsonSerializer.SerializeToElement(1.5))])),
            "Ring Radius must be between 0 and 1", "A ring radius over 1");
        RequireRejected(() => SpawnableGroupPackage.Compile(CpuSample(out _, parameters: [new("ringWidth", "float", JsonSerializer.SerializeToElement(0.0))])),
            "Ring Width must be greater than 0", "A zero ring width");
        // Particle material links have no material to drive.
        var link = new ParticleMaterialBinding(Guid.NewGuid(), "Age");
        RequireRejected(() => SpawnableGroupPackage.Compile(CpuSample(out _, parameters:
            [new(ParticleMaterialBindings.ParameterId, "Particle material links", ParticleMaterialBindings.Write(null, [link]))])),
            DistortionRendererCompilation.MaterialLinksUnsupported, "CPU particle material links");
        GpuSample(out var gpu);
        var flowId = GpuParticleEditorService.ReadState(gpu).Program.Flow.Single(item => item.Kind == FlowKind.RenderSprite).Id;
        var linked = gpu with
        {
            Parameters = [.. (gpu.Parameters ?? []).Where(p => p.Id != ParticleMaterialBindings.ParameterId),
                new(ParticleMaterialBindings.ParameterId, "Particle material links",
                    ParticleMaterialBindings.Write(gpu.Parameters, [link with { RendererId = flowId }], flowId))]
        };
        RequireRejected(() => SpawnableGroupPackage.Compile(new GraphSnapshot([linked], []) { AutoDestroyWhenIdle = false }),
            DistortionRendererCompilation.MaterialLinksUnsupported, "GPU particle material links");
        // A Procedural Material is not a normal map.
        var procedural = Node("ProceduralMaterial");
        CpuSample(out var system);
        var pin = CpuParticleSchema.PortId(system.ChildGraph!.Nodes.Single(node => CpuParticleSchema.IsRendererInput(node.Kind)).Id);
        RequireRejected(() => SpawnableGroupPackage.Compile(new GraphSnapshot([procedural, system],
                [new(procedural.Id, system.Id, pin, "value")]) { AutoDestroyWhenIdle = false }),
            "A Procedural Material is not supported", "A Procedural Material on the CPU card");
    }
}
