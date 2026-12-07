using System.Text.Json;
using LiberaGpu.Core;
using LiberaFx.Services.Gpu;
using LiberaFx.Models.Graph;

namespace LiberaFx.Services.Samples;

// W7 samples (world-layers.md §0, §4.6, §8): Field writes and the game glue.
public static partial class ParticleSamples
{
    public const string ExplosionBlast = "Blast";
    public const string ExplosionAir = "Air";
    public const string PlasmaHand = "Hand";
    public const string PlasmaArcs = "Arcs";
    public const string PlasmaFilaments = "Filaments";
    public const double PlasmaRadius = 1;

    private const string ShapeEnum = "enum:a17e0000-82d7-4b6a-9f15-6e2d0a7b5e12";
    private const string PushEnum = "enum:a17e0000-82d7-4b6a-9f15-6e2d0a7b5e13";
    private const string TimeEnum = "enum:a17e0000-82d7-4b6a-9f15-6e2d0a7b5e14";

    // An explosion: Blast publishes a point that pushes out (negative Strength) for 0.15 s,
    // pushes the game's rigid bodies once, and leaves its push in the air for 1.5 s. The dust
    // around it reads every Libera.Wind Field (Air), so it keeps drifting after the blast.
    private static GraphSnapshot FieldExplosion()
    {
        var root = new Builder();
        root.System(false, 160, 0, .7, [1, .6, .25, 1], name: "Flash", size: .16);
        var dust = root.AddChild("CpuParticle", "Dust", Drifting(ExplosionAir, "On the ground", [4, .6, 4], [0, .3, 0],
                [.75, .65, .5, .9], 6, .1, .96, glowFromCapture: false),
            ("capacity", "int", 512), ("burst", "int", 360), ("rate", "float", 0d));
        Material(root, dust);
        root.Comment("FieldExplosion · Publish Field (burst, physics, Linger) → World Field\n" +
            "The World Field graph's Blast pushes out from the center (Strength -50) for 0.15 s. It also pushes the game's rigid bodies once (Also push engine physics) " +
            "and leaves its push in the air for 1.5 s (Linger), so the dust, which reads every Libera.Wind Field through Air, keeps drifting after the blast. " +
            "Other effects that read Libera.Wind are blown too.\nPreview: 60 FPS, frames 0–300.\n" +
            "Blast は中心から外へ 0.15 秒だけ押し（強さ -50）、ゲームの剛体を 1 回押し、押す力を 1.5 秒空気に残します（Linger）。Air で Libera.Wind を読む砂ぼこりは、爆発の後も流れ続けます。");
        var graph = GraphLayers.Ensure(root.Graph, GraphLayer.Field, out var fieldLayer);
        var fields = new Builder();
        fields.Add("WorldFieldPublishAttractor", ExplosionBlast, ("fieldName", "string", ExplosionBlast), ("radius", "float", 6d),
            ("strength", "float", -50d), ("coreShape", ShapeEnum, 0), ("forceMode", PushEnum, 0), ("timeShape", TimeEnum, 1),
            ("duration", "float", .15), ("physics", "bool", true), ("linger", "float", 1.5));
        fields.Add("WorldFieldCollectFields", ExplosionAir, ("fieldName", "string", ExplosionAir), ("excludeSelf", "bool", false));
        return WithChild(graph, fieldLayer.Id, Tagged(fields.Graph, _ => ["Libera.Wind"]));
    }

    // World forces on a Fluid 2D (world-layers.md §4.6): Breeze publishes a wind along +X; the smoke reads
    // every Libera.Wind Field through Air as a World force, so it leans to the right. Lingering wind that
    // other effects leave (FieldExplosion's Blast) is part of Air too.
    public const string FluidWindAir = "Air";
    public const string FluidWindBreeze = "Breeze";

