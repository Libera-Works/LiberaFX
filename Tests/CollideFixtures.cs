using System.Text.Json;
using LiberaFx.Converter.Cpu;
using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Gpu;
using static LiberaFx.Services.Samples.ParticleSamples;

namespace LiberaFx.Tests;

// The collision samples as they were until #368, which merged and rebuilt them: the checks and the engine tests count their particles
// (#167, #175, docs/design/collide-shapes.md).
//   Sparks      burst from 1.2 m, bounce on the ground (Collide Plane) and off a crate (Collide Box).
//   Rain        hits a roof (Collide Box) and the ground; a ground Hit fires Emit Event, ends the drop and becomes splash droplets.
//   Debris      the GPU twin of the sparks: Collide Shape (plane, box) in the GPU Update.
//   SceneDepth  sparks bounce off whatever the camera sees (Collide Scene Depth, the engine's depth).
//   GpuSplash   GPU rain; a ground Hit fires Emit Event and ends the drop; GPU Event Points feed CPU splashes.
internal static class CollideFixtures
{
    internal const string RainEventSet = "Ground hits", GpuSplashEventSet = "Drop hits";
    private const double GpuSplashRadius = 0.01, GpuSplashRate = 240;
    private static readonly double[] CollideCrateCenter = [1.2, 0.3, 0], CollideCrateHalf = [0.3, 0.3, 0.3];
    private static readonly double[] CollideRoofCenter = [0, 2, 0], CollideRoofHalf = [1.2, 0.25, 1.2];

    internal static GraphSnapshot Sparks()
    {
        var root = new Builder();
        CollideSystem(root, "Sparks", rate: 0, burst: 160, origin: [0, 1.2, 0], speed: 3.5, up: 3, life: 3, size: .04,
            color: [1, .7, .25, 1], bounce: .55, friction: .25, crate: true, roof: false, groundEvent: false);
        return Place(root.Graph, "CpuCollideSparks");
    }

    internal static GraphSnapshot Rain()
    {
        var root = new Builder();
        CollideSystem(root, "Rain", rate: 80, burst: 0, origin: [0, 5, 0], speed: 0, up: -6, life: 3, size: .025,
            color: [.6, .75, 1, .8], bounce: 0, friction: .6, crate: false, roof: true, groundEvent: true);
        EventReader(root, "Splash", RainEventSet, RainSplashDropletsPerEvent, speed: 1.4, up: 2, life: .4, gravity: -9.81, size: .04,
            color: [.7, .85, 1, .9]);
        Events(root, "Rain ground hits", "Rain", RainEventSet);
        return Place(root.Graph, "CpuCollideRain");
    }

    internal static GraphSnapshot SceneDepth()
    {
        var root = new Builder();
        CollideSystem(root, "Sparks", rate: 0, burst: 160, origin: [0, 1.2, 0], speed: 3.5, up: 3, life: 3, size: .04,
            color: [1, .7, .25, 1], bounce: .55, friction: .25, crate: false, roof: false, groundEvent: false, scene: true);
        return Place(root.Graph, "CpuCollideSceneDepth");
    }

    internal static GraphSnapshot Debris()
    {
        var root = new Builder();
        GpuDebris(root);
        return Place(root.Graph, "GpuCollideDebris");
    }

    internal static GraphSnapshot GpuSplash()
    {
        var root = new Builder();
        GpuSplash(root);
        return Place(root.Graph, "GpuCollideSplash");
    }

    private static void Events(Builder root, string name, string system, string set)
    {
        var attributes = new Builder();
        var points = attributes.Add(PointSetTable.EventsKind, name, ("system", "string", system), ("events", "string", "emitted"));
        var output = attributes.Add(PointSetTable.OutputKind, "Point Set", ("name", "string", set));
        attributes.Wire(points, output, "model", "points");
        root.AddChild(GraphLayers.AttributeLayerKind, "Attribute Graph", attributes.Graph);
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
        Events(root, "Drop hits", "Drops", GpuSplashEventSet);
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
