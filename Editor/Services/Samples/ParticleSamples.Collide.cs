using LiberaFx.Converter.Cpu;
using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Graph;

namespace LiberaFx.Services.Samples;

// Collision without a Field (docs/design/collide-shapes.md). Each sample draws the shapes that its particles hit.
//   CpuCollideSparks  a shower of sparks: Collide Plane (ground), Collide Box (crate) and Collide Scene Depth (whatever the camera sees).
//   CpuCollideRain    rain runs off a roof (Collide Box); a drop that hits the ground fires Emit Event, and Event Points make a splash of it.
//   GpuCollideDebris  embers on the GPU: Collide Shape (plane, box); a hard hit fires Emit Event, and a CPU flash lights up there.
public static partial class ParticleSamples
{
    public static IReadOnlyList<string> CollideNames => ["CpuCollideSparks", "CpuCollideRain", "GpuCollideDebris"];
    internal const string CollideHits = "Ground hits", EmberHits = "Hard hits";

    // The roof is thicker than a drop's way in one step (about 0.2 m at 11 m/s and 60 Hz), so no drop passes through it between two steps.
    private static readonly double[] RoofCenter = [0, 2, 0], RoofHalf = [1.2, .25, 1.2], CrateCenter = [.8, .3, 0], CrateHalf = [.3, .3, .3];
    private static readonly double[] Ground = [0, 1, 0];

    private static GraphSnapshot Collide(string name)
    {
        var root = new Builder();
        if (name == "CpuCollideRain") Rain(root);
        else if (name == "CpuCollideSparks") CollideSparks(root);
        else Embers(root);
        return root.Graph;
    }

    private static void Rain(Builder root)
    {
        root.Comment("CpuCollideRain · Update: Integrate Motion → Collide Box (roof) → Collide Plane (ground) → Hit → Compare → Emit Event, Life 0 → Event Points → Splash\n" +
            "The drops run over the roof and off its edge (Bounce 0, little Friction). A drop that reaches the ground fires Emit Event from its Hit and ends. Event Points \"Ground hits\" starts 5 droplets at each of these places.\n" +
            "雨粒は屋根の上を流れて端から落ちます（Bounce 0、小さい Friction）。地面に着いた粒は Hit からイベントを出して消え、Event Points「Ground hits」がその場所ごとにしぶきを 5 粒出します。");
        var spawn = new FireStage(update: false);
        spawn.Set("position", spawn.G.Emit("Rain area", "Rain area", "Box", [2, .2, 2], [0, 5, 0]), "position");
        spawn.Set("velocity", spawn.G.Add("FloatX3", "Slanting fall", ("value", "vector3", new[] { 1.6, -8, 0 })), null);
        Looks(spawn, life: 3, size: [.03, .16], color: [1, 1, 1, .55]);
        var (update, motion) = Falling(-9.81);
        CollideHit(update, ref motion, "CollideBox", "Roof", .01, 0, .02, ("center", "vector3", RoofCenter), ("halfSize", "vector3", RoofHalf));
        var ground = CollideHit(update, ref motion, "CollidePlane", "Ground", .01, 0, .02, ("normal", "vector3", Ground));
        Moved(update, motion);
        var touched = update.G.Add("Compare", "Hit the ground?", ("operation", "enum:e9778c40-209b-4ce8-918d-35c000000010", 5),
            ("mode", "enum:e9778c40-209b-4ce8-918d-35c000000011", 1));
        update.G.Wire(ground, touched, "a", "hit");
        update.G.Wire(update.G.Add("Float", "Half", ("value", "float", .5)), touched, "b");
        var hit = update.G.Add("CpuParticleEmitEvent", "Emit Event");
        update.G.Wire(touched, hit, "signal", "event");
        update.G.Wire(hit, update.G.Add("CpuParticleSetLife", "Life 0", ("value", "float", 0d)), "signal", "then");
        var water = FireMaterial(root, "Water", GlowingLineMaterial.Create([.5f, .72f, 1], sprite: true));
        FireSystem(root, "Rain", 2048, ParticleEmission.Create(Guid.NewGuid(), 420, 0).ChildGraph!, spawn, update, water, stretch: .14);

        var splash = new FireStage(update: false);
        splash.Set("position", AtEvent(splash.G, CollideHits, 5), "Position");
        var outward = splash.G.Add("MultiplyVector3", "Outward speed", ("b", "vector3", new[] { 1.1, .6, 1.1 }));
        splash.G.Wire(splash.G.RandomInBall("Random direction"), outward, "a", "value");
        var crown = splash.G.Add("AddVector3", "Outward + up", ("b", "vector3", new[] { 0, 1.7, 0 }));
        splash.G.Wire(outward, crown, "a");
        splash.Set("velocity", crown, null);
        Looks(splash, life: .36, size: [.03, .05], color: [1, 1, 1, .8]);
        var (falls, flight) = Falling(-9.81);
        Moved(falls, flight);
        FireSystem(root, "Splash", 4096, Emission(0, CollideHits, 5), splash, falls, water, stretch: .3);
        Events(root, "Rain", CollideHits);
        Solid(root, "Roof", RoofCenter, RoofHalf);
        GroundPlate(root, x: 0);
    }

