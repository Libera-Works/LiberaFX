using System.Text.Json;
using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Graph;
using LiberaFx.Converter.Cpu;
using LiberaFx.Services.Gpu;

namespace LiberaFx.Services.Samples;

// #149 glowing trails (docs/site/ribbon-renderer.md): several swirling heads, each leaving a glowing trail that keeps a
// fixed length (Topology Trail: Max Length) and a texture pinned to the world (UV mode Tile (World)), thinner and dimmer
// toward its tail (the card's Render Graph). Normalized Age runs along a ribbon from the newest point to
// the oldest. The CPU trail is a Glowing Line (GlowingLineMaterial). Bright head sprites and sparks complete the look.
//   CpuGlowTrails: six CPU particles ride and circle the Loop curve (Follow Curve); sparks are born along the loop.
//   Its GPU twin was GpuGlowTrails until #368; the checks still play it (Tests/TwinFixtures.cs).
public static partial class ParticleSamples
{
    // A computed property: Names (another part of this class) reads it while its own static fields initialise.
    public static IReadOnlyList<string> GlowTrailNames => ["CpuGlowTrails"];

    private const string GlowTopology = "Glow";
    private const double GlowMaxLength = 2.5;
    private const double GlowRepeat = .6;

    /// <summary>White everywhere, so it draws the particle's colour, added to what is behind it.</summary>
    internal static readonly ProceduralRecipe PlainGlowMaterial = ProceduralResourceSchema.Default("ProceduralMaterial") with
    {
        Operations = [Pixel(1, 0, 0, [1, 1, 1, 1])], OutputRegister = 1, Blend = "additive"
    };

    private static GraphSnapshot GlowTrails()
    {
        var root = new Builder();
        var heads = GlowHeadsCpu(root);
        root.System(false, 0, 120, .6, [2.5, 1.6, .6, 1], pointSet: CurvePointSet,
            name: "Sparks", size: .03);
        root.AddChild(GraphLayers.AttributeLayerKind, "Attribute Graph", CurveAttributes());
        root.Comment("CpuGlowTrails · Topology Trail (Max Length) → CPU Ribbon Renderer (Tile (World))\n" +
            "Six heads ride the Point Set Loop and circle it (Follow Curve). The particle's Topology graph keeps a Trail of each " +
            "head's path with Max Length 2.5 m, so every trail is as long as the others whatever the head's speed, and the tail " +
            "is cut smoothly. The CPU Ribbon Renderer uses UV mode Tile (World): the texture stays where it was laid down " +
            "instead of sliding with the head. Its Render Graph multiplies the alpha by 1 − Normalized Age (0 at the head, 1 at the tail end): that is the heat of the light. " +
            "The width stays the same. The material is Glowing Line: across the trail it goes from a white core over a light color to the full color and ends softly, " +
            "and its step Cooling down turns the heat into color: white and yellow at the head, then gold and orange, dark red at the tail.\n" +
            "6 個の光の頭が Point Set「Loop」に沿って、そのまわりを回りながら進みます（Follow Curve）。パーティクルの Topology Graph の Trail は " +
            "最大の長さ 2.5 m で、頭の速さによらず同じ長さを保ち、末尾はなめらかに切れます。CPU Ribbon Renderer の UV モードは「タイル（ワールド）」で、" +
            "テクスチャは置かれた場所にとどまり、頭といっしょに流れません。Render Graph はアルファに 1 − Normalized Age（頭で 0、末尾で 1）を掛けます。これが光の熱です。幅は変えません。" +
            "マテリアルは「光る線」です。軌跡を横切る方向に、中央の白から明るい色、本来の色へと変わり、ふちはなめらかに消えます。「Cooling down」が熱を色に変えます。頭は白と黄色、次に金とオレンジ、末尾は暗い赤です。");
        var line = root.AddProcedural("ProceduralMaterial", "Glowing line", GlowingLineMaterial.Create([1, .5f, .14f], soft: GlowingLineMaterial.SoftEnds.None, cooling: true));
        return WithTrailMaterial(WithGlowTrail(root.Graph, heads, RibbonRendererSchema.CpuKindName), heads, line) with { AutoDestroyWhenIdle = false };
    }

    internal static GraphSnapshot WithTrailMaterial(GraphSnapshot graph, Guid heads, Guid material)
    {
        var particle = graph.Nodes.Single(node => node.Id == heads).ChildGraph!;
        var card = particle.Nodes.Single(node => RibbonRendererSchema.Is(node.Kind));
        return graph with { Connections = [.. graph.Connections, new(material, heads, RendererInputs.OuterPin(particle, card.Id, RendererInputs.MaterialPort)!, "value")] };
    }

