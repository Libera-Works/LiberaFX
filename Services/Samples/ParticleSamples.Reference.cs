using System.Text.Json;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Compilation;

namespace LiberaFx.Services.Samples;

// #163 reference effects: the everyday effects of other engines built with the Effect Graph only (CPU particles,
// Direct Draw, procedural textures / models / materials, curves and Render Graph presets; no Field, Topology or
// Attribute graphs). Each layer is an ordinary CPU Particle whose Spawn and Update read like the usual modules:
// shape, start speed, lifetime, gravity, drag, size over life and colour over life. They are starting points to tune.
// The trail reference draws a Ribbon Point History with a Direct Ribbon Renderer (Max Length, Tile (World)).
public static partial class ParticleSamples
{
    // A computed property: Names (another part of this class) reads it while its own static fields initialise.
    public static IReadOnlyList<string> ReferenceNames =>
        ["ReferenceFire", "ReferenceSmoke", "ReferenceSparks", "ReferenceExplosion", "ReferenceHitImpact",
         "ReferenceMuzzleFlash", "ReferenceMagicCircle", "ReferenceRainSnow", "ReferencePortal", "ReferenceTrail"];

    private enum EmitShape { Point, Sphere, Box, Circle }
    private enum Look { Glow, Smoke }

    // One layer: the values a designer sets on a module stack. Sizes are metres, speeds m/s, times seconds.
    private sealed record Layer(string Name)
    {
        public int Capacity { get; init; } = 1024;
        public double Rate { get; init; }
        public double Burst { get; init; }
        public EmitShape Shape { get; init; } = EmitShape.Point;
        public double[] ShapeSize { get; init; } = [.1, .1, .1];  // sphere / circle radius = [0]; box half extent
        public double[] ShapeCenter { get; init; } = [0, 0, 0];
        public double[] Velocity { get; init; } = [0, 0, 0];       // in the emitter's space
        public double[] VelocitySpread { get; init; } = [0, 0, 0]; // ± random added per axis
        public (double Min, double Max) RadialSpeed { get; init; } = (0, 0);
        public (double Min, double Max) Life { get; init; } = (1, 1);
        public double[] Size { get; init; } = [.2, .2];
        public double SizeRandom { get; init; }                      // ± fraction of Size
        public (double Start, double End) SizeOverLife { get; init; } = (1, 1);
        public double[] Gravity { get; init; } = [0, 0, 0];
        public double Drag { get; init; }
        // Curl noise force (#166): acceleration CurlNoise(position × NoiseFrequency + time × NoiseFlow) × NoiseStrength.
        public double NoiseStrength { get; init; }
        public double NoiseFrequency { get; init; } = .5;
        public double NoiseFlow { get; init; } = .3;
        public double[] ColorStart { get; init; } = [1, 1, 1, 1];
        public double[] ColorEnd { get; init; } = [1, 1, 1, 1];
        public (double Time, double Value)[] Alpha { get; init; } = [(0, 1), (1, 0)];
        public bool Additive { get; init; } = true;
        public bool AlongVelocity { get; init; }
        public Look Texture { get; init; } = Look.Glow;
    }

