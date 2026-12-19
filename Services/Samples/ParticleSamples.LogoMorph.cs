using System.Globalization;
using System.Text.Json;
using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Graph;
using LiberaFx.Converter.Cpu;
using LiberaFx.Services.Gpu;

namespace LiberaFx.Services.Samples;

// #102 CpuLogoMorph / GpuLogoMorph (docs/site/particle-goals.md, Morph between two logos): two flat logos drawn by
// Procedural Textures become two Point Sets. Each Point Set is a plane whose Point Attributes card reads the logo with a
// Point Texture node (the colour at the point's UV), and a Point Set Weight keeps only the points inside the logo
// (alpha at least 0.5). A particle is born on logo A with A's colour, takes logo B's place and colour as Target and
// Target Color, and Arrive moves it there while Arrive Color blends Source Color (A) into Target Color (B).
public static partial class ParticleSamples
{
    public const string LogoFromPointSet = "LogoA", LogoToPointSet = "LogoB";
    public const double LogoArrivalSeconds = 2.5;
    public const int LogoParticles = 3000;

    /// <summary>The CPU sample; tests may read logo A from an Engine Texture identity and change the emission.</summary>
    internal static GraphSnapshot LogoMorph(string? engineTextureA = null, double rate = 0, int burst = LogoParticles)
    {
        var root = new Builder();
        root.Comment("CpuLogoMorph · Attribute Graph (two logo Point Sets) → Spawn (Color, Target, Target Color) → Update (Arrive, Arrive Color)\n" +
            "Attribute Graph: each logo is a plane → Point Attributes (a Point Texture reads the Procedural Texture at each point's UV) → Point Set Weight (alpha at least 0.5) → Point Set Output. Spawn: a place on LogoA gives the position and the colour; a place on LogoB gives Target and Target Color. Update: Arrive moves the particle in 2.5 s and its Color output blends Source Color (the colour Spawn wrote) into Target Color. Edit either Procedural Texture to morph between your own logos, or put an Engine Texture name on the Point Texture node to read an image from the engine.\n" +
            "Attribute Graph: ロゴごとに平面 → Point Attributes（Point Texture が各点の UV で Procedural Texture の色を読む）→ Point Set Weight（アルファ 0.5 以上）→ Point Set Output。Spawn: LogoA の場所が位置と色に、LogoB の場所が Target と Target Color になります。Update: Arrive が 2.5 秒で運び、その Color 出力が Source Color（Spawn が書いた色）から Target Color へ色を移します。Procedural Texture を編集すると自分のロゴどうしのモーフになり、Point Texture にエンジンのテクスチャ名を入れるとエンジンの画像を読みます。");

        var spawn = new Builder();
        var entry = spawn.Add("CpuParticleStageEvent", "Spawn");
        var spawnOut = spawn.Add("CpuParticleAttributesOutput", "Spawn output");
        spawn.Wire(entry, spawnOut, "signal", "then");
        var emitter = spawn.Add("CpuParticleEmitterInput", "Emitter input");
        var from = spawn.Add("PointSetSample", "A place on logo A", ("pointSet", "string", LogoFromPointSet), ("domain", "string", "surface"));
        var to = spawn.Add("PointSetSample", "A place on logo B", ("pointSet", "string", LogoToPointSet), ("domain", "string", "surface"),
            ("stream", "int", 1));
        var fromRead = spawn.Add("PointSetRead", "Logo A point");
        var toRead = spawn.Add("PointSetRead", "Logo B point");
        spawn.Wire(from, fromRead, "location", "location");
        spawn.Wire(to, toRead, "location", "location");
        var start = spawn.Add("TransformPoint", "Start with the emitter");
        var target = spawn.Add("TransformPoint", "Target with the emitter");
        spawn.Wire(fromRead, start, "point", "Position");
        spawn.Wire(toRead, target, "point", "Position");
        spawn.Wire(emitter, start, "matrix", "matrix");
        spawn.Wire(emitter, target, "matrix", "matrix");
        spawn.Wire(start, spawnOut, "position", "value");
        spawn.Wire(target, spawnOut, "target", "value");
        spawn.Wire(fromRead, spawnOut, "color", "Color");
        spawn.Wire(toRead, spawnOut, "targetColor", "Color");
        var life = spawn.Add("Float", "Particle lifetime", ("value", "float", 6d));
        spawn.Wire(life, spawnOut, "life");
        var size = spawn.Add("FloatX2", "Glow diameter", ("value", "vector2", new[] { .05, .05 }));
        spawn.Wire(size, spawnOut, "size");

        var update = new Builder();
        var tick = update.Add("CpuParticleStageEvent", "Update");
        var updateOut = update.Add("CpuParticleAttributesOutput", "Update output");
        update.Wire(tick, updateOut, "signal", "then");
        // Arrive from Home (the birth place) to Target; its Color blends Source Color into Target Color by the same Progress.
        var arrive = update.Add("CpuParticleArrive", "Arrive on logo B", ("arrivalTime", "float", LogoArrivalSeconds),
            ("ease", "enum:74305ac1-91b2-4c33-8d44-00000000013a", 9));
        update.Wire(arrive, updateOut, "position", "position");
        update.Wire(arrive, updateOut, "color", "color");

        var particle = new Builder();
        var emission = ParticleEmission.Create(Guid.NewGuid(), rate, burst);
        particle.AddChild("ParticleEmission", "Emission", emission.ChildGraph!);
        particle.AddChild("CpuParticleSpawn", "Spawn", spawn.Graph);
        particle.AddChild("CpuParticleUpdate", "Update", update.Graph);
        var material = particle.Add("CpuParticleInputMaterial", "Material");
        var draw = particle.Add("CpuParticleSpriteDraw", "Procedural glow", ("assetPath", "string", ""),
            ("textureSource", "enum:ab42721e-d2c3-43e9-a96d-c80000000001", 0), ("blendMode", "string", "Additive"));
        particle.Wire(material, draw, "material", "value");
        var system = root.AddChild("CpuParticle", "Logo morph", particle.Graph, ("capacity", "int", 4096));
        var texture = root.Add("ProceduralTexture", "Glow texture");
        var procedural = root.Add("ProceduralMaterial", "Glow material");
        root.Wire(texture, procedural, "texture0", "value");
        root.Wire(procedural, system, CpuParticleSchema.PortId(material), "value");

        root.AddChild(GraphLayers.AttributeLayerKind, "Attribute Graph", LogoShapes(engineTextureA));
        return root.Graph;
    }