    private static GraphSnapshot FluidWind()
    {
        var root = new Builder();
        var fluid = Fluid2DPresets.Create(Fluid2DModel.Smoke) with
        {
            WorldForces = [new FluidWorldForce { Field = FluidWindAir, Output = FluidWorldForceOutput.Force, Strength = 1 }]
        };
        root.Add(GpuParticleEditorService.FluidKind.Value, "Smoke in the wind", (GpuParticleEditorService.ParameterId, "gpuState",
            JsonSerializer.SerializeToElement(new GpuEditorState
            {
                ResourceAssetPaths = new() { ["billboardTexture"] = "builtin:white" },
                RendererSettings = new() { ["renderStep"] = new(SizeScale: 1) },
                Fluid2D = fluid, FluidRenderer = new(Fluid2DPresets.RendererMaterial(Fluid2DModel.Smoke), 1)
            }, GpuParticleEditorService.Json)));
        root.Comment("FluidWind · World Field → Fluid 2D World force\n" +
            "The World Field graph's Breeze blows along +X. The smoke reads every Libera.Wind Field through Air (Fluid settings → World Field forces), " +
            "so it rises and leans to the right. Wind other effects leave in the air (Publish Field → Linger, as in FieldExplosion) blows it too.\n" +
            "Preview: 60 FPS, frames 0–600. Plays on Unreal, Unity and Godot.\n" +
            "Breeze が +X 方向に風を吹かせ、煙は Air で Libera.Wind を読んで右へなびきます。他のエフェクトが残した風（Linger）でも流れます。");
        var graph = GraphLayers.Ensure(root.Graph with { AutoDestroyWhenIdle = false }, GraphLayer.Field, out var fieldLayer);
        var fields = new Builder();
        fields.Add("WorldFieldPublishAttractor", FluidWindBreeze, ("fieldName", "string", FluidWindBreeze), ("radius", "float", 4d),
            ("strength", "float", 1d), ("coreShape", ShapeEnum, 0), ("forceMode", PushEnum, 1),
            ("direction", "vector3", new double[] { 1, 0, 0 }), ("timeShape", TimeEnum, 0));
        fields.Add("WorldFieldCollectFields", FluidWindAir, ("fieldName", "string", FluidWindAir), ("excludeSelf", "bool", false));
        return WithChild(graph, fieldLayer.Id, Tagged(fields.Graph, _ => ["Libera.Wind"]));
    }

    // A plasma ball: sparks run over a glass sphere of radius 1 and the World Topology graph draws a
    // filament from the center to each (Arcs remembers them; Radial). A hand the game registers with a
    // Libera Field Source tagged Libera.Hand pulls the sparks toward it (Collect External Shapes with a
    // negative Push strength), so the filaments reach for the hand.
    private static GraphSnapshot FieldPlasmaBall()
    {
        var root = new Builder();
        var sparks = root.AddChild("CpuParticle", "Sparks", Drifting(PlasmaHand, "On the glass", [PlasmaRadius, PlasmaRadius, PlasmaRadius], [0, 0, 0],
                [.75, .45, 1, 1], .9, .07, .99, glowFromCapture: true, onSphere: PlasmaRadius),
            ("capacity", "int", 128), ("burst", "int", 12), ("rate", "float", 14d));
        Material(root, sparks);
        root.Add("RibbonDraw", PlasmaFilaments, (TopologyLayer.DrawParameter, "string", PlasmaFilaments),
            ("assetPath", "string", TopologyLayer.MigratedRibbonTexture), ("width", "float", .03d), ("tint", "vector4", new double[] { .7, .5, 1, .9 }));
        root.Comment("FieldPlasmaBall · Collect External Shapes + Field topology (W7a)\n" +
            "Sparks run over a glass ball of radius 1; Arcs remembers them and the World Topology graph draws a filament from the center to each. " +
            "Put a Libera Field Source tagged Libera.Hand on the player's hand (Unreal / Unity component, Godot node): Hand collects it with a negative Push strength, " +
            "so the sparks gather where the hand is and the filaments reach for it.\nPreview: 60 FPS, frames 0–600 (no hand in the preview).\n" +
            "ガラス玉の表面を火花が走り、中心から火花へ放電の線を引きます。プレイヤーの手に Libera.Hand タグの Libera Field Source を付けると、火花と線が手に引き寄せられます。");
        var graph = root.Graph;
        graph = graph with
        {
            Nodes = graph.Nodes.Select(node => node.Id == sparks
                ? node with { Parameters = GraphLayers.WithTags(node.Parameters, ["Libera.Spark"]) } : node).ToArray()
        };
        graph = GraphLayers.Ensure(graph, GraphLayer.Field, out var fieldLayer);
        var fields = new Builder();
        fields.Add("WorldFieldCollectExternal", PlasmaHand, ("fieldName", "string", PlasmaHand), ("radius", "float", 3d), ("strength", "float", -40d));
        fields.Add("WorldFieldCollectParticles", PlasmaArcs, ("fieldName", "string", PlasmaArcs), ("radius", "float", PlasmaRadius * 1.5),
            ("excludeSelf", "bool", false), ("memory", "bool", true), ("forget", "float", 0d), ("maxSources", "int", 128));
        graph = WithChild(graph, fieldLayer.Id, Tagged(fields.Graph, node => node.Name == PlasmaHand ? ["Libera.Hand"] : ["Libera.Spark"]));
        graph = GraphLayers.Ensure(graph, GraphLayer.Topology, out var topologyLayer);
        var topology = new Builder();
        var source = topology.Add("TopologySource", PlasmaArcs, (TopologyLayer.SourceParameter, "string", PlasmaArcs));
        var radial = topology.Add("TopologyRadial", "Radial", ("tailWidth", "float", .2d), ("tailAlpha", "float", .6d));
        var output = topology.Add("TopologyOutput", PlasmaFilaments, (TopologyLayer.OutputParameter, "string", PlasmaFilaments));
        topology.Wire(source, radial, TopologyLayer.DrawPort);
        topology.Wire(radial, output, TopologyLayer.DrawPort);
        return WithChild(graph, topologyLayer.Id, topology.Graph);
    }