    private static GraphSnapshot Reference(string name)
    {
        var root = new Builder();
        var loop = true;
        switch (name)
        {
            case "ReferenceFire":
                AddLayer(root, new Layer("Flames")
                {
                    Rate = 70, Shape = EmitShape.Circle, ShapeSize = [.25], Velocity = [0, 1.4, 0], VelocitySpread = [.15, .3, .15],
                    Life = (.6, 1.1), Size = [.55, .55], SizeRandom = .3, SizeOverLife = (1, .25), Gravity = [0, .8, 0], Drag = .6,
                    NoiseStrength = 2, NoiseFrequency = 1.5, NoiseFlow = .8,
                    ColorStart = [3, 1.1, .25, 1], ColorEnd = [1.2, .12, .02, 1], Alpha = [(0, 0), (.15, .9), (1, 0)]
                });
                AddLayer(root, new Layer("Embers")
                {
                    Rate = 12, Shape = EmitShape.Circle, ShapeSize = [.3], Velocity = [0, 2.2, 0], VelocitySpread = [.5, .6, .5],
                    Life = (1.2, 2), Size = [.03, .03], Gravity = [0, .3, 0], Drag = .3,
                    NoiseStrength = 4, NoiseFrequency = 1, NoiseFlow = .5,
                    ColorStart = [4, 1.6, .4, 1], ColorEnd = [2, .4, .05, 1], Alpha = [(0, 1), (.7, 1), (1, 0)]
                });
                AddLayer(root, new Layer("Smoke above the fire")
                {
                    Rate = 8, Shape = EmitShape.Circle, ShapeSize = [.2], ShapeCenter = [0, .9, 0], Velocity = [0, .9, 0],
                    VelocitySpread = [.2, .2, .2], Life = (2.5, 3.5), Size = [.7, .7], SizeRandom = .2, SizeOverLife = (1, 2.2),
                    Drag = .2, NoiseStrength = .8, NoiseFrequency = .7, NoiseFlow = .3, ColorStart = [.18, .16, .15, 1], ColorEnd = [.3, .3, .3, 1],
                    Alpha = [(0, 0), (.2, .45), (1, 0)], Additive = false, Texture = Look.Smoke
                });
                root.Comment("Reference · Fire (looping)\nFlames: circle emitter, upward speed, size shrinks and colour cools over life " +
                    "(additive). Embers: small fast sparks. Smoke: alpha-blended puffs that grow as they rise. Each layer is pushed by " +
                    "flowing Curl Noise in Update, so flames flicker and embers swirl.\n" +
                    "炎・火の粉・上の煙の 3 層。サイズとカラーの寿命変化は Update のノードで作っています。" +
                    "各層は Update の流れるカール ノイズで押されるので、炎は揺らぎ、火の粉は渦を巻きます。");
                break;
            case "ReferenceSmoke":
                AddLayer(root, new Layer("Smoke")
                {
                    Rate = 14, Shape = EmitShape.Sphere, ShapeSize = [.3], Velocity = [0, .8, 0], VelocitySpread = [.25, .2, .25],
                    Life = (3, 4.5), Size = [1, 1], SizeRandom = .25, SizeOverLife = (.6, 2.6), Gravity = [.15, .1, 0], Drag = .3,
                    NoiseStrength = 1, NoiseFrequency = .6, NoiseFlow = .25, ColorStart = [.35, .34, .33, 1], ColorEnd = [.55, .55, .55, 1], Alpha = [(0, 0), (.15, .55), (.6, .35), (1, 0)],
                    Additive = false, Texture = Look.Smoke
                });
                root.Comment("Reference · Smoke column (looping)\nAlpha-blended noisy puffs: slow rise, sideways wind, drag, curl noise that makes the column billow, grow over life.\n" +
                    "煙の柱。アルファブレンドのノイズのパフが、カール ノイズで揺らぎながらゆっくり上がり、大きくなります。");
                break;
            case "ReferenceSparks":
                AddLayer(root, new Layer("Sparks")
                {
                    Rate = 90, Shape = EmitShape.Point, Velocity = [0, 4, 0], VelocitySpread = [2.5, 1.5, 2.5],
                    Life = (.5, 1.2), Size = [.025, .22], Gravity = [0, -9.81, 0], Drag = .4,
                    ColorStart = [4, 2.4, .8, 1], ColorEnd = [2.5, .5, .08, 1], Alpha = [(0, 1), (.8, 1), (1, 0)], AlongVelocity = true
                });
                root.Comment("Reference · Sparks fountain (looping)\nStreaks drawn along their velocity (Render Graph preset Particle " +
                    "Facing), gravity and drag.\n火花の噴水。速度の向きに伸ばして描きます（Render Graph のプリセット）。");
                break;
            case "ReferenceExplosion":
                loop = false;
                AddLayer(root, new Layer("Flash")
                {
                    Burst = 1, Life = (.12, .12), Size = [4, 4], SizeOverLife = (.6, 1.2),
                    ColorStart = [6, 4, 2, 1], ColorEnd = [4, 1.5, .4, 1], Alpha = [(0, 1), (1, 0)]
                });
                AddLayer(root, new Layer("Fireball")
                {
                    Burst = 40, Shape = EmitShape.Sphere, ShapeSize = [.4], RadialSpeed = (1.5, 3.5), Life = (.5, .9),
                    Size = [1.2, 1.2], SizeRandom = .3, SizeOverLife = (.5, 1.6), Drag = 3, Gravity = [0, 1.5, 0],
                    ColorStart = [4, 1.8, .4, 1], ColorEnd = [1, .15, .02, 1], Alpha = [(0, 1), (.5, .8), (1, 0)], Texture = Look.Smoke
                });
                AddLayer(root, new Layer("Debris sparks")
                {
                    Burst = 120, Shape = EmitShape.Sphere, ShapeSize = [.2], RadialSpeed = (6, 14), Life = (.6, 1.4),
                    Size = [.03, .3], Gravity = [0, -9.81, 0], Drag = .8, ColorStart = [5, 2.8, 1, 1], ColorEnd = [2.5, .5, .1, 1],
                    Alpha = [(0, 1), (.8, 1), (1, 0)], AlongVelocity = true
                });
                AddLayer(root, new Layer("Smoke")
                {
                    Burst = 30, Shape = EmitShape.Sphere, ShapeSize = [.6], RadialSpeed = (.8, 2), Velocity = [0, .6, 0],
                    Life = (2.5, 4), Size = [1.6, 1.6], SizeRandom = .3, SizeOverLife = (.7, 2.4), Drag = 1.2,
                    ColorStart = [.12, .1, .09, 1], ColorEnd = [.35, .34, .33, 1], Alpha = [(0, 0), (.1, .7), (1, 0)],
                    Additive = false, Texture = Look.Smoke
                });
                AddRing(root, "Shock ring", [3, .4, .9], growth: 9, startScale: .5, duration: .5, height: .05);
                root.Comment("Reference · Explosion (one shot)\nFlash, fireball, debris sparks (along velocity), smoke and a ground " +
                    "shock ring (Direct Draw of a Procedural Ring scaled by Effect Age).\n" +
                    "閃光・火の玉・破片の火花・煙・地面の衝撃波の 5 層。1 回だけ再生します。");
                break;
            case "ReferenceHitImpact":
                loop = false;
                AddLayer(root, new Layer("Contact flash")
                {
                    Burst = 1, Life = (.1, .1), Size = [1.2, 1.2], SizeOverLife = (.5, 1.3),
                    ColorStart = [5, 4.5, 3.5, 1], ColorEnd = [3, 2, 1, 1], Alpha = [(0, 1), (1, 0)]
                });
                AddLayer(root, new Layer("Impact sparks")
                {
                    Burst = 40, Shape = EmitShape.Sphere, ShapeSize = [.05], RadialSpeed = (3, 8), Life = (.15, .35),
                    Size = [.02, .25], Drag = 4, ColorStart = [5, 4, 2.5, 1], ColorEnd = [3, 1.4, .4, 1],
                    Alpha = [(0, 1), (1, 0)], AlongVelocity = true
                });
                AddRing(root, "Impact ring", [2.5, 2.2, 1.6], growth: 3, startScale: .2, duration: .25, height: .02);
                root.Comment("Reference · Hit impact (one shot, 0.3 s)\nA bright contact flash, short streak sparks with strong drag and " +
                    "a fast ring.\nヒット：接触点の閃光、強い減速の短い火花、速いリング。");
                break;
            case "ReferenceMuzzleFlash":
                loop = false;
                AddLayer(root, new Layer("Flash core")
                {
                    Burst = 1, Life = (.06, .06), Size = [.5, .5], SizeOverLife = (.8, 1.2),
                    ColorStart = [6, 4.5, 2, 1], ColorEnd = [4, 2, .6, 1], Alpha = [(0, 1), (1, 0)]
                });
                AddLayer(root, new Layer("Flash cone")
                {
                    Burst = 12, Shape = EmitShape.Point, Velocity = [0, 0, 9], VelocitySpread = [1.2, 1.2, 3], Life = (.05, .09),
                    Size = [.12, .5], SizeOverLife = (1, .4), Drag = 10, ColorStart = [6, 3.5, 1.2, 1], ColorEnd = [3, 1, .2, 1],
                    Alpha = [(0, 1), (1, 0)], AlongVelocity = true
                });
                AddLayer(root, new Layer("Muzzle smoke")
                {
                    Burst = 6, Shape = EmitShape.Point, Velocity = [0, .3, 2.5], VelocitySpread = [.3, .3, .8], Life = (.8, 1.4),
                    Size = [.25, .25], SizeOverLife = (.6, 2.5), Drag = 3, ColorStart = [.6, .58, .55, 1], ColorEnd = [.7, .7, .7, 1],
                    Alpha = [(0, 0), (.1, .35), (1, 0)], Additive = false, Texture = Look.Smoke
                });
                root.Comment("Reference · Muzzle flash (one shot)\nFires along the emitter's +Z (forward): wire the barrel's matrix " +
                    "to Emitter Matrix. A core flash, velocity-stretched cone streaks and a little smoke.\n" +
                    "マズルフラッシュ。エミッターの +Z（前）へ出ます。銃口の行列を Emitter Matrix につなぎます。");
                break;
            case "ReferenceMagicCircle":
                AddCircle(root, "Outer circle", shape: 20, radius: 1.6, color: [.6, 1.4, 3], degreesPerSecond: 25);
                AddCircle(root, "Inner circle", shape: 4, radius: 1.0, color: [1.2, 2, 3.5], degreesPerSecond: -45);
                AddLayer(root, new Layer("Rising motes")
                {
                    Rate = 40, Shape = EmitShape.Circle, ShapeSize = [1.5], Velocity = [0, .9, 0], VelocitySpread = [.05, .3, .05],
                    Life = (1.2, 2), Size = [.06, .06], SizeRandom = .4, SizeOverLife = (1, .3),
                    ColorStart = [1.5, 2.4, 4, 1], ColorEnd = [.6, 1, 3, 1], Alpha = [(0, 0), (.2, 1), (1, 0)]
                });
                root.Comment("Reference · Magic circle (looping)\nTwo ground-aligned procedural rings (Direct Draw) turning in " +
                    "opposite directions by Effect Age, and motes rising from the rim.\n" +
                    "魔法陣。地面に沿った 2 つのリングが逆向きに回り、縁から光の粒が上がります。");
                break;
            case "ReferenceRainSnow":
                AddLayer(root, new Layer("Rain")
                {
                    Capacity = 4096, Rate = 1200, Shape = EmitShape.Box, ShapeSize = [8, .1, 8], ShapeCenter = [0, 8, 0],
                    Velocity = [.4, -11, 0], VelocitySpread = [.1, 1, .1], Life = (.9, .9), Size = [.012, .4],
                    ColorStart = [.7, .8, 1, .5], ColorEnd = [.7, .8, 1, .5], Alpha = [(0, .6), (1, .6)], AlongVelocity = true
                });
                AddLayer(root, new Layer("Snow")
                {
                    Capacity = 4096, Rate = 160, Shape = EmitShape.Box, ShapeSize = [8, .1, 8], ShapeCenter = [0, 6, 0],
                    Velocity = [.3, -.8, 0], VelocitySpread = [.3, .2, .3], Life = (7, 8), Size = [.05, .05], SizeRandom = .4,
                    ColorStart = [1, 1, 1, 1], ColorEnd = [1, 1, 1, 1], Alpha = [(0, 0), (.05, .9), (.9, .9), (1, 0)]
                });
                root.Comment("Reference · Rain and snow (looping)\nA 16 × 16 m area above the effect: velocity-stretched rain " +
                    "and slow snow. For weather that follows the camera see the Camera Rain / Snow samples.\n" +
                    "雨と雪。エフェクトの上 16 × 16 m に降らせます。カメラに追従させる例は Camera Rain / Snow のサンプルにあります。");
                break;
            case "ReferencePortal":
                AddCircle(root, "Portal rim", shape: 20, radius: 1.4, color: [2.2, .6, 3.5], degreesPerSecond: 60, upright: true);
                AddCircle(root, "Portal swirl", shape: 19, radius: 1.2, color: [.8, .3, 2.5], degreesPerSecond: -120, upright: true);
                AddLayer(root, new Layer("Drawn-in motes")
                {
                    Rate = 60, Shape = EmitShape.Circle, ShapeSize = [1.8], ShapeCenter = [0, 1.6, 0], RadialSpeed = (-1.6, -1.1),
                    Life = (.9, 1.2), Size = [.05, .05], SizeOverLife = (1, .2), ColorStart = [1.4, .8, 4, 1], ColorEnd = [3, 1.2, 4, 1],
                    Alpha = [(0, 0), (.3, 1), (1, 0)]
                });
                root.Comment("Reference · Portal (looping)\nAn upright rim and swirl (Direct Draw of procedural Flame Ring and " +
                    "Swirl) turning against each other, with motes drawn into the centre.\n" +
                    "ポータル。立てたリングと渦が逆向きに回り、光の粒が中心へ吸い込まれます。");
                break;
            case "ReferenceTrail":
                AddReferenceTrail(root);
                root.Comment("Reference · Trail (looping)\nA glowing head circles and bobs (position from Effect Age). Ribbon " +
                    "Point History keeps its path with Max Length 3 m and Point spacing 0.05 m; a Direct Ribbon Renderer draws it " +
                    "with UV mode Tile (World), and its Render Graph thins and dims the trail toward the tail (1 − Normalized " +
                    "Age). The head glow and the sparks are CPU Particles emitted at the head.\n" +
                    "光の頭が回りながら上下し（位置は Effect Age から）、Ribbon Point History が最大の長さ 3 m で通り道を覚え、" +
                    "Direct Ribbon Renderer がタイル（ワールド）で描きます。Render Graph で末尾へ向かって細く暗くします。頭の光と火花は頭から出る CPU パーティクルです。");
                break;
            default:
                throw new ArgumentException("Unknown reference effect.", nameof(name));
        }
        return root.Graph with { AutoDestroyWhenIdle = !loop };
    }

