using System.Text.Json;
using LiberaFx.Models.Graph;
using LiberaFx.Converter.Cpu;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.Sprite;

namespace LiberaFx.Tests;

// #181: a GPU Ribbon Renderer takes its look through its Material pin on the GPU Particle: nothing (the built-in strip),
// one Engine Material (the strips drawn as a surface with it) or a Procedural Material (it runs in the strip's pixels, #341).
public static partial class TopologyLayerTests
{
    /// <summary>The Unreal fixture's Engine Material for a GPU ribbon surface (LiberaGpuTopologyTests).</summary>
    public const string RibbonSurfaceMaterial = "/Game/LiberaTests/M_RibbonSurface";

    /// <summary><paramref name="graph"/> (a GPU particle with a Ribbon card) with <paramref name="material"/> on the card's Material pin.</summary>
    internal static GraphSnapshot WithGpuRibbonMaterial(GraphSnapshot graph, GraphNodeSnapshot material)
    {
        var nodes = graph.Nodes.ToList();
        var index = nodes.FindIndex(node => TopologyLayer.IsGpuParticleProducer(node.Kind));
        var gpu = nodes[index];
        var child = GpuRenderGraph.Synchronize(gpu.ChildGraph, GpuParticleEditorService.ReadState(gpu), gpu.Id);
        var card = child.Nodes.Single(node => node.Kind == RibbonRendererSchema.GpuKind);
        if (RendererInputs.OuterPin(child, card.Id, RendererInputs.MaterialPort) is null)
        {
            // The editor adds a card's renderer inputs when the card is added; this test graph builds the card by hand.
            var (inputs, wires) = RendererInputs.Create(card);
            child = child with { Nodes = [.. child.Nodes, .. inputs], Connections = [.. child.Connections, .. wires] };
        }
        var pin = RendererInputs.OuterPin(child, card.Id, RendererInputs.MaterialPort)
            ?? throw new InvalidOperationException("The GPU Ribbon Renderer has no Material pin.");
        nodes[index] = gpu with { ChildGraph = child };
        nodes.Add(material);
        return graph with { Nodes = nodes, Connections = [.. graph.Connections, new(material.Id, gpu.Id, pin, "value")] };
    }

    internal static GraphNodeSnapshot RibbonEngineMaterial(string path = RibbonSurfaceMaterial)
    {
        var definition = GraphNodeDefinition.All.Single(item => item.TypeName == "EngineMaterial");
        var schema = RenderNodeSchema.EncodeMaterials([new EngineMaterial(0, path, Path.GetFileName(path), [])]);
        return new GraphNodeSnapshot(Guid.NewGuid(), definition.Kind, "Ribbon material", -300, 0, definition.PortType,
            definition.PortCategory, Parameters: [new("materialSchema", "string", JsonSerializer.SerializeToElement(schema))]);
    }

    // A Procedural Material sampling a Procedural Texture (its default recipe reads texture slot 0).
    internal static GraphSnapshot WithGpuRibbonProceduralMaterial(GraphSnapshot graph, out GraphNodeSnapshot material)
    {
        var definition = GraphNodeDefinition.All.Single(item => item.TypeName == "ProceduralMaterial");
        var textureDefinition = GraphNodeDefinition.All.Single(item => item.TypeName == "ProceduralTexture");
        material = new GraphNodeSnapshot(Guid.NewGuid(), definition.Kind, "Ribbon pixels", -300, 0, definition.PortType, definition.PortCategory);
        var texture = new GraphNodeSnapshot(Guid.NewGuid(), textureDefinition.Kind, "Ribbon texture", -500, 0,
            textureDefinition.PortType, textureDefinition.PortCategory);
        var wired = WithGpuRibbonMaterial(graph, material);
        return wired with { Nodes = [.. wired.Nodes, texture], Connections = [.. wired.Connections, new(texture.Id, material.Id, "texture0", "value")] };
    }

    /// <summary>The graph with its GPU Ribbon Renderer's exposure compensation set (docs/design/fluid-3d.md §5.3).</summary>
    internal static GraphSnapshot WithExposureCompensation(GraphSnapshot graph, double value) => graph with
    {
        Nodes = [.. graph.Nodes.Select(node => node.ChildGraph is not { } child || !TopologyLayer.IsGpuParticleProducer(node.Kind) ? node : node with
        {
            ChildGraph = child with
            {
                Nodes = [.. child.Nodes.Select(card => card.Kind != RibbonRendererSchema.GpuKind ? card : card with
                    { Parameters = [.. card.Parameters ?? [], new("exposureCompensation", "float", JsonSerializer.SerializeToElement(value))] })]
            }
        })]
    };

