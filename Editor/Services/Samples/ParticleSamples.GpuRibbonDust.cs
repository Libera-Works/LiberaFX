using System.Text.Json;
using LiberaFx.Converter.Cpu;
using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Gpu;

namespace LiberaFx.Services.Samples;

// GpuRibbonDust (docs/site/fields.md): a bundle of ribbons flies through a cloud of GPU dust; the dust near a ribbon lights
// up, is stirred, and cools down again.
//   Attribute Graph "Path" (a closed spline) → CPU "Ribbon heads" ride it → their Trails are the World Topology ◆ Ribbons
//   → Derived Field "Near" (Topology) → the GPU dust samples Near in Update and keeps a heat of its own (@Heat).
//   → Line Velocity Field "Ribbon speed" (#350) × Near = Composite Field "Carry" → the dust flies along with the ribbons.
public static partial class ParticleSamples
{
    public const string RibbonDustName = "GpuRibbonDust";
    public const int RibbonDustCount = 70000, RibbonDustRibbons = 18, RibbonDustTrailPoints = 40;
    private const string RibbonDustPath = "Path", RibbonDustTopology = "Ribbons", RibbonDustField = "Near",
        RibbonDustSpeed = "Ribbon speed", RibbonDustCarry = "Carry";

    private static GraphSnapshot RibbonDust()
    {
        var root = new Builder();
        root.Add("Comment", "Sample guide", ("width", "float", 760d), ("height", "float", 390d), ("text", "string",
            "GpuRibbonDust · ribbons light and stir 70,000 GPU particles\n" +
            "1. Attribute Graph: the Point Set Path is a closed curve.\n" +
            "2. Ribbon heads (CPU) ride it. Their Topology graph keeps a Trail of each head: ◆ Ribbons.\n" +
            "3. World Field: Near is a Derived Field, how close a point is to the nearest ribbon. Ribbon speed is the ribbons' velocity there. Carry = Ribbon speed × Near.\n" +
            "4. Dust (GPU), Update: Near's Influence raises the particle's own attribute Heat, which then cools. Heat picks the colour. Carry takes the dust along, further where the ribbons are faster.\n" +
            "1. アトリビュートグラフ：Point Set「Path」は閉じた曲線です。\n" +
            "2. Ribbon heads（CPU）がその上を進み、トポロジーグラフの Trail が軌跡を ◆ Ribbons として残します。\n" +
            "3. ワールドフィールド：Near は Derived Field で、いちばん近いリボンまでの近さです。Ribbon speed はその場所のリボンの速度で、Carry = Ribbon speed × Near です。\n" +
            "4. Dust（GPU）の Update：Near の Influence が粒の属性 Heat を上げ、Heat はゆっくり冷めます。色は Heat で決まります。Carry が粒を運び、リボンが速いところほど遠くまで運びます。"));
        var dust = root.AddProcedural("ProceduralMaterial", "Dust material", RibbonDustDot);
        var ribbon = root.AddProcedural("ProceduralMaterial", "Ribbon material", RibbonDustRibbon);
        var cloud = RibbonDustCloud(root);
        root.WireGpu(dust, cloud);
        // The cloud is about 50 m wide: with the default box it would vanish when the effect's origin leaves the picture (#413).
        GpuBounds(root, cloud, RendererBounds.Fixed, [0, 0, -3], [26, 17, 19]);
        RibbonDustHeads(root, ribbon);
        root.AddChild(GraphLayers.AttributeLayerKind, "Attribute Graph", RibbonDustCurve());

        var graph = GraphLayers.Ensure(root.Graph with { AutoDestroyWhenIdle = false }, GraphLayer.Field, out var layer);
        var fields = new Builder();
        var near = fields.Add("WorldFieldDerived", RibbonDustField, ("fieldName", "string", RibbonDustField), ("source", DerivedEnum, 1),
            ("topology", "string", RibbonDustTopology), ("radius", "float", 1.7), ("strength", "float", 1d));
        var speed = fields.Add(WorldFieldTable.LineVelocityKind, RibbonDustSpeed, ("fieldName", "string", RibbonDustSpeed),
            ("topology", "string", RibbonDustTopology), ("radius", "float", 1.7), ("strength", "float", 1d));
        var carry = fields.Add(WorldFieldTable.CompositeKind, RibbonDustCarry, ("fieldName", "string", RibbonDustCarry),
            ("operation", OperationEnum, 1));
        fields.Wire(speed, carry, "a", "field");
        fields.Wire(near, carry, "b", "field");
        return WithChild(graph, layer.Id, fields.Graph);
    }

