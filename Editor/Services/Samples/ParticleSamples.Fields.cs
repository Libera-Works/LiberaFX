using System.Text.Json;
using LiberaFx.Converter.Gpu;
using LiberaFx.Services.Gpu;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;

namespace LiberaFx.Services.Samples;

// W7 samples (world-layers.md §0, §4.6, §8): Field writes and the game glue.
public static partial class ParticleSamples
{
    public const string PlasmaHand = "Hand";
    public const string PlasmaFilaments = "Filaments";
    public const double PlasmaRadius = 1, PlasmaInside = .94; // the sparks run along the inside of the glass

    private const string ShapeEnum = "enum:a17e0000-82d7-4b6a-9f15-6e2d0a7b5e12";
    private const string PushEnum = "enum:a17e0000-82d7-4b6a-9f15-6e2d0a7b5e13";
    private const string TimeEnum = "enum:a17e0000-82d7-4b6a-9f15-6e2d0a7b5e14";

    // World forces on a Fluid 2D (world-layers.md §4.6): Breeze publishes a light wind along +X; the smoke reads
    // every Libera.Wind Field through Air as a World force, so it leans to the right. Lingering wind that
    // other effects leave (FieldExplosion's Blast) is part of Air too.
    public const string SmokeAir = "Air";
    public const string SmokeBreeze = "Breeze";

    private static GraphSnapshot SmokeInWind()
    {
        var root = new Builder();
        var fluid = SmokeColumn(Fluid2DPresets.Create(Fluid2DModel.Smoke)) with
        {
            WorldForces = [new FluidWorldForce { Field = SmokeAir, Output = FluidWorldForceOutput.Force, Strength = 1 }],
            ExposureCompensation = 1
        };
        root.Add(GpuParticleEditorService.FluidKind.Value, "FluidSmoke", (GpuParticleEditorService.ParameterId, "gpuState",
            JsonSerializer.SerializeToElement(new GpuEditorState
            {
                RendererSettings = new() { ["renderStep"] = new(SizeScale: 1) },
                Fluid2D = fluid, FluidRenderer = new(Fluid2DPresets.RendererMaterial(Fluid2DModel.Smoke), 1)
            }, GpuParticleEditorService.Json)));
        root.Comment("FluidSmoke · Fluid 2D smoke in a light wind\n" +
            "Smoke rises from the Source: Buoyancy lifts it, Vorticity curls it, and a Curl Noise among the cell forces makes it sway. " +
            "The World Field graph's Breeze blows along +X. The smoke reads every Libera.Wind Field through Air (Fluid settings → World Field forces), so it leans to the right. " +
            "Wind other effects leave in the air (Primitive Field → Linger, as in FieldExplosion) blows it too. For smoke in still air, set the Strength of Air to 0.\n" +
            "For ink in water: a strong colour, Buoyancy 0, a faster Source velocity and nearly no Density dissipation.\n" +
            "Preview: 60 FPS, frames 0–600.\n" +
            "Source から煙が上ります。Buoyancy が持ち上げ、Vorticity が渦を巻かせ、セルの力の Curl Noise がゆらします。Breeze が +X 方向に風を吹かせ、煙は Air で Libera.Wind を読んで右へなびきます。他のエフェクトが残した風（Linger）でも流れます。風をなくすには、Air の強さを 0 にします。\n" +
            "水の中のインクにするには、濃い色、Buoyancy 0、速い Source velocity、ほとんど 0 の Density dissipation にします。");
        var graph = GraphLayers.Ensure(root.Graph with { AutoDestroyWhenIdle = false }, GraphLayer.Field, out var fieldLayer);
        var fields = new Builder();
        fields.Add("WorldFieldPublishAttractor", SmokeBreeze, ("fieldName", "string", SmokeBreeze), ("radius", "float", 4d),
            ("strength", "float", .06), ("coreShape", ShapeEnum, 0), ("forceMode", PushEnum, 1),
            ("direction", "vector3", new double[] { 1, 0, 0 }), ("timeShape", TimeEnum, 0));
        fields.Add("WorldFieldCollectFields", SmokeAir, ("fieldName", "string", SmokeAir), ("excludeSelf", "bool", false));
        return WithChild(graph, fieldLayer.Id, Tagged(fields.Graph, _ => ["Libera.Wind"]));
    }