    // A CPU Particle from a layer: Emission (rate + burst), Spawn (shape, speed, life, size, colour), Update (gravity,
    // drag, size and colour over life) and a CPU Sprite Renderer with a procedural texture.
    private static Guid AddLayer(Builder root, Layer layer)
    {
        var spawn = new Builder();
        var entry = spawn.Add("CpuParticleStageEvent", "Spawn");
        var output = spawn.Add("CpuParticleAttributesOutput", "Spawn output");
        spawn.Wire(entry, output, "signal", "then");
        var emitter = spawn.Add("CpuParticleEmitterInput", "Emitter input");
        // #172: an unconnected Seed is the particle's. The Sample Indices are typed only so the samples, whose node
        // ids are new each time, compile the same every time; left at 0 each node would take its own.
        Guid Random(string label, double index, double min, double max) =>
            spawn.Add("RandomFloat", label, ("sampleIndex", "float", index), ("min", "float", min), ("max", "float", max));
        // Shape → position, moved with the emitter.
        var (kind, sizeId) = layer.Shape switch
        {
            EmitShape.Box => ("CpuParticleEmitterBox", "extent"),
            EmitShape.Circle => ("CpuParticleEmitterCircle", "radius"),
            _ => ("CpuParticleEmitterSphere", "radius")
        };
        var shape = spawn.Add(kind, layer.Shape + " shape", ("center", "vector3", layer.ShapeCenter),
            (sizeId, sizeId == "extent" ? "vector3" : "float", sizeId == "extent" ? layer.ShapeSize
                : layer.Shape == EmitShape.Point ? .02 : layer.ShapeSize[0]));
        var position = spawn.Add("TransformPoint", "Move with the emitter");
        spawn.Wire(emitter, position, "matrix", "matrix");
        spawn.Wire(shape, position, "point", "value");
        spawn.Wire(position, output, "position", "value");
        // Start velocity: base + random spread + radial speed from the shape centre, turned with the emitter.
        var spread = spawn.Add("RandomVector3", "Velocity spread", ("sampleIndex", "float", 3d),
            ("min", "vector3", layer.VelocitySpread.Select(value => -value).ToArray()), ("max", "vector3", layer.VelocitySpread));
        var velocity = spawn.Add("AddVector3", "Start velocity", ("b", "vector3", layer.Velocity));
        spawn.Wire(spread, velocity, "a", "value");
        var total = velocity;
        if (layer.RadialSpeed != (0, 0))
        {
            var offset = spawn.Add("SubtractVector3", "From the shape centre", ("b", "vector3", layer.ShapeCenter));
            spawn.Wire(shape, offset, "a", "value");
            var direction = spawn.Add("NormalizeVector3", "Outward direction");
            spawn.Wire(offset, direction, "a");
            var speed = Random("Radial speed", 4, layer.RadialSpeed.Min, layer.RadialSpeed.Max);
            var speed3 = spawn.Add("ScalarToVector3", "Radial speed ×3");
            spawn.Wire(speed, speed3, "a", "value");
            var radial = spawn.Add("MultiplyVector3", "Radial velocity");
            spawn.Wire(direction, radial, "a", "value");
            spawn.Wire(speed3, radial, "b");
            total = spawn.Add("AddVector3", "Start + radial velocity");
            spawn.Wire(velocity, total, "a");
            spawn.Wire(radial, total, "b");
        }
        var turned = spawn.Add("TransformDirection", "Turn with the emitter");
        spawn.Wire(emitter, turned, "matrix", "matrix");
        spawn.Wire(total, turned, "direction");
        spawn.Wire(turned, output, "velocity", "value");
        spawn.Wire(Random("Lifetime", 7, layer.Life.Min, layer.Life.Max), output, "life", "value");
        var sizeScale = Random("Size variation", 9, 1 - layer.SizeRandom, 1 + layer.SizeRandom);
        var size2 = spawn.Add("ScalarToVector2", "Size scale ×2");
        spawn.Wire(sizeScale, size2, "a", "value");
        var size = spawn.Add("MultiplyVector2", "Start size", ("a", "vector2", layer.Size));
        spawn.Wire(size2, size, "b");
        spawn.Wire(size, output, "size");
        spawn.Wire(spawn.Add("Color", "Start colour", ("value", "color", layer.ColorStart)), output, "color");

        var update = new Builder();
        var tick = update.Add("CpuParticleStageEvent", "Update");
        var input = update.Add("CpuParticleAttributesInput", "Particle attributes");
        // Gravity + drag: acceleration = gravity - drag × velocity.
        var drag = update.Add("MultiplyVector3", "Drag", ("b", "vector3", new[] { -layer.Drag, -layer.Drag, -layer.Drag }));
        update.Wire(input, drag, "a", "velocity");
        var acceleration = update.Add("AddVector3", "Gravity + drag", ("b", "vector3", layer.Gravity));
        update.Wire(drag, acceleration, "a");
        if (layer.NoiseStrength != 0)
        {
            // Curl noise (#166): the position scaled by the frequency, flowing along the diagonal over time.
            var scaled = update.Add("MultiplyVector3", "Position × noise frequency",
                ("b", "vector3", new[] { layer.NoiseFrequency, layer.NoiseFrequency, layer.NoiseFrequency }));
            update.Wire(input, scaled, "a", "position");
            var time = update.Add("Time", "Time");
            var drift = update.Add("Multiply", "Time × noise flow", ("b", "float", layer.NoiseFlow));
            update.Wire(time, drift, "a");
            var drift3 = update.Add("ScalarToVector3", "Noise flow ×3");
            update.Wire(drift, drift3, "a");
            var domain = update.Add("AddVector3", "Noise position");
            update.Wire(scaled, domain, "a");
            update.Wire(drift3, domain, "b");
            var curl = update.Add("CurlNoise", "Curl noise", ("octaves", "float", 3d), ("gain", "float", .5));
            update.Wire(domain, curl, "position");
            var push = update.Add("MultiplyVector3", "Noise strength",
                ("b", "vector3", new[] { layer.NoiseStrength, layer.NoiseStrength, layer.NoiseStrength }));
            update.Wire(curl, push, "a", "value");
            var withNoise = update.Add("AddVector3", "Gravity + drag + noise");
            update.Wire(acceleration, withNoise, "a");
            update.Wire(push, withNoise, "b");
            acceleration = withNoise;
        }
        var motion = update.Add("CpuParticleIntegrateMotion", "Integrate motion");
        update.Wire(input, motion, "position", "position");
        update.Wire(input, motion, "velocity", "velocity");
        update.Wire(input, motion, "delta", "stepDelta");
        update.Wire(acceleration, motion, "acceleration");
        var age = update.Add("Divide", "Age / life");
        update.Wire(input, age, "a", "age");
        update.Wire(input, age, "b", "life");
        var normalized = update.Add("Saturate", "Normalized age");
        update.Wire(age, normalized, "a");
        // Size over life: the size grows from Start to End times the size it had at the previous step's age.
        var sizeNow = update.Add("Lerp", "Size over life", ("a", "float", layer.SizeOverLife.Start), ("b", "float", layer.SizeOverLife.End));
        update.Wire(normalized, sizeNow, "c", "value");
        var baseSize = update.Add("RandomFloat", "Size variation", ("sampleIndex", "float", 9d),
            ("min", "float", 1 - layer.SizeRandom), ("max", "float", 1 + layer.SizeRandom));
        var factor = update.Add("Multiply", "Size factor");
        update.Wire(sizeNow, factor, "a", "value");
        update.Wire(baseSize, factor, "b", "value");
        var factor2 = update.Add("ScalarToVector2", "Size factor ×2");
        update.Wire(factor, factor2, "a");
        var newSize = update.Add("MultiplyVector2", "Size", ("a", "vector2", layer.Size));
        update.Wire(factor2, newSize, "b");
        // Colour over life: Start → End, alpha from a curve.
        var colour = update.Add("LerpVector4", "Colour over life", ("a", "vector4", layer.ColorStart), ("b", "vector4", layer.ColorEnd));
        update.Wire(normalized, colour, "c", "value");
        var lanes = update.Add("BreakVector4", "Colour lanes");
        update.Wire(colour, lanes, "a", "value");
        var curve = update.AddCurve("Alpha over life", new FCurveSnapshot(layer.Alpha.Select(key =>
            new FCurveKey(Guid.NewGuid(), key.Time, key.Value, 0, 0, CurveInterpolation.Linear)).ToArray()));
        update.Wire(normalized, curve, "time", "value");
        var alpha = update.Add("Multiply", "Alpha × curve");
        update.Wire(lanes, alpha, "a", "w");
        update.Wire(curve, alpha, "b");
        var rgba = update.Add("ComposeVector4", "Colour with alpha");
        update.Wire(lanes, rgba, "r", "x");
        update.Wire(lanes, rgba, "g", "y");
        update.Wire(lanes, rgba, "b", "z");
        update.Wire(alpha, rgba, "a");
        var asColor = update.Add("Vector4ToColor", "Particle colour");
        update.Wire(rgba, asColor, "a", "value");
        var updated = update.Add("CpuParticleAttributesOutput", "Update output");
        update.Wire(tick, updated, "signal", "then");
        update.Wire(motion, updated, "position", "position");
        update.Wire(motion, updated, "velocity", "velocity");
        update.Wire(newSize, updated, "size");
        update.Wire(asColor, updated, "color");

        var particle = new Builder();
        var emission = ParticleEmission.Create(Guid.NewGuid(), layer.Rate, layer.Burst);
        particle.AddChild("ParticleEmission", "Emission", emission.ChildGraph!);
        particle.AddChild("CpuParticleSpawn", "Spawn", spawn.Graph);
        particle.AddChild("CpuParticleUpdate", "Update", update.Graph);
        var material = particle.Add("CpuParticleInputMaterial", "Material");
        var sprite = GraphNodeDefinition.All.Single(item => item.TypeName == "CpuParticleSpriteDraw");
        var render = layer.AlongVelocity
            ? RenderGraphPresets.Apply(sprite.Kind, null, RenderGraphPresets.ParticleFacing)
            : RenderGraphSchema.CreateDefault(sprite.Kind);
        var draw = particle.AddChild("CpuParticleSpriteDraw", "CPU Sprite Renderer", render,
            ("blendMode", "string", layer.Additive ? "Additive" : "Alpha"));
        particle.Wire(material, draw, "material", "value");
        var node = root.AddChild("CpuParticle", layer.Name, particle.Graph, ("capacity", "int", layer.Capacity));
        var texture = root.Add("ProceduralTexture", layer.Name + " texture", layer.Texture == Look.Smoke
            ? [("proceduralState", "proceduralState", ProceduralResourceSchema.Encode(SmokeTexture))]
            : []);
        var procedural = root.Add("ProceduralMaterial", layer.Name + " material");
        root.Wire(texture, procedural, "texture0", "value");
        root.Wire(procedural, node, CpuParticleSchema.PortId(material), "value");
        return node;
    }