    // The bounds of every renderer of a GPU Particle, whose positions the CPU never sees (docs/site/draw-order.md "Bounds").
    private static void GpuBounds(Builder root, Guid system, string mode, double[] center, double[] half)
    {
        var particle = root.Node(system);
        var inside = particle.ChildGraph!;
        root.Replace(system, particle with
        {
            ChildGraph = inside with
            {
                Nodes = [.. inside.Nodes.Select(node => GraphNodeDefinition.Find(node.Kind) is { } definition && RendererBounds.IsGpuOnly(definition.RendererCards)
                    ? node with
                    {
                        Parameters = [.. (node.Parameters ?? []).Where(item => !RendererBounds.ParameterIds.Contains(item.Id)),
                            new(RendererBounds.ModeParameterId, "string", JsonSerializer.SerializeToElement(mode)),
                            new(RendererBounds.CenterParameterId, "vector3", JsonSerializer.SerializeToElement(center)),
                            new(RendererBounds.ExtentParameterId, "vector3", JsonSerializer.SerializeToElement(half))]
                    }
                    : node)]
            }
        });
    }

    private static Guid RibbonDustCloud(Builder root)
    {
        var attributes = ParticleAbi.Attributes.Concat([
            new AttributeDeclaration("Heat", GpuType.Float), new AttributeDeclaration("Width", GpuType.Float),
            new AttributeDeclaration("Brightness", GpuType.Float)]).ToList();
        var options = new DslLoweringOptions { AttributeDeclarations = attributes };
        // Cold dust is blue, hot dust gold or pink; hot dust is also larger.
        const string look = """

            let blink = 0.8 + 0.2 * sin(time * (1 + 3 * random(@Seed, 20u)) + 6.2832 * random(@Seed, 21u));
            let cold = lerp(float3(0.13, 0.45, 1.35), float3(0.5, 0.9, 1.45), random(@Seed, 22u)) * @Brightness;
            let hot = lerp(float3(3.4, 0.95, 0.12), float3(3, 0.5, 0.75), random(@Seed, 23u));
            let shine = (cold * (1 - 0.6 * @Heat) + hot * @Heat) * blink;
            @Color = float4(shine.x, shine.y, shine.z, 1);
            @Size = float2(1, 1) * @Width * (1 + 1.1 * @Heat);
            """;
        // Half of the dust fills a box, half lies along the path, so the ribbons always have something to light.
        // Noise moves it into thick and thin places; a few particles (random to the power 40) are large and bright.
        var spawn = GpuDsl.Compile("""
            let box = (float3(random(@Seed, 1u), random(@Seed, 2u), random(@Seed, 3u)) - float3(0.5, 0.5, 0.62)) * float3(40, 22, 24);
            let spread = float3(random(@Seed, 4u) + random(@Seed, 5u), random(@Seed, 6u) + random(@Seed, 7u), random(@Seed, 8u) + random(@Seed, 9u)) - float3(1, 1, 1);
            let beside = pointSetRead("Position", pointSetSample("Path:curve", random(@Seed, 10u))) + spread * 3.2;
            let place = select(lessthan(random(@Seed, 11u), 0.5), box, beside);
            @Position = place + float3(fbm(place * 0.35, 3u, 3i, 0.5), fbm(place * 0.35, 4u, 3i, 0.5), fbm(place * 0.35, 5u, 3i, 0.5)) * 6;
            @Velocity = float3(0, 0, 0);
            @Lifetime = 1000;
            @Heat = 0;
            let rare = pow(random(@Seed, 12u), 40);
            @Width = 0.036 + 0.034 * random(@Seed, 12u) + 0.07 * rare;
            @Brightness = 0.18 + 0.55 * random(@Seed, 13u) * random(@Seed, 13u) + 1.2 * rare;
            """ + look, "spawn", KernelStage.Spawn, options: options);
        var update = GpuDsl.Compile("""
            let influence = worldField("Near:influence", @Position);
            let near = influence * influence;
            @Heat = max(@Heat * exp(dt * -0.9), smoothstep(0, 1, influence));
            let push = worldField("Carry:velocity", @Position) * influence * 0.55 - worldField("Near:direction", @Position) * 2.2 * near;
            @Velocity = (@Velocity + push * dt) * exp(dt * -1.3);
            let drift = curlnoise(@Position * 0.25 + float3(0, time * 0.05, 0), 7u, 2i, 0.5) * 0.2;
            @Position += (@Velocity + drift) * dt;
            """ + look, "update", KernelStage.Update, options: options);
        var program = GpuSamples.CreateEmitter(RibbonDustCount) with
        {
            Id = "ribbonDust", InitialBurst = RibbonDustCount, SpawnRate = 0, Attributes = attributes, Kernels = [spawn, update]
        };
        var state = new GpuEditorState { Program = program, RendererSettings = new() { ["renderStep"] = new(SizeScale: 1) } };
        return root.AddChild("GpuParticle", "Dust", new GraphSnapshot([ParticleEmission.Create(Guid.NewGuid(), 0, RibbonDustCount)], []),
            (GpuParticleEditorService.ParameterId, "gpuState", JsonSerializer.SerializeToElement(state, GpuParticleEditorService.Json)));
    }