    // GpuLogoMorph: the same morph in GPU kernels. Spawn reads a weighted place on each logo; Update moves with arrive
    // and blends with arriveColor (Source Color is recorded from the Spawn colour, as Home is from the position).
    /// <summary>The GPU sample; tests may read logo A from an Engine Texture identity and use another burst or lifetime.</summary>
    internal static GraphSnapshot GpuLogoMorph(string? engineTextureA = null, int burst = LogoParticles, uint capacity = 4096, int lifetime = 6)
    {
        var root = new Builder();
        root.Comment("GpuLogoMorph · Attribute Graph (two logo Point Sets) → GPU Spawn (@Color, @Target, @TargetColor) → GPU Update (arrive, arriveColor)\n" +
            "Spawn picks a place on LogoA (its position and colour) and one on LogoB (@Target and @TargetColor); the Point Set Weight of each logo keeps the picks inside it. Update: arrive moves the particle in 2.5 s and arriveColor blends @SourceColor (recorded from the Spawn colour) into @TargetColor.\n" +
            "Spawn で LogoA の場所（位置と色）と LogoB の場所（@Target と @TargetColor）を選びます。各ロゴの Point Set Weight で、ロゴの内側だけが選ばれます。Update では arrive が 2.5 秒で運び、arriveColor が @SourceColor（Spawn の色を記録したもの）から @TargetColor へ色を移します。");
        var attributes = ParticleAbi.Attributes.Concat([
            new AttributeDeclaration(GpuGoalLowering.HomeAttribute, GpuType.Float3),
            new AttributeDeclaration(GpuGoalLowering.TargetAttribute, GpuType.Float3),
            new AttributeDeclaration(GpuGoalLowering.SourceColorAttribute, GpuType.Float4),
            new AttributeDeclaration(GpuGoalLowering.TargetColorAttribute, GpuType.Float4)]).ToList();
        var options = new DslLoweringOptions { AttributeDeclarations = attributes };
        var seconds = LogoArrivalSeconds.ToString(CultureInfo.InvariantCulture);
        var spawn = GpuDsl.Compile($$"""
            let start = pointSetSample("{{LogoFromPointSet}}:surface", -1);
            let target = pointSetSample("{{LogoToPointSet}}:surface:1", -1);
            @Position = emitterPosition + pointSetRead("Position", start);
            @Target = emitterPosition + pointSetRead("Position", target);
            @TargetColor = pointSetRead("Color", target);
            @Velocity = float3(0, 0, 0);
            @Lifetime = {{lifetime}};
            @Size = float2(0.1, 0.1);
            @Color = pointSetRead("Color", start);
            """, "spawn", KernelStage.Spawn, options: options);
        var update = GpuDsl.Compile($$"""
            @Position = arrive(@Home, @Target, @Age, {{seconds}}, 9);
            @Color = arriveColor(@SourceColor, @TargetColor, @Age, {{seconds}}, 9);
            """, "update", KernelStage.Update, options: options);
        var program = GpuSamples.CreateEmitter(capacity) with
        {
            Id = "logoMorph", InitialBurst = (uint)burst, SpawnRate = 0, Attributes = attributes, Kernels = [spawn, update]
        };
        var state = new GpuEditorState { Program = program, RendererSettings = new() { ["renderStep"] = new(SizeScale: 1) } };
        // The Emission stage carries the burst (one burst at play), as on CPU particles.
        root.AddChild("GpuParticle", "GPU Logo morph", new GraphSnapshot([ParticleEmission.Create(Guid.NewGuid(), 0, burst)], []),
            (GpuParticleEditorService.ParameterId, "gpuState", JsonSerializer.SerializeToElement(state, GpuParticleEditorService.Json)));
        root.AddChild(GraphLayers.AttributeLayerKind, "Attribute Graph", LogoShapes(engineTextureA));
        return root.Graph;
    }