    private static void CollideSparks(Builder root)
    {
        root.Comment("CpuCollideSparks · Update: Integrate Motion → Collide Plane (ground) → Collide Box (crate) → Collide Scene Depth → output\n" +
            "Collide Plane and Collide Box need no Field and nothing from the engine: they bounce the sparks off the ground and the crate that this sample draws. Collide Scene Depth also bounces them off whatever the camera sees in your level. " +
            "For that the engine copies the picture's depth for the CPU while the effect plays, which costs a little; delete the node if you do not need it.\n" +
            "「平面に衝突」と「箱に衝突」は Field もエンジンの情報も使わず、このサンプルが描く地面と箱で火花を跳ね返します。「シーンの深度に衝突」は、レベルの中でカメラに映っている物でも跳ね返します。そのために、再生中はエンジンが画面の深度を CPU 用にコピーするので、少し負荷がかかります。要らなければノードを消してください。");
        var spawn = new FireStage(update: false);
        spawn.Set("position", spawn.G.Add("FloatX3", "Where they fly off", ("value", "vector3", new[] { -.5, 1.5, 0 })), null);
        var spread = spawn.G.Add("MultiplyVector3", "Spread", ("b", "vector3", new[] { 1.1, 1.1, 1.1 }));
        spawn.G.Wire(spawn.G.RandomInBall("Random direction"), spread, "a", "value");
        var thrown = spawn.G.Add("AddVector3", "Toward the crate", ("b", "vector3", new[] { 2.3, 1, 0 }));
        spawn.G.Wire(spread, thrown, "a");
        spawn.Set("velocity", thrown, null);
        Looks(spawn, life: 1.7, size: [.045, .05], color: [1, 1, 1, 1]);
        var (update, motion) = Falling(-9.81);
        CollideHit(update, ref motion, "CollidePlane", "Ground", .01, .5, .15, ("normal", "vector3", Ground));
        // The box that collides goes on below the ground: from the edge between the two, a spark comes out at the side and never at the bottom.
        CollideHit(update, ref motion, "CollideBox", "Crate", .01, .5, .15, ("center", "vector3", new[] { CrateCenter[0], 0, CrateCenter[2] }),
            ("halfSize", "vector3", new[] { CrateHalf[0], CrateCenter[1] + CrateHalf[1], CrateHalf[2] }));
        CollideHit(update, ref motion, "CollideSceneDepth", "What the camera sees", .01, .5, .15, ("thickness", "float", .5));
        Moved(update, motion);
        CoolsWithAge(update);
        FireSystem(root, "Sparks", 1024, ParticleEmission.Create(Guid.NewGuid(), 160, 0).ChildGraph!, spawn, update,
            FireMaterial(root, "Spark material", GlowingLineMaterial.Create([1, .5f, .13f], sprite: true, cooling: true)), stretch: .8);
        Solid(root, "Crate", CrateCenter, CrateHalf);
        GroundPlate(root, x: .9);
    }