    // Each head keeps its own place in the curve's frame. The knots' Scale brings them together where the bundle gets thin.
    private static void RibbonDustHeads(Builder root, Guid material)
    {
        var spawn = new Builder();
        var born = spawn.Add("CpuParticleAttributesOutput", "Spawn output");
        spawn.Wire(spawn.Add("CpuParticleStageEvent", "Spawn"), born, "signal", "then");
        spawn.Wire(Ride(spawn, null), born, "position", "value");
        spawn.Wire(spawn.Add("Float", "Long life", ("value", "float", 1000d)), born, "life");
        var width = spawn.Add("ScalarToVector2", "Ribbon width");
        spawn.Wire(spawn.Add("RandomFloat", "Wide or thin", ("sampleIndex", "float", 9d), ("min", "float", .4), ("max", "float", 1.4)), width, "a", "value");
        spawn.Wire(width, born, "size");
        var mix = spawn.Add("LerpVector4", "Orange or pink", ("a", "vector4", new[] { 2.8, .74, .08, 1 }), ("b", "vector4", new[] { 2.3, .42, .72, 1 }));
        spawn.Wire(spawn.Add("RandomFloat", "Which colour", ("sampleIndex", "float", 8d), ("min", "float", 0d), ("max", "float", 1d)), mix, "c", "value");
        var colour = spawn.Add("Vector4ToColor", "Ribbon colour");
        spawn.Wire(mix, colour, "a", "value");
        spawn.Wire(colour, born, "color");

        var update = new Builder();
        var moved = update.Add("CpuParticleAttributesOutput", "Update output");
        update.Wire(update.Add("CpuParticleStageEvent", "Update"), moved, "signal", "then");
        update.Wire(Ride(update, update.Add("CpuParticleAttributesInput", "Particle attributes")), moved, "position", "value");

        var particle = new Builder();
        particle.AddChild("ParticleEmission", "Emission", ParticleEmission.Create(Guid.NewGuid(), 0, RibbonDustRibbons).ChildGraph!);
        particle.AddChild("CpuParticleSpawn", "Spawn", Roomy(spawn.Graph));
        particle.AddChild("CpuParticleUpdate", "Update", Roomy(update.Graph));
        var heads = root.AddChild("CpuParticle", "Ribbon heads", particle.Graph, ("capacity", "int", RibbonDustRibbons));

        // Topology graph: a Trail of each head, ◆ Ribbons. A CPU Ribbon Renderer in the Flow draws it.
        var owner = GraphLayers.EnsureParticleTopology(root.Node(heads), out var container);
        var source = container.ChildGraph!.Nodes.Single(node => node.Kind == TopologyLayer.SourceKind);
        var rules = new Builder();
        var trail = rules.Add(TopologyLayer.TrailKind.Value, "Trail of each head", ("points", "int", RibbonDustTrailPoints), ("maxAge", "float", 4.2),
            ("tailWidth", "float", 1d), ("tailAlpha", "float", 1d), ("minDistance", "float", .54));
        var smooth = rules.Add(TopologyLayer.InterpolateKind.Value, "Round between the points", ("pieces", "int", 2));
        rules.Wire(trail, smooth, TopologyLayer.DrawPort);
        rules.Wire(smooth, rules.Add(TopologyLayer.OutputKind.Value, "Topology Output", (TopologyLayer.OutputParameter, "string", RibbonDustTopology)), TopologyLayer.DrawPort);
        var made = rules.Graph;
        var topology = new GraphSnapshot([source, .. made.Nodes.Select(node => node with { Y = node.Y + 200 })],
            [new(source.Id, trail, TopologyLayer.DrawPort), .. made.Connections]);
        var flow = new Builder();
        flow.Add(RibbonRendererSchema.CpuKindName, "CPU Ribbon Renderer", (TopologyLayer.DrawParameter, "string", RibbonDustTopology), ("width", "float", 1d));
        var card = flow.Graph.Nodes.Single();
        card = card with { X = 720, Y = 600, ChildGraph = SoftHead(TaperAlongRibbon(card.ChildGraph!)) };
        var child = owner.ChildGraph!;
        child = Builder.WithRendererInputs(child with
        {
            Nodes = [.. child.Nodes.Select(node => node.Id == container.Id ? container with { ChildGraph = topology } : node), card]
        });
        root.Replace(heads, owner with { ChildGraph = child });
        var pin = child.Connections.Single(edge => edge.TargetNodeId == card.Id && edge.TargetPortId == RendererInputs.MaterialPort).SourceNodeId;
        root.Wire(material, heads, CpuParticleSchema.PortId(pin), "value");

        // Random nodes are taller than the builder's rows.
        static GraphSnapshot Roomy(GraphSnapshot graph) => graph with { Nodes = [.. graph.Nodes.Select(node => node with { X = node.X * 1.15, Y = node.Y * 1.7 })] };

        // Age × 0.1 + a small lag → Sample Curve; a fixed random place, moved by the curve's matrix at that point.
        static Guid Ride(Builder graph, Guid? attributes)
        {
            var along = graph.Add("Mad", "Once round in 10 s", ("a", "float", 0d), ("b", "float", .1));
            if (attributes is { } input) graph.Wire(input, along, "a", "age");
            graph.Wire(graph.Add("RandomFloat", "A little ahead or behind", ("sampleIndex", "float", 30d), ("min", "float", .008), ("max", "float", .032)), along, "c", "value");
            var curve = graph.Add("PointSetCurveSample", "On the path", ("pointSet", "string", RibbonDustPath));
            graph.Wire(along, curve, "u", "value");
            var place = graph.Add("TransformPoint", "Place in the bundle");
            graph.Wire(graph.Add("RandomVector3", "Own place in the bundle", ("sampleIndex", "float", 31d),
                ("min", "vector3", new[] { -2.2, -1d, 0 }), ("max", "vector3", new[] { 2.2, 1d, 0 })), place, "point", "value");
            graph.Wire(curve, place, "matrix", "matrix");
            // The dust lies along the path where the owner stands, so the ribbons do too.
            return graph.AtEmitter(place, "value");
        }
    }

