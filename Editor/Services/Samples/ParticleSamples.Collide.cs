using System.Text.Json;
using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Graph;
using LiberaFx.Converter.Cpu;
using LiberaFx.Services.Gpu;

namespace LiberaFx.Services.Samples;

// #167 Collision without a Field (docs/design/collide-shapes.md):
//   CpuCollideSparks  sparks burst from 1.2 m, bounce on the ground (Collide Plane) and off a crate (Collide Box).
//   CpuCollideRain    rain hits a roof (Collide Box) and the ground; a ground Hit fires Emit Event and ends the drop,
//                     and each hit becomes splash droplets through Event Points (#152).
//   GpuCollideDebris  the GPU twin of the sparks: Collide Shape (plane, box) in the GPU Update.
//   CpuCollideSceneDepth  #175: sparks bounce off whatever the camera sees (Collide Scene Depth, the engine's depth).
//   GpuCollideSplash  #175: GPU rain; a ground Hit fires Emit Event and ends the drop; GPU Event Points feed CPU splashes.
public static partial class ParticleSamples
{
    public static IReadOnlyList<string> CollideNames => ["CpuCollideSparks", "CpuCollideRain", "GpuCollideDebris", "CpuCollideSceneDepth", "GpuCollideSplash"];
    public const string CollideRainEventSet = "Ground hits", GpuSplashEventSet = "Drop hits";
    /// <summary>GpuCollideSplash: the drops' radius (the height of a resting hit), the most a drop moves in one 1/60 s step
    /// before it lands (it falls from 3 m), and the CPU splash particles spawned a second while there are hits.</summary>
    public const double GpuSplashRadius = 0.01, GpuSplashStepFall = 0.14, GpuSplashRate = 240;

    /// <summary>The crate the sparks and the debris bounce off, and the roof the rain hits (centre, half size). The roof is
    /// thicker than a drop's step (about 0.17 m at 10 m/s, 60 Hz), so no drop passes through it between two steps.</summary>
    public static readonly double[] CollideCrateCenter = [1.2, 0.3, 0], CollideCrateHalf = [0.3, 0.3, 0.3];
    public static readonly double[] CollideRoofCenter = [0, 2, 0], CollideRoofHalf = [1.2, 0.25, 1.2];