    // The trail reference: a head on a circle (radius 1.5 m, 2.2 rad/s) bobbing 0.4 m, its path in a Ribbon Point History
    // drawn by a Direct Ribbon Renderer, with a head glow and sparks emitted where the head is.
    private static void AddReferenceTrail(Builder root)
    {
        var age = root.Add("EffectAge", "Trail age");
        var angle = root.Add("Multiply", "Angle", ("b", "float", 2.2));
        root.Wire(age, angle, "a", "value");
        var cos = root.Add("Cos", "cos");
        root.Wire(angle, cos, "a");
        var sin = root.Add("Sin", "sin");
        root.Wire(angle, sin, "a");
        var bobAngle = root.Add("Multiply", "Bob angle", ("b", "float", 3d));
        root.Wire(angle, bobAngle, "a");
        var bob = root.Add("Sin", "Bob");
        root.Wire(bobAngle, bob, "a");
        Guid Lane(Guid scalar, string label, double[] axis)
        {
            var spread = root.Add("ScalarToVector3", label + " ×3");
            root.Wire(scalar, spread, "a", "value");
            var scaled = root.Add("MultiplyVector3", label, ("b", "vector3", axis));
            root.Wire(spread, scaled, "a");
            return scaled;
        }
        var xz = root.Add("AddVector3", "Circle");
        root.Wire(Lane(cos, "Circle x", [1.5, 0, 0]), xz, "a");
        root.Wire(Lane(sin, "Circle z", [0, 0, 1.5]), xz, "b");
        var head = root.Add("AddVector3", "Head position", ("b", "vector3", new[] { 0, 1.2, 0d }));
        var withBob = root.Add("AddVector3", "Circle + bob");
        root.Wire(xz, withBob, "a");
        root.Wire(Lane(bob, "Bob y", [0, .4, 0]), withBob, "b");
        root.Wire(withBob, head, "a");

        var history = root.Add("RibbonPointHistory", "Head path", ("capacity", "int", 128), ("maxAge", "float", 2d),
            ("maxLength", "float", 3d), ("minDistance", "float", .05), ("width", "float", .3),
            ("color", "vector4", new[] { 2.5, 1.4, .5, 1 }));
        root.Wire(head, history, "position");
        var draw = root.DirectRibbon("Trail ribbon", ("assetPath", "string", RibbonRendererSchema.WhiteTexture),
            ("uvMode", "enum:864fea49-8719-4c36-a7d1-1f3000000e01", 4), ("repeatLength", "float", .5));
        var drawNode = root.Node(draw);
        var card = drawNode.ChildGraph!.Nodes.Single();
        root.Replace(draw, drawNode with
        {
            ChildGraph = drawNode.ChildGraph with { Nodes = [card with { ChildGraph = TaperAlongRibbon(card.ChildGraph!) }] }
        });
        root.Wire(history, draw, RibbonRendererSchema.PointsPin(card.Id));

        var place = root.Add("Transform", "At the head");
        root.Wire(head, place, "position");
        root.Wire(place, AddLayer(root, new Layer("Head glow")
        {
            Rate = 40, Life = (.15, .15), Size = [.45, .45], SizeOverLife = (1, .6),
            ColorStart = [3, 2, .9, 1], ColorEnd = [2, 1, .3, 1], Alpha = [(0, .8), (1, 0)]
        }), "emitterMatrix", "value");
        root.Wire(place, AddLayer(root, new Layer("Trail sparks")
        {
            Rate = 50, Velocity = [0, .5, 0], VelocitySpread = [1, 1, 1], Life = (.3, .6), Size = [.02, .12],
            Gravity = [0, -4, 0], Drag = .5, ColorStart = [4, 2.4, .8, 1], ColorEnd = [2, .5, .1, 1],
            Alpha = [(0, 1), (.7, 1), (1, 0)], AlongVelocity = true
        }), "emitterMatrix", "value");
    }