    // The Attribute Graph: two 3 m planes (65 × 65 points), each coloured by its logo and weighted by the logo's alpha.
    private static GraphSnapshot LogoShapes(string? engineTextureA)
    {
        var attributes = new Builder();
        foreach (var (name, logo, engine) in new[] { (LogoFromPointSet, LogoRing(), engineTextureA), (LogoToPointSet, LogoDisc(), null) })
        {
            var plane = attributes.Add("ProceduralModel", name + " plane", ("proceduralState", "proceduralState",
                ProceduralResourceSchema.Encode(new ProceduralRecipe { Shape = 14, Size = [3, 3, 1], SegmentsU = 64, SegmentsV = 64 })));
            var colour = attributes.AddChild(PointSetTable.AttributesKind, name + " colours", LogoColourGraph(name, logo, engine));
            var weight = attributes.Add(PointSetTable.WeightKind, "Inside " + name, ("attribute", "string", "Color"), ("lane", "string", "w"),
                ("low", "float", .5), ("high", "float", .5));
            var output = attributes.Add(PointSetTable.OutputKind, name, ("name", "string", name));
            attributes.Wire(plane, colour, "value", "value");
            attributes.Wire(colour, weight, "value", "points");
            attributes.Wire(weight, output, "model", "points");
        }
        return attributes.Graph;
    }

    // Point Texture ← Procedural Texture → Render Output color: each point takes the logo's colour at its UV.
    // With an engine identity the Point Texture reads that Engine Texture instead.
    private static GraphSnapshot LogoColourGraph(string name, ProceduralRecipe logo, string? engineTexture)
    {
        var owner = GraphNodeDefinition.Find(new GraphNodeKind(PointSetTable.AttributesKind))!;
        var graph = new Builder();
        var read = engineTexture is null
            ? graph.Add(PointAttributeCompilation.TextureKind, "Logo colour at the point", ("address", "string", "clamp"))
            : graph.Add(PointAttributeCompilation.TextureKind, "Logo colour at the point", ("address", "string", "clamp"), ("texture", "string", engineTexture));
        var output = graph.Add(RenderGraphSchema.OutputKind, "Render Output", (RenderGraphSchema.RendererTypeParameter, "string", owner.TypeId.ToString("D")));
        if (engineTexture is null)
        {
            var texture = graph.Add("ProceduralTexture", name + " logo", ("proceduralState", "proceduralState", ProceduralResourceSchema.Encode(logo)));
            graph.Wire(texture, read, "proceduralTexture", "value");
        }
        graph.Wire(read, output, "color", "color");
        return graph.Graph;
    }

    /// <summary>Logo A: a ring (centre 0.5, radius 0.3, half-width 0.06) shaded blue to cyan across U; alpha 0 outside.</summary>
    internal static ProceduralRecipe LogoRing() => ProceduralResourceSchema.Default("ProceduralTexture") with
    {
        Operations = [LogoPixel(6, 0, 0, [.5f, .5f, .3f, .06f, .03f]),
            LogoPixel(27, 0, 0, [.1f, .3f, 1, 1, .2f, 1, .9f, 1, 0, 1]),
            LogoPixel(29, 2, 1, [])],
        OutputRegister = 3
    };

    /// <summary>Logo B: a disc (radius 0.35) of orange and magenta checks (4 × 4); alpha 0 outside.</summary>
    internal static ProceduralRecipe LogoDisc() => ProceduralResourceSchema.Default("ProceduralTexture") with
    {
        Operations = [LogoPixel(5, 0, 0, [.5f, .5f, 1]),
            LogoPixel(26, 1, 0, [.36f, .34f]),
            LogoPixel(8, 0, 0, [4, 4]),
            LogoPixel(27, 3, 0, [1, .45f, .1f, 1, 1, .1f, .6f, 1, .4f, .6f]),
            LogoPixel(29, 4, 2, [])],
        OutputRegister = 5
    };

    private static ProceduralPixelOperation LogoPixel(uint kind, uint a, uint b, float[] values)
    {
        var packed = new float[12];
        values.CopyTo(packed, 0);
        return new() { Kind = kind, InputA = a, InputB = b, Values = packed };
    }
}