    private static GraphSnapshot Collide(string name)
    {
        var root = new Builder();
        if (name == "CpuCollideSparks")
        {
            root.Comment("CpuCollideSparks · Update: Integrate Motion → Collide Plane (ground) → Collide Box (crate) → output\n" +
                "Sparks burst from 1.2 m. Collide Plane keeps them on the ground at y = 0 (Bounce 0.55, Friction 0.25); Collide Box bounces them off a 0.6 m crate at x = 1.2. No Field is needed.\n" +
                "火花は 1.2 m の高さから飛び散ります。「平面に衝突」が y = 0 の地面で跳ね返し（Bounce 0.55、Friction 0.25）、「箱に衝突」が x = 1.2 にある 0.6 m の箱で跳ね返します。Field は使いません。");
            CollideSystem(root, "Sparks", rate: 0, burst: 160, origin: [0, 1.2, 0], speed: 3.5, up: 3, life: 3, size: .04,
                color: [1, .7, .25, 1], bounce: .55, friction: .25, crate: true, roof: false, groundEvent: false);
            return root.Graph;
        }
        if (name == "CpuCollideRain")
        {
            root.Comment("CpuCollideRain · Update: Collide Box (roof) → Collide Plane (ground) → Hit → Compare → Emit Event, Life 0 → Event Points → Splash\n" +
                "Drops fall on a 2.4 m roof (its top at 2.25 m) and slide off it (Bounce 0, Friction 0.6); a drop that reaches the ground fires Emit Event from its Hit and ends. Event Points \"Ground hits\" spawns 6 splash droplets per hit one frame later.\n" +
                "雨粒は 2.4 m の屋根（上面の高さ 2.25 m）に当たって流れ落ちます（Bounce 0、Friction 0.6）。地面に着いた粒は Hit からイベントを出して消え、Event Points「Ground hits」から 1 フレーム後に 6 個のしぶきが出ます。");
            CollideSystem(root, "Rain", rate: 80, burst: 0, origin: [0, 5, 0], speed: 0, up: -6, life: 3, size: .025,
                color: [.6, .75, 1, .8], bounce: 0, friction: .6, crate: false, roof: true, groundEvent: true);
            EventReader(root, "Splash", CollideRainEventSet, RainSplashDropletsPerEvent, speed: 1.4, up: 2, life: .4, gravity: -9.81, size: .04,
                color: [.7, .85, 1, .9]);
            var attributes = new Builder();
            var points = attributes.Add(PointSetTable.EventsKind, "Rain ground hits", ("system", "string", "Rain"), ("events", "string", "emitted"));
            var output = attributes.Add(PointSetTable.OutputKind, "Point Set", ("name", "string", CollideRainEventSet));
            attributes.Wire(points, output, "model", "points");
            root.AddChild(GraphLayers.AttributeLayerKind, "Attribute Graph", attributes.Graph);
            return root.Graph;
        }
        if (name == "CpuCollideSceneDepth")
        {
            root.Comment("CpuCollideSceneDepth · Update: Integrate Motion → Collide Scene Depth → output\n" +
                "Sparks burst from 1.2 m and bounce off whatever the camera sees: the engine hands its scene depth to CPU particles one frame late. Only what is on screen collides; place the effect above a floor in view.\n" +
                "火花は 1.2 m の高さから飛び散り、カメラに映っている物で跳ね返ります。エンジンがシーンの深度を 1 フレーム遅れで CPU パーティクルに渡します。当たるのは画面に映っている物だけです。床が映る所に置いてください。");
            CollideSystem(root, "Sparks", rate: 0, burst: 160, origin: [0, 1.2, 0], speed: 3.5, up: 3, life: 3, size: .04,
                color: [1, .7, .25, 1], bounce: .55, friction: .25, crate: false, roof: false, groundEvent: false, scene: true);
            return root.Graph;
        }
        if (name == "GpuCollideSplash")
        {
            root.Comment("GpuCollideSplash · GPU Update: collideShape(\"plane:hit\") → emitEvent(hit), Life × (1 − Hit) → Event Points \"Drop hits\" → CPU Splash\n" +
                "GPU drops fall from 3 m onto the ground. A drop's Hit fires Emit Event and ends it; the GPU Event Points \"Drop hits\" reach the CPU through the readback (2–3 frames), where Splash puffs spawn at the hits.\n" +
                "GPU の雨粒が 3 m から地面に落ちます。当たった粒は Hit でイベントを出して消えます。GPU のイベントの点「Drop hits」は読み戻しで CPU に届き（2〜3 フレーム）、Splash がその場所にしぶきを出します。");
            GpuSplash(root);
            return root.Graph;
        }
        root.Comment("GpuCollideDebris · GPU Update: collideShape(\"plane:…\") then collideShape(\"box:…\")\n" +
            "The GPU twin of CpuCollideSparks: Collide Shape is lowered to ordinary GPU math, so it runs on every engine without a Field or the scene depth.\n" +
            "CpuCollideSparks の GPU 版です。Collide Shape は普通の GPU の計算に置き換わるので、Field もシーンの深度も使わずにどのエンジンでも動きます。");
        GpuDebris(root);
        return root.Graph;
    }