    // A soft round mask times fractal noise: an alpha puff for smoke and fireballs.
    private static readonly ProceduralRecipe SmokeTexture = ProceduralResourceSchema.Default("ProceduralTexture") with
    {
        Operations =
        [
            Pixel(5, 0, 0, [.5f, .5f, 2]), Pixel(25, 1, 0, []), Pixel(24, 2, 0, []),
            Pixel(13, 0, 0, [6, 5, .5f, .5f, 4, .5f]), Pixel(18, 3, 4, []), Pixel(24, 5, 0, [])
        ],
        OutputRegister = 6
    };

    private static ProceduralPixelOperation Pixel(uint kind, uint a, uint b, float[] values)
    {
        var packed = new float[12]; values.CopyTo(packed, 0);
        return new() { Kind = kind, InputA = a, InputB = b, Values = packed };
    }

    private static Guid ProceduralNode(Builder root, string kind, string name, ProceduralRecipe recipe) =>
        root.Add(kind, name, ("proceduralState", "proceduralState", ProceduralResourceSchema.Encode(recipe)));

    // A procedural model drawn by a Direct Draw, placed by a Transform: rotation / scale driven by Effect Age.
    private static void AddDirectModel(Builder root, string name, ProceduralRecipe model, double[] color, Guid placement,
        double fadeSeconds = 1e6)
    {
        var modelNode = ProceduralNode(root, "ProceduralModel", name + " model", model);
        var texture = root.Add("ProceduralTexture", name + " texture");
        var material = ProceduralNode(root, "ProceduralMaterial", name + " material",
            ProceduralResourceSchema.Default("ProceduralMaterial") with { Blend = "additive", Emission = 1.5f });
        root.Wire(texture, material, "texture0", "value");
        var child = DirectDrawSchema.CreateModelChild(out var modelPin, out var materialPin);
        var draw = root.AddChild(DirectDrawSchema.KindName, name, child);
        root.Replace(draw, DirectDrawAuthoring.WithFade(root.Node(draw), fadeSeconds, color));
        root.Wire(modelNode, draw, modelPin, "value");
        root.Wire(material, draw, materialPin, "value");
        root.Wire(placement, draw, "drawMatrix", "value");
    }