    private static GraphSnapshot RibbonDustCurve()
    {
        (double X, double Y, double Z, double Scale)[] knots =
        [
            (-13, -6, 1, 1.5), (-6, -3.5, 4, 1.2), (-1.5, 5.6, 1, .04), (6, 2, -3, 1.2), (10.5, -3, 0, 1.5),
            (4, -5.5, 5, 1.1), (-4, -1, 5, .7), (3, 4.8, -2, .05), (-6, 4.5, -5, 1), (-14, 1, -2, 1.5)
        ];
        var sets = new Builder();
        var spline = sets.Add(PointSetTable.ProceduralSplineKind, "Path curve", ("curveType", "string", "catmullRom"), ("closed", "bool", true),
            ("knots", "string", JsonSerializer.Serialize(knots.Select(knot => new
            {
                position = new[] { knot.X, knot.Y, knot.Z }, scale = new[] { knot.Scale, knot.Scale, knot.Scale }
            }))));
        sets.Wire(spline, sets.Add(PointSetTable.OutputKind, "Path set", ("name", "string", RibbonDustPath)), "model", "points");
        return sets.Graph;
    }

    // The ribbon fades in behind its head: its colour is also multiplied by Smoothstep(0, 0.08, Normalized Age). The width
    // stays smooth, because a line in the middle of a ribbon bends where the width jumps between two points.
    private static GraphSnapshot SoftHead(GraphSnapshot render)
    {
        var particle = render.Nodes.Single(node => node.Kind.Value == RenderGraphSchema.ParticleKind);
        var fade = render.Nodes.Single(node => node.Name == "1 − Normalized Age");
        var four = render.Nodes.Single(node => node.Name == "Fade ×4");
        var nodes = new Builder();
        var rise = nodes.Add("Smoothstep", "Soft head", ("b", "float", 0d), ("c", "float", .08));
        var both = nodes.Add("Multiply", "Fade at both ends");
        return new GraphSnapshot([.. render.Nodes, .. nodes.Graph.Nodes.Select((node, i) => node with { X = 200, Y = 700 + i * 160 })],
            [.. render.Connections.Where(edge => edge.TargetNodeId != four.Id), new(both, four.Id, "a"),
                new(particle.Id, rise, "a", "normalizedAge"), new(rise, both, "a", "value"), new(fade.Id, both, "b", "value")]);
    }

