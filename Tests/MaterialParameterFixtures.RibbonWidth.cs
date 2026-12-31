using LiberaFx.Converter.Cpu;
using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.Project;
using LiberaFx.Services.Samples;

namespace LiberaFx.Tests;

// #378: a GPU ribbon is as wide as its Size says, like a CPU ribbon. ribbon-width-*.lfxp (--topology-fixtures) each hold one
// white ribbon of Size 0.4 that rises from the origin along +Y and faces the camera (particles joined by birth). Unreal's
// Libera.Editor.GpuRibbonMaterial, Unity's LiberaGpuRibbonMaterialVerification and Godot's gpu_ribbon_material_smoke measure each
// one in a flat picture:
//   cpu             the CPU ribbon the others must equal
//   gpu-strip       nothing on Material: the built-in strip
//   gpu-engine      an Engine Material: the strips as a surface
//   gpu-procedural  a Procedural Material (particle colour)
//   slant-*         #494: the same with a Width Direction (3, 0, 4) in the ribbon's Render Graph, so 0.6 of the width is across
//                   the picture: 0.24 m (cpu, gpu-strip, and gpu-procedural for the surface)
//   attributes-cpu  #517: the Render Graph takes the width 0.4 and the colour white from two custom attributes of the particles, which
//                   are red and 1.5 wide themselves. The checks count green, so a red ribbon has no width
//   wired-*         #562: wires to the card's Width (a sixth of the time, so half after 3 seconds: 0.2 m) and Tint (half of the red)
internal static partial class MaterialParameterFixtures
{
    internal static IEnumerable<(string Name, GraphSnapshot Graph)> RibbonWidths()
    {
        foreach (var (name, material) in new[]
                 {
                     ("cpu", null), ("gpu-strip", null), ("gpu-engine", TopologyLayerTests.RibbonEngineMaterial()),
                     ("gpu-procedural", ProceduralGraph.WithRecipe(Node("ProceduralMaterial"), Pixel(37))),
                     ("slant-cpu", null), ("slant-gpu-strip", null),
                     ("slant-gpu-procedural", ProceduralGraph.WithRecipe(Node("ProceduralMaterial"), Pixel(37))), ("attributes-cpu", null),
                     ("wired-cpu", null), ("wired-gpu-strip", null)
                 })
        {
            var owner = Node("OwnerMatrix");
            var (system, pin, layer) = ParticleRibbon(!name.EndsWith("cpu", StringComparison.Ordinal), Node("TopologyChain"), 1);
            if (name.StartsWith("slant", StringComparison.Ordinal))
                system = Changed(system, RibbonRendererSchema.Is, card => Constant(card, "widthDirection",
                    Node("FloatX3", Parameter("value", "vector3", new double[] { 3, 0, 4 }))));
            if (name == "attributes-cpu") system = AttributeRibbon(system);
            if (name.StartsWith("wired", StringComparison.Ordinal))
            {
                yield return ("ribbon-width-" + name, Wired(system, layer));
                continue;
            }
            var edges = new List<GraphConnectionSnapshot> { new(owner.Id, system.Id, "drawMatrix", "value") };
            if (material is not null) edges.Add(new(material.Id, system.Id, pin, "value"));
            yield return ("ribbon-width-" + name, new GraphSnapshot(material is null ? [owner, layer, system] : [owner, layer, system, material], edges)
                { AutoDestroyWhenIdle = false });
        }
    }

    /// <summary>A CPU ribbon without a material, with <paramref name="settings"/> on its card.</summary>
    internal static GraphSnapshot CpuRibbon(params NodeParameterSnapshot[] settings)
    {
        var (system, _, layer) = ParticleRibbon(false, Node("TopologyChain"), 1, settings);
        return new([layer, system], []);
    }

    // The card in a Direct Draw, which has pins for Width and Tint: a sixth of the time in seconds, and half of the red.
    private static GraphSnapshot Wired(GraphNodeSnapshot system, GraphNodeSnapshot layer)
    {
        var card = system.ChildGraph!.Nodes.Single(node => RibbonRendererSchema.Is(node.Kind));
        system = system with { ChildGraph = system.ChildGraph with
        {
            Nodes = [.. system.ChildGraph.Nodes.Where(node => node != card)],
            Connections = [.. system.ChildGraph.Connections.Where(edge => edge.TargetNodeId != card.Id)]
        } };
        var own = Node(RibbonRendererSchema.CpuKindName, [.. card.Parameters!]); // the colour of the particles, red
        GraphNodeSnapshot time = Node("Time"), part = Node("Multiply", Parameter("b", "float", 1 / 6.0)), half = Node("FloatX4", Parameter("value", "vector4", new double[] { 0.5, 1, 1, 1 }));
        return RibbonTestGraphs.Direct(new([layer, system, own, time, part, half],
            [new(time.Id, part.Id, "a"), new(part.Id, own.Id, "width"), new(half.Id, own.Id, "tint")])) with { AutoDestroyWhenIdle = false };
    }