    // A plasma ball: sparks run over a glass sphere of radius 1, and their own Topology Graph draws a filament from the
    // center to each (Radial), in the same step as the spark. A hand the game registers with a Libera Field Source tagged
    // Libera.Hand pulls the sparks toward it (Collect External Shapes with a negative Push strength), so the filaments reach for the hand.
    private static GraphSnapshot FieldPlasmaBall()
    {
        var root = new Builder();
        var sparks = root.AddChild("CpuParticle", "Sparks", Drifting(PlasmaHand, "On the glass", [PlasmaInside, PlasmaInside, PlasmaInside], [0, 0, 0],
                [.75, .45, 1, 1], .9, .09, .99, glowFromCapture: true, onSphere: PlasmaInside),
            ("capacity", "int", 128), ("burst", "int", 12), ("rate", "float", 14d));
        // A spark is the round end of its filament: the same course, as wide as the ribbon, whose last 3 % fade under it.
        var end = root.AddProcedural("ProceduralMaterial", "Spark", GlowingLineMaterial.Create([.5f, .25f, 1], round: true));
        root.Wire(end, sparks, CpuParticleSchema.PortId(root.Graph.Nodes.Single(node => node.Id == sparks).ChildGraph!.Nodes.Single(node => node.Kind.Value == "CpuParticleInputMaterial").Id), "value");
        var line = root.AddProcedural("ProceduralMaterial", "Glowing line", GlowingLineMaterial.Create([.5f, .25f, 1], soft: GlowingLineMaterial.SoftEnds.UnderGlow));
        // One picture that faces the camera: the glow of the hub that covers the ends of the filaments, and the rim of the glass.
        var ball = root.AddChild("CpuParticle", "Hub and glass", Standing(PlasmaRadius * 2.12, [.75, .45, 1, 1]), ("capacity", "int", 1), ("burst", "int", 1), ("rate", "float", 0d));
        var glass = root.AddProcedural("ProceduralMaterial", "Hub and glass", GlowingLineMaterial.Create([.5f, .25f, 1], round: true,
            course: [.. PlasmaCourse(.24), (.7, 0), (.86, .1), (.93, .24), (.945, .3), (.955, .12), (.965, 0), (1, 0)]));
        root.Wire(glass, ball, CpuParticleSchema.PortId(root.Graph.Nodes.Single(node => node.Id == ball).ChildGraph!.Nodes.Single(node => node.Kind.Value == "CpuParticleInputMaterial").Id), "value");
        root.Comment("FieldPlasmaBall · Collect External Shapes + Radial\n" +
            "Sparks run over a glass ball of radius 1; the Topology Graph of the sparks draws a filament from the center to each (Radial). Interpolate adds points along the way, and the ribbon's Render Graph moves them with Curl Noise that is 0 at both ends. " +
            "Put a Libera Field Source tagged Libera.Hand on the player's hand (Unreal / Unity component, Godot node): Hand collects it with a negative Push strength, " +
            "so the sparks gather where the hand is and the filaments reach for it.\nPreview: 60 FPS, frames 0–600 (no hand in the preview).\n" +
            "ガラス玉の表面を火花が走り、火花の Topology Graph が中心から火花へ放電の線を引きます（Radial）。「補間」が途中に点を足し、リボンの Render Graph がその点を、両端で 0 になる Curl Noise で動かします。プレイヤーの手に Libera.Hand タグの Libera Field Source を付けると、火花と線が手に引き寄せられます。");
        var card = new Builder();
        card.Add(RibbonRendererSchema.CpuKindName, PlasmaFilaments, (TopologyLayer.DrawParameter, "string", PlasmaFilaments), ("width", "float", 1d));
        var ribbon = card.Graph.Nodes.Single();
        var graph = WithTrailMaterial(WithRuleRibbon(root.Graph, sparks, PlasmaFilaments,
            rules =>
            {
                var points = rules.Add(TopologyLayer.InterpolateKind.Value, "Points along the way", ("pieces", "int", 16));
                rules.Wire(rules.Add(TopologyLayer.RadialKind.Value, "From the center", ("tailWidth", "float", 1d), ("tailAlpha", "float", 1d)), points, TopologyLayer.DrawPort);
                return points;
            },
            ribbon with { ChildGraph = Wandering(ribbon.ChildGraph!) }), sparks, line);
        graph = GraphLayers.Ensure(graph, GraphLayer.Field, out var fieldLayer);
        var fields = new Builder();
        fields.Add("WorldFieldCollectExternal", PlasmaHand, ("fieldName", "string", PlasmaHand), ("radius", "float", 3d), ("strength", "float", -40d));
        return WithChild(graph, fieldLayer.Id, Tagged(fields.Graph, _ => ["Libera.Hand"]));
    }