    // A ground ring that grows from startScale by growth m/s and fades over duration.
    private static void AddRing(Builder root, string name, double[] color, double growth, double startScale, double duration, double height)
    {
        var age = root.Add("EffectAge", name + " age");
        var scale = root.Add("Mad", name + " scale", ("b", "float", growth), ("c", "float", startScale));
        root.Wire(age, scale, "a", "value");
        var scale3 = root.Add("MultiplyVector3", name + " scale (flat)", ("b", "vector3", new[] { 1, 1, 1d }));
        var scalar = root.Add("ScalarToVector3", name + " uniform scale");
        root.Wire(scale, scalar, "a", "value");
        root.Wire(scalar, scale3, "a");
        var placement = root.Add("Transform", name + " placement", ("position", "vector3", new[] { 0, height, 0 }));
        root.Wire(scale3, placement, "scale");
        AddDirectModel(root, name, new ProceduralRecipe
        {
            Shape = 4, SegmentsU = 64, SegmentsV = 1, Size = [1, 1, 1], InnerRadius = .85f, PivotMode = 3
        }, color, placement, duration);
    }

    // A ring-like model turning about its axis by degreesPerSecond; upright stands it on the XY plane.
    private static void AddCircle(Builder root, string name, int shape, double radius, double[] color, double degreesPerSecond,
        bool upright = false)
    {
        var age = root.Add("EffectAge", name + " age");
        var degrees = root.Add("Multiply", name + " degrees", ("b", "float", degreesPerSecond));
        root.Wire(age, degrees, "a", "value");
        var spin = root.Add("ScalarToVector3", name + " angle ×3");
        root.Wire(degrees, spin, "a");
        var axis = root.Add("MultiplyVector3", name + " spin axis", ("b", "vector3", new[] { 0, 1, 0d }));
        root.Wire(spin, axis, "a");
        var turn = root.Add("Transform", name + " turn");
        root.Wire(axis, turn, "rotation");
        var stand = root.Add("Transform", name + " placement", ("position", "vector3", upright ? new[] { 0, 1.6, 0 } : new[] { 0, .02, 0 }),
            ("rotation", "vector3", upright ? new[] { 90d, 0, 0 } : new[] { 0d, 0, 0 }), ("scale", "vector3", new[] { radius, radius, radius }));
        root.Wire(stand, turn, "parent", "value");
        AddDirectModel(root, name, new ProceduralRecipe
        {
            Shape = shape, SegmentsU = 96, SegmentsV = 2, Size = [2, 1, 2], InnerRadius = .82f, PivotMode = 3, Turns = 3
        }, color, turn);
    }
}