    private static GraphNodeSnapshot AttributeRibbon(GraphNodeSnapshot system)
    {
        const string width = "Thread width", color = "Thread color";
        (string Pin, GraphNodeSnapshot Node)[] born =
        [
            ("size", Node("FloatX2", Parameter("value", "vector2", new[] { 1.5, 1.5 }))),
            (ParticleAttributeFixtures.Pin(width), Node("Float", Parameter("value", "float", 0.4))),
            (ParticleAttributeFixtures.Pin(color), Node("Color", Parameter("value", "color", new double[] { 1, 1, 1, 1 })))
        ];
        system = Changed(system, kind => CpuParticleSchema.Name(kind) == "CpuParticleSpawn", stage =>
        {
            var inside = stage.ChildGraph!;
            var output = inside.Nodes.Single(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleAttributesOutput");
            return stage with { ChildGraph = inside with
            {
                Nodes = [.. inside.Nodes, .. born.Select(item => item.Node)],
                Connections = [.. inside.Connections.Where(edge => edge.TargetNodeId != output.Id || edge.TargetPortId != "size"),
                    .. born.Select(item => new GraphConnectionSnapshot(item.Node.Id, output.Id, item.Pin, null))]
            } };
        });
        GraphNodeSnapshot Read(string name, string type) =>
            Node(RenderGraphSchema.ParticleCustomKind, Parameter("attribute", "string", name), Parameter("type", "string", type));
        system = Changed(system, RibbonRendererSchema.Is, card => FromAttribute(FromAttribute(card, "size", Read(width, "Float"), Node("ScalarToVector2")),
            "color", Read(color, "Color")));
        return ParticleAttributeFixtures.With(system, (Custom, "Float"), (width, "Float"), (color, "Color"));
    }

    // One output of the card's Render Graph from a custom attribute, through the node `into` when the types differ.
    private static GraphNodeSnapshot FromAttribute(GraphNodeSnapshot card, string port, GraphNodeSnapshot read, GraphNodeSnapshot? into = null)
    {
        card = Constant(card, port, into ?? read);
        var graph = card.ChildGraph!;
        return card with { ChildGraph = into is null
            ? graph with { Connections = [.. graph.Connections.Select(wire => wire.SourceNodeId == read.Id ? wire with { SourcePortId = "value" } : wire)] }
            : graph with { Nodes = [.. graph.Nodes, read], Connections = [.. graph.Connections, new(read.Id, into.Id, "a", "value")] } };
    }

    /// <summary>#507: a card of GPU particles reads an attribute for its width or its colour. One that the GPU Particle does not have is refused,
    /// with the name of the card (#517).</summary>
    internal static void VerifyGpuRibbonAttributes()
    {
        foreach (var port in new[] { "", "size", "color", "gone" })
        {
            var (system, _, layer) = ParticleRibbon(true, Node("TopologyChain"), 1);
            GraphNodeSnapshot Read(AttributeDeclaration attribute) =>
                Node(RenderGraphSchema.ParticleCustomKind) with { Parameters = RenderParticleCustomSchema.Choose(null, attribute.Id, attribute.Type) };
            system = Changed(system, RibbonRendererSchema.Is, card => port switch
            {
                "size" => FromAttribute(card, port, Read(new(Custom, GpuType.Float)), Node("ScalarToVector2")),
                "gone" => FromAttribute(card, "size", Read(new("Gone", GpuType.Float)), Node("ScalarToVector2")),
                "color" => FromAttribute(card, port, Read(Tint), Node("Vector4ToColor")),
                _ => card
            } with { Name = "Silk thread" });
            var message = "";
            try { SpawnableGroupPackage.Compile(new GraphSnapshot([layer, system], [])); }
            catch (InvalidDataException error) { message = error.Message; }
            if (port != "gone" ? message.Length > 0 : !message.Contains("does not have", StringComparison.Ordinal) || !message.Contains("'Silk thread'", StringComparison.Ordinal))
                throw new InvalidOperationException($"A GPU ribbon whose {(port.Length == 0 ? "graph reads no attribute" : port + " is an attribute")}: '{message}'");
        }
    }

    /// <summary>The samples that draw GPU ribbons, which #378 made half as wide: each needed a new Width multiplier. A
    /// Direct Ribbon Renderer counts too when it draws GPU particles.</summary>
    internal static void VerifyGpuRibbonSamples()
    {
        string[] expected = ["GpuFireworks"];
        var generated = ParticleSamples.Names.Where(name => HasGpuRibbon(ParticleSamples.Create(name))).Order(StringComparer.Ordinal).ToArray();
        if (!generated.SequenceEqual(expected)) throw new InvalidOperationException("Generated samples with a GPU ribbon: " + string.Join(", ", generated));
        var files = Directory.GetFiles(Path.Combine(AppContext.BaseDirectory, "Assets", "Samples"), "*" + ProjectFileService.FileExtension);
        var shipped = files.Where(file =>
        {
            using var stream = new MemoryStream(File.ReadAllBytes(file)); // in memory: a pending file read would wait for this thread for ever
            return HasGpuRibbon(ProjectDocumentReader.LoadAsync(stream).GetAwaiter().GetResult().Graph);
        }).Select(Path.GetFileNameWithoutExtension).Order(StringComparer.Ordinal).ToArray();
        if (!shipped.SequenceEqual(expected))
            throw new InvalidOperationException($"Of {files.Length} shipped samples these have a GPU ribbon: " + string.Join(", ", shipped));
    }

    private static bool HasGpuRibbon(GraphSnapshot graph)
    {
        var package = SpawnableGroupPackage.Compile(graph);
        return package.Templates.Select(template => template.GpuPrograms).Append(package.RootGpuPrograms)
            .Any(programs => programs.AsSpan().IndexOf("\"topologyDraws\":[{"u8) >= 0);
    }
}