    // Six long-lived CPU particles spread along the Loop curve; Update rides and circles it (Follow Curve). Bright additive
    // sprites mark the heads.
    private static Guid GlowHeadsCpu(Builder root)
    {
        var spawn = new Builder();
        var entry = spawn.Add("CpuParticleStageEvent", "Spawn");
        var spawnOut = spawn.Add("CpuParticleAttributesOutput", "Spawn output");
        spawn.Wire(entry, spawnOut, "signal", "then");
        var sample = spawn.Add("PointSetSample", "Spread along the loop", ("pointSet", "string", CurvePointSet), ("domain", "string", "uniform"));
        var read = spawn.Add("PointSetRead", "Curve attributes");
        spawn.Wire(sample, read, "location", "location");
        var emitterIn = spawn.Add("CpuParticleEmitterInput", "Emitter input");
        var place = spawn.Add("TransformPoint", "Move with the emitter");
        spawn.Wire(read, place, "point", "Position");
        spawn.Wire(emitterIn, place, "matrix", "matrix");
        spawn.Wire(place, spawnOut, "position", "value");
        spawn.Wire(sample, spawnOut, "location", "location");
        spawn.Wire(spawn.Add("Float", "Long life", ("value", "float", 1000d)), spawnOut, "life");
        spawn.Wire(spawn.Add("FloatX2", "Head size", ("value", "vector2", new double[] { .26, .26 })), spawnOut, "size");
        spawn.Wire(spawn.Add("Color", "Head colour", ("value", "color", new double[] { 3, 2.4, 1.2, 1 })), spawnOut, "color");

        var update = new Builder();
        var tick = update.Add("CpuParticleStageEvent", "Update");
        var updateOut = update.Add("CpuParticleAttributesOutput", "Update output");
        var attributes = update.Add("CpuParticleAttributesInput", "Particle attributes");
        var follow = update.Add("PointSetCurveFollow", "Ride and circle the loop", ("pointSet", "string", CurvePointSet), ("end", "string", "loop"),
            ("start", "float", 0d), ("speed", "float", .12), ("radius", "float", .45), ("angularSpeed", "float", 200d), ("phase", "float", 0d));
        update.Wire(tick, follow, "signal", "then");
        update.Wire(attributes, follow, "location", "location");
        update.Wire(attributes, follow, "age", "age");
        update.Wire(follow, updateOut, "signal", "then");

        var particle = new Builder();
        particle.AddChild("CpuParticleSpawn", "Spawn", spawn.Graph);
        particle.AddChild("CpuParticleUpdate", "Update", update.Graph);
        var sprite = GraphNodeDefinition.All.Single(item => item.TypeName == "CpuParticleSpriteDraw");
        var material = particle.Add("CpuParticleInputMaterial", "Material");
        var draw = particle.AddChild("CpuParticleSpriteDraw", "Head glow", RenderGraphSchema.CreateDefault(sprite.Kind));
        particle.Wire(material, draw, "material", "value");
        var heads = root.AddChild("CpuParticle", "Glow heads", particle.Graph, ("capacity", "int", 16), ("burst", "int", 6), ("rate", "float", 0d));
        var texture = root.Add("ProceduralTexture", "Head glow texture");
        var procedural = root.Add("ProceduralMaterial", "Head glow material", ("blend", "string", "additive"));
        root.Wire(texture, procedural, "texture0", "value");
        root.Wire(procedural, heads, CpuParticleSchema.PortId(material), "value");
        return heads;
    }

    // A GPU Particle with the given Spawn and Update programs, an Emission (rate + burst) and one Sprite renderer.
    internal static Guid GlowGpuParticle(Builder root, string name, uint capacity, double rate, double burst, string spawn, string update, params AttributeDeclaration[] own)
    {
        List<AttributeDeclaration> attributes = [.. ParticleAbi.Attributes, .. own];
        var options = new DslLoweringOptions { AttributeDeclarations = attributes };
        return GlowGpuParticle(root, name, capacity, rate, burst, attributes, [GpuDsl.Compile(spawn, "spawn", KernelStage.Spawn, options: options), GpuDsl.Compile(update, "update", KernelStage.Update, options: options)], []);
    }