    private static void CollideSystem(Builder root, string name, double rate, double burst, double[] origin, double speed, double up,
        double life, double size, double[] color, double bounce, double friction, bool crate, bool roof, bool groundEvent,
        bool scene = false)
    {
        var spawn = new Builder();
        var entry = spawn.Add("CpuParticleStageEvent", "Spawn");
        var output = spawn.Add("CpuParticleAttributesOutput", "Spawn output");
        spawn.Wire(entry, output, "signal", "then");
        if (roof)
            spawn.Wire(spawn.Emit("Rain area", "Rain area", "Box", [2, .2, 2], origin), output, "position", "position");
        else
            spawn.Wire(spawn.Add("FloatX3", "Burst point", ("value", "vector3", origin)), output, "position");
        var velocity = spawn.Add("AddVector3", "Outward + up", ("b", "vector3", new double[] { 0, up, 0 }));
        if (speed > 0)
        {
            var outward = spawn.Add("MultiplyVector3", "Outward speed", ("b", "vector3", new[] { speed, speed, speed }));
            spawn.Wire(spawn.RandomInBall("Random direction"), outward, "a", "value");
            spawn.Wire(outward, velocity, "a");
        }
        spawn.Wire(velocity, output, "velocity");
        spawn.Wire(spawn.Add("Float", "Life", ("value", "float", life)), output, "life");
        spawn.Wire(spawn.Add("FloatX2", "Size", ("value", "vector2", new[] { size, size })), output, "size");
        spawn.Wire(spawn.Add("Color", "Colour", ("value", "color", color)), output, "color");

        var update = new Builder();
        var tick = update.Add("CpuParticleStageEvent", "Update");
        var input = update.Add("CpuParticleAttributesInput", "Particle attributes");
        var motion = update.Add("CpuParticleIntegrateMotion", "Velocity + gravity", ("acceleration", "vector3", new double[] { 0, -9.81, 0 }));
        update.Wire(input, motion, "position", "position");
        update.Wire(input, motion, "velocity", "velocity");
        update.Wire(input, motion, "delta", "stepDelta");
        var (position, positionPort, moving, movingPort) = (motion, "position", motion, "velocity");
        Guid Shape(string kind, string label, params (string Id, string Type, object Value)[] shape)
        {
            var settings = new (string, string, object)[] { ("radius", "float", size * .5), ("bounce", "float", bounce), ("friction", "float", friction) };
            var node = update.Add(kind, label, [.. settings, .. shape]);
            update.Wire(position, node, "position", positionPort);
            update.Wire(moving, node, "velocity", movingPort);
            (position, positionPort, moving, movingPort) = (node, "value", node, "velocity");
            return node;
        }
        if (roof) Shape("CollideBox", "Roof", ("center", "vector3", CollideRoofCenter), ("halfSize", "vector3", CollideRoofHalf));
        if (crate) Shape("CollideBox", "Crate", ("center", "vector3", CollideCrateCenter), ("halfSize", "vector3", CollideCrateHalf));
        var ground = scene ? Shape("CollideSceneDepth", "Scene", ("thickness", "float", .5))
            : Shape("CollidePlane", "Ground", ("normal", "vector3", new double[] { 0, 1, 0 }));
        var updated = update.Add("CpuParticleAttributesOutput", "Update output");
        update.Wire(position, updated, "position", positionPort);
        update.Wire(moving, updated, "velocity", movingPort);
        update.Wire(tick, updated, "signal", "then");
        if (groundEvent)
        {
            // A ground Hit: Emit Event records it for Event Points, then Life 0 ends the drop.
            var touched = update.Add("Compare", "Hit the ground?", ("operation", "enum:e9778c40-209b-4ce8-918d-35c000000010", 5),
                ("mode", "enum:e9778c40-209b-4ce8-918d-35c000000011", 1));
            update.Wire(ground, touched, "a", "hit");
            update.Wire(update.Add("Float", "Half", ("value", "float", .5)), touched, "b");
            var hit = update.Add("CpuParticleEmitEvent", "Emit Event");
            update.Wire(touched, hit, "signal", "event");
            var end = update.Add("CpuParticleSetLife", "Life 0", ("value", "float", 0d));
            update.Wire(hit, end, "signal", "then");
        }
        var emission = ParticleEmission.Create(Guid.NewGuid(), rate, burst).ChildGraph!;
        var particle = new Builder();
        particle.AddChild("ParticleEmission", "Emission", emission);
        particle.AddChild("CpuParticleSpawn", "Spawn", spawn.Graph);
        particle.AddChild("CpuParticleUpdate", "Update", update.Graph);
        var material = particle.Add("CpuParticleInputMaterial", "Material");
        var draw = particle.Add("CpuParticleSpriteDraw", "Procedural glow", ("assetPath", "string", ""),
            ("textureSource", "enum:ab42721e-d2c3-43e9-a96d-c80000000001", 0));
        particle.Wire(material, draw, "material", "value");
        var system = root.AddChild("CpuParticle", name, particle.Graph, ("capacity", "int", 4096));
        var texture = root.Add("ProceduralTexture", name + " texture");
        var procedural = root.Add("ProceduralMaterial", name + " material", ("blend", "string", "additive"));
        root.Wire(texture, procedural, "texture0", "value");
        root.Wire(procedural, system, CpuParticleSchema.PortId(material), "value");
    }