    private static void Embers(Builder root)
    {
        root.Comment("GpuCollideDebris · GPU Update: collideShape(\"plane:…\"), collideShape(\"box:…\") → emitEvent(hard hit) → Event Points → CPU Flash\n" +
            "Collide Shape is ordinary GPU math, so it runs on every engine without a Field or the scene's depth. An ember that hits fast fires Emit Event. The GPU's events reach the CPU 2 to 3 frames later, where Event Points \"Hard hits\" starts a flash at each place.\n" +
            "Collide Shape は普通の GPU の計算なので、Field もシーンの深度も使わずにどのエンジンでも動きます。強く当たった粒は Emit Event を出します。GPU のイベントは 2〜3 フレーム後に CPU に届き、Event Points「Hard hits」がその場所ごとに閃光を出します。");
        static string V(double[] v) => FormattableString.Invariant($"float3({v[0]}, {v[1]}, {v[2]})");
        var embers = GlowGpuParticle(root, "Embers", capacity: 1024, rate: 110, burst: 0, """
            @Position = float3(-0.5, 1.5, 0);
            let r = float3(random(@Seed + 1u), random(@Seed + 2u), random(@Seed + 3u)) * 2 - float3(1, 1, 1);
            @Velocity = r * 1.3 + float3(2.1, 1.4, 0);
            @Lifetime = 2.4;
            @Size = float2(0.09, 0.09);
            @Color = float4(1, 1, 1, 1);
            """, $$"""
            let step = dt;
            let one = 1;
            let ground = float3(0, 0, 0);
            let up = float3(0, 1, 0);
            @Velocity += float3(0, -9.81, 0) * step;
            let settings = float3(0.02, 0.5, 0.15);
            let moved = @Position + @Velocity * step;
            let crateCenter = {{V(CrateCenter)}};
            let crateHalf = {{V(CrateHalf)}};
            let h1 = collideShape("box:hit", moved, @Velocity, settings, crateCenter, crateHalf);
            let p1 = collideShape("box:position", moved, @Velocity, settings, crateCenter, crateHalf);
            let v1 = collideShape("box:velocity", moved, @Velocity, settings, crateCenter, crateHalf);
            let h2 = collideShape("plane:hit", p1, v1, settings, ground, up);
            let hard = saturate((length(@Velocity) - 2.5) * 100);
            let fired = emitEvent(saturate(h1 + h2) * hard);
            @Position = collideShape("plane:position", p1, v1, settings, ground, up);
            @Velocity = collideShape("plane:velocity", p1, v1, settings, ground, up);
            @Color = float4(one, one, one, saturate(one - @Age / @Lifetime));
            """);
        root.WireGpu(FireMaterial(root, "Ember material", GlowingLineMaterial.Create([1, .5f, .13f], cooling: true, round: true)), embers);
        GpuBounds(root, embers, RendererBounds.Fixed, [1.5, 1.5, 0], [6, 3, 4.5]); // the fast ones roll 6 m far
        var spawn = new FireStage(update: false);
        spawn.Set("position", AtGpuEvent(spawn.G, EmberHits), "Position");
        Looks(spawn, life: .16, size: [.24, .24], color: [1, 1, 1, 1]);
        var (update, motion) = Falling(0);
        Moved(update, motion);
        CoolsWithAge(update);
        FireSystem(root, "Flash", 512, OnEachGpuEvent(EmberHits), spawn, update,
            FireMaterial(root, "Flash material", GlowingLineMaterial.Create([1, .6f, .25f], cooling: true, round: true)));
        Events(root, "Embers", EmberHits);
        Solid(root, "Crate", CrateCenter, CrateHalf);
        GroundPlate(root, x: .9);
    }

    private static void Looks(FireStage spawn, double life, double[] size, double[] color)
    {
        spawn.Set("life", spawn.G.Add("Float", "Life", ("value", "float", life)), null);
        spawn.Set("size", spawn.G.Add("FloatX2", "Size", ("value", "vector2", size)), null);
        spawn.Set("color", spawn.G.Add("Color", "Color", ("value", "color", color)), null);
    }

    private static (FireStage Stage, (Guid Node, string Position, string Velocity) Motion) Falling(double gravity)
    {
        var stage = new FireStage(update: true);
        var motion = stage.G.Add("CpuParticleIntegrateMotion", "Integrate Motion", ("acceleration", "vector3", new[] { 0, gravity, 0 }));
        stage.G.Wire(stage.In, motion, "position", "position");
        stage.G.Wire(stage.In, motion, "velocity", "velocity");
        stage.G.Wire(stage.In, motion, "delta", "stepDelta");
        return (stage, (motion, "position", "velocity"));
    }