    /// <param name="groups">The Graph Groups that the kernels use.</param>
    private static Guid GlowGpuParticle(Builder root, string name, uint capacity, double rate, double burst, List<AttributeDeclaration> attributes, List<KernelGraph> kernels, IReadOnlyList<GraphNodeSnapshot> groups)
    {
        var program = GpuSamples.CreateEmitter(capacity) with
        {
            Attributes = attributes,
            Id = "glow" + name.Replace(" ", string.Empty, StringComparison.Ordinal),
            Kernels = kernels
        };
        var state = new GpuEditorState
        {
            Program = program,
            RendererSettings = new() { ["renderStep"] = new(SizeScale: 1) }
        };
        var emission = ParticleEmission.Create(Guid.NewGuid(), rate, burst);
        var child = new GraphSnapshot([emission, .. groups], []);
        state = GpuParticleEditorService.WithEmissionDefaults(state, child);
        return root.AddChild("GpuParticle", name, child,
            (GpuParticleEditorService.ParameterId, "gpuState", JsonSerializer.SerializeToElement(state, GpuParticleEditorService.Json)));
    }

    // The particle's Topology graph keeps a Trail of each particle (Max Length) named ◆ Glow; a Ribbon Renderer card of
    // the given kind in its Flow draws it with Tile (World) UVs and a Render Graph that tapers it along its length.
    internal static GraphSnapshot WithGlowTrail(GraphSnapshot graph, Guid particleId, string cardKind)
    {
        var particle = graph.Nodes.Single(node => node.Id == particleId);
        var withTopology = GraphLayers.EnsureParticleTopology(particle, out var container);
        var source = container.ChildGraph!.Nodes.Single(node => node.Kind == TopologyLayer.SourceKind);
        var rules = new Builder();
        // Tail width / opacity 1: the taper comes from the card's Render Graph (Normalized Age along the strip).
        var trail = rules.Add(TopologyLayer.TrailKind.Value, "Trail of each head", ("points", "int", 64), ("maxAge", "float", 4d),
            ("maxLength", "float", GlowMaxLength), ("tailWidth", "float", 1d), ("tailAlpha", "float", 1d));
        var output = rules.Add(TopologyLayer.OutputKind.Value, "Topology Output", (TopologyLayer.OutputParameter, "string", GlowTopology));
        rules.Wire(trail, output, TopologyLayer.DrawPort);
        var ruleGraph = rules.Graph;
        var topologyGraph = new GraphSnapshot([source, .. ruleGraph.Nodes.Select(node => node with { Y = node.Y + 200 })],
            [new(source.Id, trail, TopologyLayer.DrawPort), .. ruleGraph.Connections]);
        var flow = new Builder();
        var gpu = cardKind == RibbonRendererSchema.GpuKindName;
        var values = new List<(string, string, object)>
        {
            (TopologyLayer.DrawParameter, "string", GlowTopology), ("width", "float", gpu ? 3.2d : .92d), // #378: the GPU trail keeps the look it had
            ("uvMode", "enum:864fea49-8719-4c36-a7d1-1f3000000e01", 4), ("repeatLength", "float", GlowRepeat)
        };
        flow.Add(cardKind, gpu ? "GPU Ribbon Renderer" : "CPU Ribbon Renderer", [.. values]);
        var card = flow.Graph.Nodes.Single();
        var ribbon = card with { X = 720, Y = 600, ChildGraph = gpu ? TaperAlongRibbon(card.ChildGraph!) : GlowAlongRibbon(card.ChildGraph!, under: .08) };
        withTopology = ParticleConnect.WithGraph(withTopology, container.Id, topologyGraph);
        var child = withTopology.ChildGraph!;
        var updated = withTopology with
        {
            ChildGraph = Builder.WithRendererInputs(child with
            {
                Nodes = [.. child.Nodes, ribbon]
            })
        };
        return graph with { Nodes = graph.Nodes.Select(node => node.Id == particleId ? updated : node).ToArray() };
    }

    // A ribbon Render Graph (the card's default) whose Size and Color are multiplied by 1 - Normalized Age: full at the
    // newest point, nothing at the oldest.
    private static GraphSnapshot TaperAlongRibbon(GraphSnapshot render)
    {
        var particle = render.Nodes.Single(node => node.Kind.Value == RenderGraphSchema.ParticleKind);
        var output = render.Nodes.Single(node => node.Kind.Value == RenderGraphSchema.OutputKind);
        var nodes = new Builder();
        var fade = nodes.Add("Lerp", "1 − Normalized Age", ("a", "float", 1d), ("b", "float", 0d));
        var fade2 = nodes.Add("ScalarToVector2", "Taper ×2");
        var width = nodes.Add("MultiplyVector2", "Width along the trail");
        var colour4 = nodes.Add("ColorToVector4", "Colour as vector");
        var fade4 = nodes.Add("ScalarToVector4", "Fade ×4");
        var dimmed = nodes.Add("MultiplyVector4", "Colour along the trail");
        var colour = nodes.Add("Vector4ToColor", "Faded colour");
        var added = nodes.Graph.Nodes.Select((node, index) => node with { X = 360 + index % 3 * 160, Y = 300 + index / 3 * 160 }).ToArray();
        GraphConnectionSnapshot Edge(Guid source, Guid target, string? input, string? from = null) => new(source, target, input, from);
        var edges = render.Connections.Where(edge => !(edge.TargetNodeId == output.Id && edge.TargetPortId is "size" or "color")).ToList();
        edges.AddRange(
        [
            Edge(particle.Id, fade, "c", "normalizedAge"),
            Edge(fade, fade2, "a", "value"),
            Edge(particle.Id, width, "a", "size"),
            Edge(fade2, width, "b"),
            Edge(width, output.Id, "size"),
            Edge(particle.Id, colour4, "a", "color"),
            Edge(fade, fade4, "a", "value"),
            Edge(colour4, dimmed, "a"),
            Edge(fade4, dimmed, "b"),
            Edge(dimmed, colour, "a"),
            Edge(colour, output.Id, "color")
        ]);
        return new GraphSnapshot([.. render.Nodes, .. added], edges);
    }