    // Particles placed on an ellipsoid shell (scale, offset) that add a World Field's Force to their
    // velocity every step, with drag. onSphere keeps them on a sphere of that radius; glowFromCapture
    // brightens what the effect's remembering Field holds (unused by the explosion's dust).
    private static GraphSnapshot Drifting(string field, string placeName, double[] scale, double[] offset, double[] color,
        double life, double size, double drag, bool glowFromCapture, double onSphere = 0)
    {
        var spawn = new Builder();
        var entry = spawn.Add("CpuParticleStageEvent", "Spawn");
        var spawnOut = spawn.Add("CpuParticleAttributesOutput", "Spawn output");
        spawn.Wire(entry, spawnOut, "signal", "then");
        var shape = spawn.Add("CpuParticleEmitterSphere", "Random direction", ("radius", "float", 1d));
        var normalized = spawn.Add("NormalizeVector3", "Unit direction");
        spawn.Wire(shape, normalized, "a", "value");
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
            var glow = update.Add("Add", "Glow near the hand", ("b", "float", .6d));
            update.Wire(push, glow, "a", "influence");
            var rgba = update.Add("ComposeVector4", "Tint", ("r", "float", color[0]), ("g", "float", color[1]), ("b", "float", color[2]));
            update.Wire(glow, rgba, "a");
            var tint = update.Add("Vector4ToColor", "Particle color");
            update.Wire(rgba, tint, "a", "value");
            update.Wire(tint, updateOut, "color");
        }

        var particle = new Builder();
        particle.AddChild("CpuParticleSpawn", "Spawn", spawn.Graph);
        particle.AddChild("CpuParticleUpdate", "Update", update.Graph);
        var material = particle.Add("CpuParticleInputMaterial", "Material");
        var draw = particle.Add("CpuParticleSpriteDraw", "Glow", ("assetPath", "string", ""),
            ("textureSource", "enum:ab42721e-d2c3-43e9-a96d-c80000000001", 0), ("blendMode", "string", "Additive"));
        particle.Wire(material, draw, "material", "value");
        return particle.Graph;
    }

    private static void Material(Builder root, Guid system)
    {
        var texture = root.Add("ProceduralTexture", "Glow texture");
        var material = root.Add("ProceduralMaterial", "Glow material");
        root.Wire(texture, material, "texture0", "value");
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