    private static void GpuSplash(Builder root)
    {
        var program = GpuSamples.CreateEmitter(256);
        var spawn = GpuDsl.Compile("""
            @Position = float3(random(@Seed + 1u) * 4 - 2, 3, random(@Seed + 2u) * 4 - 2);
            @Velocity = float3(0, -2, 0);
            @Lifetime = 3;
            @Size = float2(0.04, 0.12);
            @Color = float4(0.6, 0.75, 1, 0.8);
            """, "spawn", KernelStage.Spawn);
        var update = GpuDsl.Compile(FormattableString.Invariant($$"""
            @Velocity += float3(0, -9.81, 0) * dt;
            let settings = float3({{GpuSplashRadius}}, 0, 0.6);
            let moved = @Position + @Velocity * dt;
            let hit = collideShape("plane:hit", moved, @Velocity, settings, float3(0, 0, 0), float3(0, 1, 0));
            @Position = collideShape("plane:position", moved, @Velocity, settings, float3(0, 0, 0), float3(0, 1, 0));
            @Velocity = collideShape("plane:velocity", moved, @Velocity, settings, float3(0, 0, 0), float3(0, 1, 0));
            let fired = emitEvent(hit);
            @Lifetime = @Lifetime * (1 - hit);
            """), "update", KernelStage.Update);
        program = program with { Id = "collideSplash", Kernels = [spawn, update] };
        var state = new GpuEditorState { Program = program, RendererSettings = new() { ["renderStep"] = new(SizeScale: 1) } };
        var emission = ParticleEmission.Create(Guid.NewGuid(), 60, 0);
        var child = new GraphSnapshot([emission], []);
        state = GpuParticleEditorService.WithEmissionDefaults(state, child);
        root.AddChild("GpuParticle", "Drops", child,
            (GpuParticleEditorService.ParameterId, "gpuState", JsonSerializer.SerializeToElement(state, GpuParticleEditorService.Json)));
        root.System(false, 0, GpuSplashRate, .4, [.7, .85, 1, .9], pointSet: GpuSplashEventSet, pointSetDomain: "vertex", name: "Splash", size: .03);
        var attributes = new Builder();
        var points = attributes.Add(PointSetTable.EventsKind, "Drop hits", ("system", "string", "Drops"), ("events", "string", "emitted"));
        var output = attributes.Add(PointSetTable.OutputKind, "Point Set", ("name", "string", GpuSplashEventSet));
        attributes.Wire(points, output, "model", "points");
        root.AddChild(GraphLayers.AttributeLayerKind, "Attribute Graph", attributes.Graph);
    }

    private static void GpuDebris(Builder root)
    {
        static string V(double[] v) => FormattableString.Invariant($"float3({v[0]}, {v[1]}, {v[2]})");
        var program = GpuSamples.CreateEmitter(1024);
        var spawn = GpuDsl.Compile("""
            @Position = float3(0, 1.2, 0);
            let r = float3(random(@Seed + 1u), random(@Seed + 2u), random(@Seed + 3u)) * 2 - float3(1, 1, 1);
            @Velocity = r * 3.5 + float3(0, 3, 0);
            @Lifetime = 3;
            @Size = float2(0.08, 0.08);
            @Color = float4(1, 0.55, 0.2, 1);
            """, "spawn", KernelStage.Spawn);
        var update = GpuDsl.Compile($$"""
            @Velocity += float3(0, -9.81, 0) * dt;
            let settings = float3(0.02, 0.55, 0.25);
            let moved = @Position + @Velocity * dt;
            let crateCenter = {{V(CollideCrateCenter)}};
            let crateHalf = {{V(CollideCrateHalf)}};
            let p1 = collideShape("box:position", moved, @Velocity, settings, crateCenter, crateHalf);
            let v1 = collideShape("box:velocity", moved, @Velocity, settings, crateCenter, crateHalf);
            @Position = collideShape("plane:position", p1, v1, settings, float3(0, 0, 0), float3(0, 1, 0));
            @Velocity = collideShape("plane:velocity", p1, v1, settings, float3(0, 0, 0), float3(0, 1, 0));
            @Color.a = saturate(@Lifetime - @Age);
            """, "update", KernelStage.Update);
        program = program with { Id = "collideDebris", Kernels = [spawn, update] };
        var state = new GpuEditorState { Program = program, RendererSettings = new() { ["renderStep"] = new(SizeScale: 1) } };
        var emission = ParticleEmission.Create(Guid.NewGuid(), 0, 160);
        var child = new GraphSnapshot([emission], []);
        state = GpuParticleEditorService.WithEmissionDefaults(state, child);
        root.AddChild("GpuParticle", "Debris", child,
            (GpuParticleEditorService.ParameterId, "gpuState", JsonSerializer.SerializeToElement(state, GpuParticleEditorService.Json)));
    }
}