    // A Collide node behind the ones before it in the chain.
    private static Guid CollideHit(FireStage stage, ref (Guid Node, string Position, string Velocity) motion, string kind, string name, double radius,
        double bounce, double friction, params (string Id, string Type, object Value)[] shape)
    {
        var node = stage.G.Add(kind, name, [("radius", "float", radius), ("bounce", "float", bounce), ("friction", "float", friction), .. shape]);
        stage.G.Wire(motion.Node, node, "position", motion.Position);
        stage.G.Wire(motion.Node, node, "velocity", motion.Velocity);
        motion = (node, "value", "velocity");
        return node;
    }

    private static void Moved(FireStage stage, (Guid Node, string Position, string Velocity) motion)
    {
        stage.Set("position", motion.Node, motion.Position);
        stage.Set("velocity", motion.Node, motion.Velocity);
    }

    // The alpha is the heat of the glowing line: 1 at birth, 0 at the end.
    private static void CoolsWithAge(FireStage stage)
    {
        var part = stage.G.Add("Divide", "Age ÷ Life");
        stage.G.Wire(stage.In, part, "a", "age");
        stage.G.Wire(stage.In, part, "b", "life");
        var heat = stage.G.Add("Subtract", "Heat", ("a", "float", 1d));
        stage.G.Wire(part, heat, "b");
        var color = stage.G.Add("ComposeVector4", "White, heat in the alpha", ("r", "float", 1d), ("g", "float", 1d), ("b", "float", 1d));
        stage.G.Wire(heat, color, "a");
        var made = stage.G.Add("Vector4ToColor", "Color");
        stage.G.Wire(color, made, "a", "value");
        stage.Set("color", made, null);
    }

    // Emitted events of a system as a Point Set.
    private static void Events(Builder root, string system, string set)
    {
        var attributes = new Builder();
        var points = attributes.Add(PointSetTable.EventsKind, set, ("system", "string", system), ("events", "string", "emitted"));
        var output = attributes.Add(PointSetTable.OutputKind, "Point Set", ("name", "string", set));
        attributes.Wire(points, output, "model", "points");
        root.AddChild(GraphLayers.AttributeLayerKind, "Attribute Graph", attributes.Graph);
    }

    // What the particles hit, drawn: a dark box with light edges.
    private static void Solid(Builder root, string name, double[] center, double[] half)
    {
        var steps = new PictureSteps(0x68);
        var light = steps.Add(20, "Edges", [
            steps.Lines("Left and right edge", steps.Add(4, "Across", [0], [1, 0, 0]), false, (0, 1), (.02, .8), (.035, .16), (.5, .1), (.965, .16), (.98, .8), (1, 1)),
            steps.Lines("Upper and lower edge", steps.Add(4, "Up", [0], [0, 1, 0]), false, (0, 1), (.02, .8), (.035, .2), (.965, .06), (.98, .8), (1, 1))]);
        DrawnModel(root, name, new ProceduralRecipe { Shape = 15, Size = [.. half.Select(value => (float)value * 2)], SegmentsU = 1, SegmentsV = 1 },
            steps.Material(steps.Add(18, "Color", [light, steps.Add(1, "Blue gray", [], [.3f, .36f, .46f, 1])]), "opaque"), center);
    }

    private static void GroundPlate(Builder root, double x)
    {
        var steps = new PictureSteps(0x69);
        var plate = steps.Lines("Fades out", steps.Add(4, "Out from the middle", [0], [0, 1, 0]), false, (0, .5), (.5, .36), (1, 0)); // V of a Disk is its radius
        DrawnModel(root, "Ground", new ProceduralRecipe { Shape = 6, Size = [6, 6, 6], SegmentsU = 48, SegmentsV = 1, PivotMode = 3 },
            steps.Material(steps.Add(18, "Color", [plate, steps.Add(1, "Blue gray", [], [.16f, .2f, .27f, 1])]), "additive"), [x, .005, 0]);
    }

    private static void DrawnModel(Builder root, string name, ProceduralRecipe model, ProceduralRecipe material, double[] at)
    {
        var shape = root.AddProcedural("ProceduralModel", name + " model", model);
        var draw = root.AddChild(DirectDrawSchema.KindName, name, DirectDrawSchema.CreateModelChild(out var modelPin, out var materialPin));
        root.Wire(shape, draw, modelPin, "value");
        root.Wire(root.AddProcedural("ProceduralMaterial", name + " material", material), draw, materialPin, "value");
        root.Wire(root.Add("Transform", name + " placement", ("position", "vector3", at)), draw, "drawMatrix", "value");
    }
}