    private static (double Away, double Bright)[] PlasmaCourse(double share) => [.. GlowingLineMaterial.Course.Select(key => (key.Away * share, key.Bright))];

    // The points between center and spark (Interpolate) wander on noise that moves with the time. Normalized Age n is the place along
    // the line, and n − n² is 0 at both ends, so the ends stay where they are.
    private static GraphSnapshot Wandering(GraphSnapshot render)
    {
        var edit = new RenderEdit(render);
        var scaled = edit.Add("MultiplyVector3", "Bends for each meter", ("b", "vector3", new[] { 1.2, 1.2, 1.2 }));
        edit.Wire(edit.Particle, scaled, "a", "position");
        var time = edit.Add("ScalarToVector3", "Moves on");
        edit.Wire(edit.Add("Time", "Time"), time, "a");
        var place = edit.Add("AddVector3", "Place in the noise");
        edit.Wire(scaled, place, "a");
        edit.Wire(time, place, "b");
        var noise = edit.Add("CurlNoise", "Curl noise", ("seed", "float", 3d), ("octaves", "float", 1d), ("gain", "float", .5));
        edit.Wire(place, noise, "position");
        var square = edit.Add("Multiply", "n²");
        edit.Wire(edit.Particle, square, "a", "normalizedAge");
        edit.Wire(edit.Particle, square, "b", "normalizedAge");
        var loose = edit.Add("Subtract", "n − n²: 0 at both ends");
        edit.Wire(edit.Particle, loose, "a", "normalizedAge");
        edit.Wire(square, loose, "b");
        var share = edit.Add("ScalarToVector3", "Share");
        edit.Wire(loose, share, "a");
        var away = edit.Add("MultiplyVector3", "Away from the line");
        edit.Wire(noise, away, "a", "value");
        edit.Wire(share, away, "b");
        var moved = edit.Add("AddVector3", "Wandering point");
        edit.Wire(edit.Particle, moved, "a", "position");
        edit.Wire(away, moved, "b");
        edit.Feed(moved, "position");
        return edit.Graph;
    }