    // Light only: white × the last operation as alpha, added to what is behind it.
    private static ProceduralRecipe AddedLight(params ProceduralPixelOperation[] operations) => ProceduralResourceSchema.Default("ProceduralMaterial") with
    {
        Operations = [.. operations, Pixel(1, 0, 0, [1, 1, 1, 1]), Pixel(29, (uint)operations.Length + 1, (uint)operations.Length, [])],
        OutputRegister = (uint)operations.Length + 2, Blend = "additive", DoubleSided = true
    };

    // A round dot with a soft edge and a faint halo.
    private static readonly ProceduralRecipe RibbonDustDot = AddedLight(
        Pixel(5, 0, 0, [.5f, .5f, 2]), Pixel(25, 1, 0, []),
        Pixel(27, 2, 0, [0, 0, 0, 0, 1, 1, 1, 1, .5f, .72f]), Pixel(23, 2, 0, [2]), Pixel(1, 0, 0, [.16f, .16f, .16f, .16f]), Pixel(18, 4, 5, []),
        Pixel(17, 3, 6, []), Pixel(24, 7, 0, []));

    // Across the ribbon: a thin hot line and a wide glow.
    private static readonly ProceduralRecipe RibbonDustRibbon = AddedLight(
        Pixel(4, 0, 0, [0, 1, -.5f]), Pixel(18, 1, 1, []), Pixel(23, 2, 0, [.5f]), Pixel(1, 0, 0, [2, 2, 2, 2]), Pixel(18, 3, 4, []), Pixel(25, 5, 0, []),
        Pixel(23, 6, 0, [30]), Pixel(23, 6, 0, [3]), Pixel(1, 0, 0, [.045f, .045f, .045f, .045f]), Pixel(18, 8, 9, []), Pixel(17, 7, 10, []), Pixel(24, 11, 0, []));
}