    private static void VerifyGpuRibbonMaterials()
    {
        var trail = Node(TopologyLayer.TrailKind, new NodeParameterSnapshot("points", "int", JsonSerializer.SerializeToElement(16)));
        // Without a material the card's exposure compensation is delivered; with one the material decides.
        var plain = GpuTopologyDraws(WithExposureCompensation(GpuParticles(trail), .75), out _).EnumerateArray().Single();
        Require(plain.GetProperty("exposureCompensation").GetDouble() == .75, "A GPU ribbon without a material carries its exposure compensation: " + plain);
        Require(!GpuTopologyDraws(GpuParticles(trail), out _).EnumerateArray().Single().TryGetProperty("exposureCompensation", out _) &&
                !GpuTopologyDraws(WithExposureCompensation(WithGpuRibbonMaterial(GpuParticles(trail), RibbonEngineMaterial()), .75), out _)
                    .EnumerateArray().Single().TryGetProperty("exposureCompensation", out _),
            "A GPU ribbon that follows the exposure, or has a material, carries none.");
        try
        {
            GpuTopologyDraws(WithExposureCompensation(GpuParticles(trail), 1.5), out _);
            throw new InvalidOperationException("A GPU ribbon with an exposure compensation above 1 was packaged.");
        }
        catch (InvalidDataException error) when (error.Message.Contains("exposure compensation", StringComparison.Ordinal)) { }
        var engine = GpuTopologyDraws(WithGpuRibbonMaterial(GpuParticles(trail), RibbonEngineMaterial()), out _).EnumerateArray().Single();
        Require(engine.GetProperty("material").GetString() == SpriteMaterial.Engine &&
                engine.GetProperty("materials").EnumerateArray().Single().GetProperty("path").GetString() == RibbonSurfaceMaterial &&
                !engine.TryGetProperty("proceduralMaterial", out _),
            "An Engine Material on a GPU Ribbon's Material pin draws its strips as a surface with it: " + engine);
        var procedural = GpuTopologyDraws(WithGpuRibbonProceduralMaterial(GpuParticles(trail), out var pixels), out _).EnumerateArray().Single();
        Require(procedural.GetProperty("material").GetString() == SpriteMaterial.Procedural &&
                procedural.GetProperty("proceduralMaterial").GetGuid() == pixels.Id && !procedural.TryGetProperty("materials", out _),
            "A Procedural Material on a GPU Ribbon's Material pin names its resource: " + procedural);
        // #562, #647: a CPU ribbon without a material has a plain Procedural Material, which takes the exposure out.
        foreach (var amount in new[] { 0, .75, 1.5 })
        {
            var ribbon = MaterialParameterFixtures.CpuRibbon(new NodeParameterSnapshot("exposureCompensation", "float", JsonSerializer.SerializeToElement(amount)));
            var text = "";
            try { text = System.Text.Encoding.UTF8.GetString(SpawnableGroupPackage.Compile(ribbon).RootRenderConfiguration.AsSpan()); }
            catch (InvalidDataException error) when (amount > 1 && error.Message.Contains("exposure compensation", StringComparison.Ordinal)) { continue; }
            Require(amount <= 1 && text.Contains("builtin:procedural-material", StringComparison.Ordinal), $"A CPU ribbon with an exposure compensation of {amount}: {text}");
        }
        // Two engine materials cannot texture one surface.
        var two = RenderNodeSchema.EncodeMaterials([new EngineMaterial(0, "/Game/M_A", "M_A", []), new EngineMaterial(1, "/Game/M_B", "M_B", [])]);
        var pair = RibbonEngineMaterial() with { Parameters = [new("materialSchema", "string", JsonSerializer.SerializeToElement(two))] };
        try
        {
            GpuTopologyDraws(WithGpuRibbonMaterial(GpuParticles(trail), pair), out _);
            throw new InvalidOperationException("A GPU Ribbon with two engine materials was packaged.");
        }
        catch (InvalidDataException error) when (error.Message.Contains("exactly one material", StringComparison.Ordinal)) { }
    }

    // Engine fixtures: a GPU Trail drawn with an Engine Material (a surface) and with a Procedural Material.
    private static IEnumerable<(string Name, GraphSnapshot Graph)> GpuRibbonMaterialFixtures(GraphNodeSnapshot trail) =>
    [
        ("gpu-ribbon-engine", WithGpuRibbonMaterial(GpuParticles(trail), RibbonEngineMaterial())),
        ("gpu-ribbon-engine-long", WithGpuRibbonMaterial(GpuParticles(trail, capacity: 8192), RibbonEngineMaterial())), // room for 139,264 quads
        ("gpu-ribbon-procedural", WithGpuRibbonProceduralMaterial(GpuParticles(trail), out _))
    ];
}