    // One particle in the middle that stays.
    private static GraphSnapshot Standing(double size, double[] color)
    {
        var spawn = new Builder();
        var spawnOut = spawn.Add("CpuParticleAttributesOutput", "Spawn output");
        spawn.Wire(spawn.Add("CpuParticleStageEvent", "Spawn"), spawnOut, "signal", "then");
        spawn.Wire(spawn.Add("Float", "Lifetime", ("value", "float", 1000000d)), spawnOut, "life");
        spawn.Wire(spawn.Add("FloatX2", "Size", ("value", "vector2", new[] { size, size })), spawnOut, "size");
        spawn.Wire(spawn.Add("Color", "Tint", ("value", "color", color)), spawnOut, "color");
        spawn.Wire(spawn.AtEmitter(spawn.Add("FloatX3", "Middle", ("value", "vector3", new double[] { 0, 0, 0 }))), spawnOut, "position", "value");
        var update = new Builder();
        update.Wire(update.Add("CpuParticleStageEvent", "Update"), update.Add("CpuParticleAttributesOutput", "Update output"), "signal", "then");
        var particle = new Builder();
        particle.AddChild("CpuParticleSpawn", "Spawn", spawn.Graph);
        particle.AddChild("CpuParticleUpdate", "Update", update.Graph);
        var draw = particle.Add("CpuParticleSpriteDraw", "Sprite", ("assetPath", "string", ""), ("textureSource", "enum:ab42721e-d2c3-43e9-a96d-c80000000001", 0));
        particle.Wire(particle.Add("CpuParticleInputMaterial", "Material"), draw, "material", "value");
        return particle.Graph;
    }