    // For a Glowing Line on a trail: the alpha falls to 0 at both ends. The material reads the alpha as the line's brightness, so
    // the line gets narrower there, and has the color itself, so red, green and blue are 1 here. When the light cools, the alpha is
    // its heat: 1 at the head, 0 at the tail end. Such a trail reaches its particle and fades in only below the glow of that particle
    // (under, a length), or its straight end would show as a cut in the glow. The ribbon keeps its width: a
    // piece of a ribbon is two triangles, and between two different widths the middle of the texture jumps to the side.
    private static GraphSnapshot GlowAlongRibbon(GraphSnapshot render, double head = .035, double? under = null)
    {
        var particle = render.Nodes.Single(node => node.Kind.Value == RenderGraphSchema.ParticleKind);
        var output = render.Nodes.Single(node => node.Kind.Value == RenderGraphSchema.OutputKind);
        var nodes = new Builder();
        var tail = nodes.Add("Lerp", "1 − Normalized Age", ("a", "float", 1d), ("b", "float", 0d));
        nodes.Wire(particle.Id, tail, "c", "normalizedAge");
        var both = tail;
        if (under is null)
        {
            var rise = nodes.Add("Smoothstep", "Soft head", ("b", "float", 0d), ("c", "float", head));
            nodes.Wire(particle.Id, rise, "a", "normalizedAge");
            both = nodes.Add("Multiply", "Fade at both ends");
            nodes.Wire(rise, both, "a", "value");
            nodes.Wire(tail, both, "b", "value");
        }
        var colour = nodes.Add("ColorToVector4", "Color as vector");
        nodes.Wire(particle.Id, colour, "a", "color");
        var fade = nodes.Add("ScalarToVector4", "Fade ×4");
        nodes.Wire(both, fade, "a", under is null ? null : "value");
        var faded = nodes.Add("MultiplyVector4", "Alpha along the trail");
        nodes.Wire(colour, faded, "a");
        nodes.Wire(fade, faded, "b");
        var alpha = nodes.Add("MultiplyVector4", "Only the alpha", ("b", "vector4", new double[] { 0, 0, 0, 1 }));
        nodes.Wire(faded, alpha, "a");
        var white = nodes.Add("AddVector4", "White, the material has the color", ("b", "vector4", new double[] { 1, 1, 1, 0 }));
        if (under is { } length)
        {
            var rise = nodes.Add("Smoothstep", "Fade in below the glow", ("b", "float", 0d), ("c", "float", length));
            nodes.Wire(particle.Id, rise, "a", "age");
            var rise4 = nodes.Add("ScalarToVector4", "Fade in ×4");
            nodes.Wire(rise, rise4, "a", "value");
            var dim = nodes.Add("MultiplyVector4", "Not the alpha", ("b", "vector4", new double[] { 1, 1, 1, 0 }));
            nodes.Wire(rise4, dim, "a");
            nodes.Wire(dim, white, "b");
        }
        nodes.Wire(alpha, white, "a");
        var made = nodes.Add("Vector4ToColor", under is not null ? "Heat in the alpha" : "White with this alpha");
        nodes.Wire(white, made, "a");
        nodes.Wire(made, output.Id, "color");
        return new GraphSnapshot([.. render.Nodes, .. nodes.Graph.Nodes.Select((node, index) => node with { X = 360 + index % 3 * 200, Y = 300 + index / 3 * 180 })],
            [.. render.Connections.Where(edge => !(edge.TargetNodeId == output.Id && edge.TargetPortId is "color")), .. nodes.Graph.Connections]);
    }
}