    // Particles placed on an ellipsoid shell (scale, offset) that add a World Field's Force to their
    // velocity every step, with drag. onSphere keeps them on a sphere of that radius; glowFromCapture
    // brightens what the effect's remembering Field holds (unused by the explosion's dust).
    private static GraphSnapshot Drifting(string field, string placeName, double[] scale, double[] offset, double[] color,
        double life, double size, double drag, bool glowFromCapture, double onSphere = 0, double stretch = 0)
    {
        var spawn = new Builder();
        var entry = spawn.Add("CpuParticleStageEvent", "Spawn");
        var spawnOut = spawn.Add("CpuParticleAttributesOutput", "Spawn output");
        spawn.Wire(entry, spawnOut, "signal", "then");
        var shape = spawn.Emit("In a ball", "Dust ball", "Sphere", [1, 1, 1]);
        var normalized = spawn.Add("NormalizeVector3", "Unit direction");
        spawn.Wire(shape, normalized, "a", "position");
        var place = spawn.Add("MultiplyVector3", placeName, ("b", "vector3", scale));
        spawn.Wire(normalized, place, "a", "value");
        var moved = spawn.Add("AddVector3", "Offset", ("b", "vector3", offset));
        spawn.Wire(place, moved, "a");
        spawn.Wire(moved, spawnOut, "position");
        if (onSphere > 0)
        {
            // Start each spark running sideways over the glass.
            var sideways = spawn.Add("CrossVector3", "Sideways", ("b", "vector3", new double[] { 0, 1, 0 }));
            spawn.Wire(normalized, sideways, "a", "value");
            var speed = spawn.Add("MultiplyVector3", "Run speed", ("b", "vector3", new double[] { 1.5, 1.5, 1.5 }));
            spawn.Wire(sideways, speed, "a", "value");
            spawn.Wire(speed, spawnOut, "velocity");
        }
        spawn.Wire(spawn.Add("Float", "Lifetime", ("value", "float", life)), spawnOut, "life");
        spawn.Wire(spawn.Add("FloatX2", "Size", ("value", "vector2", new double[] { size, size })), spawnOut, "size");
        spawn.Wire(spawn.Add("Color", "Tint", ("value", "color", color)), spawnOut, "color");

        var update = new Builder();
        var tick = update.Add("CpuParticleStageEvent", "Update");
        var attributes = update.Add("CpuParticleAttributesInput", "Particle attributes");
        var push = update.Add("CpuParticleWorldField", field, ("field", "string", field));
        var step = update.Add("ScalarToVector3", "Step");
        update.Wire(attributes, step, "a", "stepDelta");
        var impulse = update.Add("MultiplyVector3", "Force × step");
        update.Wire(push, impulse, "a", "force");
        update.Wire(step, impulse, "b");
        var pushed = update.Add("AddVector3", "Velocity + force");
        update.Wire(attributes, pushed, "a", "velocity");
        update.Wire(impulse, pushed, "b");
        var slowed = update.Add("MultiplyVector3", "Drag", ("b", "vector3", new double[] { drag, drag, drag }));
        update.Wire(pushed, slowed, "a");
        var motion = update.Add("CpuParticleIntegrateMotion", "Move", ("acceleration", "vector3", new double[] { 0, 0, 0 }));
        update.Wire(attributes, motion, "position", "position");
        update.Wire(slowed, motion, "velocity");
        update.Wire(attributes, motion, "delta", "stepDelta");
        var updateOut = update.Add("CpuParticleAttributesOutput", "Update output");
        update.Wire(tick, updateOut, "signal", "then");
        if (onSphere > 0)
        {
            var unit = update.Add("NormalizeVector3", "Back on the glass");
            update.Wire(motion, unit, "a", "position");
            var onGlass = update.Add("MultiplyVector3", "Glass radius", ("b", "vector3", new double[] { onSphere, onSphere, onSphere }));
            update.Wire(unit, onGlass, "a", "value");
            update.Wire(onGlass, updateOut, "position");
        }
        else update.Wire(motion, updateOut, "position", "position");
        update.Wire(motion, updateOut, "velocity", "velocity");
        if (glowFromCapture)
        {
            // Brighter the closer the hand is (Influence is 1 on the hand's surface).
            var glow = update.Add("Mad", "Glow near the hand", ("b", "float", .15d), ("c", "float", 1d));
            update.Wire(push, glow, "a", "influence");
            var rgba = update.Add("ComposeVector4", "Tint", ("r", "float", color[0]), ("g", "float", color[1]), ("b", "float", color[2]));
            update.Wire(glow, rgba, "a", "value");
            var tint = update.Add("Vector4ToColor", "Particle color");
            update.Wire(rgba, tint, "a", "value");
            update.Wire(tint, updateOut, "color");
        }

        var particle = new Builder();
        particle.AddChild("CpuParticleSpawn", "Spawn", spawn.Graph);
        particle.AddChild("CpuParticleUpdate", "Update", update.Graph);
        var material = particle.Add("CpuParticleInputMaterial", "Material");
        // With a stretch the sprite lies along its velocity: a spark that moves is a streak, one that rests is a dot.
        var draw = stretch > 0
            ? particle.AddChild("CpuParticleSpriteDraw", "Glow", WithStretch(RenderGraphPresets.Apply(
                GraphNodeDefinition.All.Single(item => item.TypeName == "CpuParticleSpriteDraw").Kind, null, RenderGraphPresets.StretchBySpeed), stretch))
            : particle.Add("CpuParticleSpriteDraw", "Glow", ("assetPath", "string", ""),
                ("textureSource", "enum:ab42721e-d2c3-43e9-a96d-c80000000001", 0));
        particle.Wire(material, draw, "material", "value");
        return particle.Graph;
    }

    private static void Material(Builder root, Guid system)
    {
        var texture = root.Add("ProceduralTexture", "Glow texture");
        var material = root.Add("ProceduralMaterial", "Glow material", ("blend", "string", "additive"));
        root.Wire(texture, material, "texture0", "value");
        Material(root, system, material);
    }

    private static void Material(Builder root, Guid system, Guid material)
    {
        var input = root.Graph.Nodes.Single(node => node.Id == system).ChildGraph!.Nodes.Single(node => node.Kind.Value == "CpuParticleInputMaterial");
        root.Wire(material, system, CpuParticleSchema.PortId(input.Id), "value");
    }

    private static GraphSnapshot Tagged(GraphSnapshot graph, Func<GraphNodeSnapshot, IReadOnlyList<string>> tags) => graph with
    {
        Nodes = graph.Nodes.Select(node => node with { Parameters = GraphLayers.WithTags(node.Parameters, tags(node)) }).ToArray()
    };

    private static GraphSnapshot WithChild(GraphSnapshot graph, Guid container, GraphSnapshot child) =>
        graph with { Nodes = graph.Nodes.Select(node => node.Id == container ? node with { ChildGraph = child } : node).ToArray() };
}
