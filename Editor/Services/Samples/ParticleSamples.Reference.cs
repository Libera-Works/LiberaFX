using System.Text.Json;
using LiberaFx.Models.Graph;
using LiberaFx.Converter.Cpu;

namespace LiberaFx.Services.Samples;

// #163 reference effects: the everyday effects of other engines built with the Effect Graph only (CPU particles,
// Direct Draw, procedural textures / models / materials, curves and Render Graph presets; no Field, Topology or
// Attribute graphs). Each layer is an ordinary CPU Particle whose Spawn and Update are the usual module stack, built
// from the standard modules (#170): Initialize Particle, Add Velocity from Point, Drag, Noise Force, Size over Life and
// Color over Life around a shape and Integrate Motion. They are starting points to tune.
// The trail reference draws a Ribbon Point History with a Direct Ribbon Renderer (Max Length, Tile (World)).
public static partial class ParticleSamples
{
    // A computed property: Names (another part of this class) reads it while its own static fields initialise.
    public static IReadOnlyList<string> ReferenceNames =>
        ["ReferenceFire", "ReferenceSmoke", "ReferenceSparks", "ReferenceExplosion", "ReferenceHitImpact",
         "ReferenceMuzzleFlash", "ReferenceMagicCircle", "ReferenceRainSnow", "ReferencePortal", "ReferenceTrail",
         "ReferenceLandingDust", "ReferenceSplash", "ReferenceAura", "ReferenceBeam", "ReferenceToonFlame", "ReferenceMagicFire"];

    // Circle stands upright (XY), as the node makes it; GroundCircle is the same circle laid on the ground (XZ).
    private enum EmitShape { Point, Sphere, Box, Circle, GroundCircle }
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
        // Collide Plane on the ground (y = 0 in the effect's space) after Integrate Motion; null = no collision.
        public double? GroundBounce { get; init; }
        public double GroundFriction { get; init; } = .4;
        public Look Texture { get; init; } = Look.Glow;
        public bool SameAtEveryExposure { get; init; }               // the glow's material ends in Exposure Compensation 1 (#284)
        public ProceduralRecipe? Material { get; init; }             // in place of the Look's texture and material
        public (double[] Than, bool Nearer)? Side { get; init; }     // shows only what is nearer to the camera than this place, or only the rest
        public Guid? SharedMaterial { get; init; }                   // a material node that several layers use, in place of the others
    }

    private static Layer FireFlames => new("Flames")
    {
        Rate = 70, Shape = EmitShape.GroundCircle, ShapeSize = [.25], ShapeCenter = [0, .2, 0], Velocity = [0, 1.4, 0], VelocitySpread = [.15, .3, .15],
        Life = (.6, 1.1), Size = [.55, .55], SizeRandom = .3, SizeOverLife = (1, .25), Gravity = [0, .8, 0], Drag = .6,
        NoiseStrength = 2, NoiseFrequency = 1.5, NoiseFlow = .8,
        ColorStart = [3, 1.1, .25, 1], ColorEnd = [1.2, .12, .02, 1], Alpha = [(0, 0), (.15, .9), (1, 0)]
    };

    private static Layer FireEmbers => new("Embers")
    {
        Rate = 12, Shape = EmitShape.GroundCircle, ShapeSize = [.3], ShapeCenter = [0, .05, 0], Velocity = [0, 2.2, 0], VelocitySpread = [.5, .6, .5],
        Life = (1.2, 2), Size = [.03, .03], Gravity = [0, .3, 0], Drag = .3,
        NoiseStrength = 4, NoiseFrequency = 1, NoiseFlow = .5,
        ColorStart = [4, 1.6, .4, 1], ColorEnd = [2, .4, .05, 1], Alpha = [(0, 1), (.7, 1), (1, 0)]
    };

    private static GraphSnapshot Reference(string name)
    {
        var root = new Builder();
        var loop = true;
        switch (name)
        {
            case "ReferenceFire":
                AddLayer(root, FireFlames);
                AddLayer(root, FireEmbers);
                AddLayer(root, new Layer("Smoke above the fire")
                {
                    Rate = 8, Shape = EmitShape.GroundCircle, ShapeSize = [.2], ShapeCenter = [0, .9, 0], Velocity = [0, .9, 0],
                    VelocitySpread = [.2, .2, .2], Life = (2.5, 3.5), Size = [.7, .7], SizeRandom = .2, SizeOverLife = (1, 2.2),
                    Drag = .2, NoiseStrength = .8, NoiseFrequency = .7, NoiseFlow = .3, ColorStart = [.18, .16, .15, 1], ColorEnd = [.3, .3, .3, 1],
                    Alpha = [(0, 0), (.2, .45), (1, 0)], Additive = false, Texture = Look.Smoke
                });
                root.Comment("Reference · Fire (looping)\nFlames: circle emitter, upward speed, size shrinks and colour cools over life " +
                    "(additive). Embers: small fast sparks. Smoke: alpha-blended puffs that grow as they rise. Each layer is pushed by " +
                    "the Noise Force module (flowing curl noise) in Update, so flames flicker and embers swirl; Size over Life and Color over Life shape each layer.\n" +
                    "炎・火の粉・上の煙の 3 層。サイズと色の寿命変化は Update の標準モジュール（Size over Life、Color over Life）です。" +
                    "各層は Update の Noise Force（流れるカール ノイズ）で押されるので、炎は揺らぎ、火の粉は渦を巻きます。");
                break;
            case "ReferenceMagicFire":
                AddLayer(root, FireFlames with { Name = "Campfire flames", ShapeCenter = [-.9, .2, 0] });
                AddLayer(root, FireEmbers with { Name = "Campfire embers", ShapeCenter = [-.9, .05, 0] });
                AddLayer(root, FireFlames with
                {
                    Name = "Magic flames", ShapeCenter = [.9, .2, 0], ColorStart = [.2, .45, 1, 1], ColorEnd = [.25, .06, .6, 1], SameAtEveryExposure = true
                });
                AddLayer(root, FireEmbers with
                {
                    Name = "Magic embers", ShapeCenter = [.9, .05, 0], ColorStart = [.4, .7, 1, 1], ColorEnd = [.4, .15, .9, 1], SameAtEveryExposure = true
                });
                root.Comment("Reference · Magic fire (looping)\nTwo fires of the same layers. The campfire on the left is light of the scene: it follows the " +
                    "camera's exposure, so it is bright in a dark place and pale in the sun. The magic fire on the right looks the same everywhere: its " +
                    "Procedural Materials end in Exposure Compensation 1 (#284). Unreal: the view's exposure. Unity: Post Exposure (URP). Godot: the " +
                    "camera's exposure does not reach these materials, so both fires behave alike.\n" +
                    "同じ構成の 2 つの炎です。左の焚き火はシーンの光なので、カメラの露出に従い、暗い場所では明るく、日なたでは薄く見えます。" +
                    "右の魔法の炎は、どこでも同じに見えます。Procedural Material の最後に「露出の打ち消し」1 が入っています。" +
                    "Unreal はビューの露出、Unity は Post Exposure（URP）を打ち消します。Godot では、カメラの露出がこのマテリアルにかからないので、2 つの炎に違いは出ません。");
                break;
            case "ReferenceToonFlame":
                AddLayer(root, new Layer("Toon flames")
                {
                    Rate = 26, Shape = EmitShape.GroundCircle, ShapeSize = [.22], ShapeCenter = [0, .35, 0], Velocity = [0, 1.3, 0], VelocitySpread = [.12, .25, .12],
                    Life = (.7, 1.1), Size = [1.1, 1.1], SizeRandom = .25, SizeOverLife = (1, .6), Gravity = [0, .9, 0], Drag = .5,
                    NoiseStrength = 1.2, NoiseFrequency = 1.2, NoiseFlow = .7, ColorStart = [1, 1, 1, 1], ColorEnd = [1, .3, .25, 1],
                    Alpha = [(0, 1), (1, 1)], Material = ToonFlameMaterial
                });
                root.Comment("Reference · Toon flame (looping)\nFlat colours with a hard edge: the Procedural Material is Masked (#343). Its opacity " +
                    "is a round body times rising noise minus the particle's age, and a pixel is drawn where that is the Cutoff (0.5) or more, so each flame " +
                    "is eaten away as it ages. Masked sprites write depth: nothing is sorted or blended.\n" +
                    "トゥーンの炎。Procedural Material のブレンドは「マスク」です。不透明度は、丸い形×上へ流れるノイズ−粒の年齢で、" +
                    "カットオフ（0.5）以上のピクセルだけを描くので、くっきりした輪郭のまま、粒は年を取ると欠けて消えます。深度を書くので、並べ替えも合成もありません。");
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
                root.Comment("Reference · Sparks fountain (looping)\nStreaks drawn along their velocity and longer when fast (Render " +
                    "Graph preset Stretch by Speed), gravity and drag.\n火花の噴水。速度の向きに、速いほど長く伸ばして描きます（Render Graph のプリセット「速さで伸ばす」）。");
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
                AddDecal(root, "Scorch mark", size: [4.5, 2, 4.5], color: [.04, .03, .025], fadeSeconds: 6);
                root.Comment("Reference · Explosion (one shot)\nFlash, fireball, debris sparks (along velocity), smoke, a ground " +
                    "shock ring (Direct Draw of a Procedural Ring scaled by Effect Age) and a scorch mark (Direct Decal Renderer) " +
                    "fading over 6 s.\n" +
                    "閃光・火の玉・破片の火花・煙・地面の衝撃波・焦げ跡（デカール、6 秒で消える）の 6 層。1 回だけ再生します。");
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
                AddDecal(root, "Ground glow", size: [3.6, 1, 3.6], color: [.5, 1.1, 2.4], fadeSeconds: 1e6);
                AddLayer(root, new Layer("Rising motes")
                {
                    Rate = 40, Shape = EmitShape.GroundCircle, ShapeSize = [1.5], ShapeCenter = [0, .05, 0], Velocity = [0, .9, 0], VelocitySpread = [.05, .3, .05],
                    Life = (1.2, 2), Size = [.06, .06], SizeRandom = .4, SizeOverLife = (1, .3),
                    ColorStart = [1.5, 2.4, 4, 1], ColorEnd = [.6, 1, 3, 1], Alpha = [(0, 0), (.2, 1), (1, 0)]
                });
                root.Comment("Reference · Magic circle (looping)\nTwo ground-aligned procedural rings (Direct Draw) turning in " +
                    "opposite directions by Effect Age, a glow projected on the ground (Direct Decal Renderer) and motes rising from the rim.\n" +
                    "魔法陣。地面に沿った 2 つのリングが逆向きに回り、地面に光を投影し（デカール）、縁から光の粒が上がります。");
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
            case "ReferenceLandingDust":
                loop = false;
                AddLayer(root, new Layer("Dust ring")
                {
                    Burst = 40, Shape = EmitShape.GroundCircle, ShapeSize = [.3], ShapeCenter = [0, .15, 0], RadialSpeed = (2, 3.5),
                    Velocity = [0, .7, 0], VelocitySpread = [.1, .2, .1], Life = (.8, 1.4), Size = [.45, .45], SizeRandom = .3,
                    SizeOverLife = (.5, 2.2), Drag = 3.5, Gravity = [0, .15, 0], ColorStart = [.45, .38, .3, 1], ColorEnd = [.55, .5, .45, 1],
                    Alpha = [(0, 0), (.1, .7), (1, 0)], Additive = false, Texture = Look.Smoke
                });
                AddLayer(root, new Layer("Pebbles")
                {
                    Burst = 14, Shape = EmitShape.GroundCircle, ShapeSize = [.2], ShapeCenter = [0, .05, 0], RadialSpeed = (1, 2.5),
                    Velocity = [0, 2.5, 0], VelocitySpread = [.3, .8, .3], Life = (.8, 1.2), Size = [.04, .04], SizeRandom = .4,
                    Gravity = [0, -9.81, 0], GroundBounce = .35, GroundFriction = .5, ColorStart = [.25, .2, .16, 1],
                    ColorEnd = [.25, .2, .16, 1], Alpha = [(0, 1), (.85, 1), (1, 0)], Additive = false
                });
                root.Comment("Reference · Landing dust (one shot)\nA dust ring pushed out along the ground (radial speed from a " +
                    "circle, strong drag, puffs that grow) and a few pebbles that bounce on the ground (Collide Plane, no Field).\n" +
                    "着地の土ぼこり。地面に沿って広がる土煙（円から外向きの速さ、強い減速、大きくなる煙）と、地面で跳ねる小石（Collide Plane、Field なし）。");
                break;
            case "ReferenceSplash":
                loop = false;
                AddLayer(root, new Layer("Droplets")
                {
                    Burst = 60, Shape = EmitShape.GroundCircle, ShapeSize = [.15], ShapeCenter = [0, .02, 0], RadialSpeed = (.8, 2),
                    Velocity = [0, 4, 0], VelocitySpread = [.4, 1.2, .4], Life = (.9, 1.3), Size = [.035, .12], Gravity = [0, -9.81, 0],
                    Drag = .2, GroundBounce = .1, GroundFriction = .8, ColorStart = [.8, .9, 1, 1], ColorEnd = [.7, .85, 1, 1],
                    Alpha = [(0, .9), (.8, .8), (1, 0)], Additive = false, AlongVelocity = true
                });
                AddLayer(root, new Layer("Spray mist")
                {
                    Burst = 20, Shape = EmitShape.GroundCircle, ShapeSize = [.2], ShapeCenter = [0, .15, 0], Velocity = [0, 1.2, 0], VelocitySpread = [.5, .4, .5],
                    Life = (.6, 1), Size = [.35, .35], SizeRandom = .3, SizeOverLife = (.5, 1.8), Drag = 2,
                    ColorStart = [.85, .92, 1, 1], ColorEnd = [.9, .95, 1, 1], Alpha = [(0, 0), (.1, .5), (1, 0)], Additive = false,
                    Texture = Look.Smoke
                });
                AddRing(root, "Ripple", [.6, .8, 1.1], growth: 2.5, startScale: .2, duration: .9, height: .01);
                root.Comment("Reference · Water splash (one shot)\nDroplets thrown up and stretched along their velocity, falling " +
                    "under gravity and stopping on the ground (Collide Plane), a soft spray mist and a ripple ring on the surface.\n" +
                    "水しぶき。上に飛んで速度の向きに伸びるしずく（重力で落ち、Collide Plane で地面に止まる）、柔らかい霧、水面の波紋。");
                break;
            case "ReferenceAura":
                AddLayer(root, new Layer("Rising wisps")
                {
                    Rate = 50, Shape = EmitShape.GroundCircle, ShapeSize = [.55], ShapeCenter = [0, .3, 0], Velocity = [0, 1.2, 0], VelocitySpread = [.05, .3, .05],
                    Life = (.8, 1.3), Size = [.3, .6], SizeRandom = .3, SizeOverLife = (1, .3), NoiseStrength = 1.2, NoiseFrequency = 1.2,
                    NoiseFlow = .8, ColorStart = [.5, 1.4, 3, 1], ColorEnd = [.3, .6, 2, 1], Alpha = [(0, 0), (.25, .7), (1, 0)],
                    Texture = Look.Smoke
                });
                AddLayer(root, new Layer("Aura sparks")
                {
                    Rate = 25, Shape = EmitShape.GroundCircle, ShapeSize = [.5], ShapeCenter = [0, .05, 0], Velocity = [0, 2, 0], VelocitySpread = [.2, .6, .2],
                    Life = (.5, .9), Size = [.03, .03], NoiseStrength = 3, NoiseFrequency = 1.5, NoiseFlow = 1,
                    ColorStart = [2, 3, 5, 1], ColorEnd = [1, 1.5, 4, 1], Alpha = [(0, 1), (.7, 1), (1, 0)]
                });
                AddCircle(root, "Ground ring", shape: 4, radius: .7, color: [.6, 1.2, 3], degreesPerSecond: 40);
                root.Comment("Reference · Aura (looping)\nAround a character standing at the effect origin: additive wisps rising " +
                    "from a 0.55 m circle and swayed by curl noise, small sparks and a turning ring at the feet. Attach it to the " +
                    "character (Owner Matrix) to follow it.\n" +
                    "オーラ。エフェクトの原点に立つキャラクターの周り：半径 0.55 m の円から上がり、カールノイズで揺れる加算の炎、小さな火花、足元で回るリング。キャラクターに付けると追従します。");
                break;
            case "ReferenceBeam":
                AddBeam(root, "Beam core", diameter: .08, length: 10, color: [2.5, 3, 5]);
                AddBeam(root, "Beam glow", diameter: .3, length: 10, color: [.5, .8, 2]);
                AddLayer(root, new Layer("Source glow")
                {
                    Rate = 30, Life = (.1, .15), Size = [.5, .5], SizeRandom = .2, ColorStart = [3, 3.5, 5, 1], ColorEnd = [2, 2.5, 5, 1],
                    Alpha = [(0, 1), (1, 0)]
                });
                AddLayer(root, new Layer("Impact flash")
                {
                    Rate = 30, ShapeCenter = [0, 0, 10], Life = (.08, .12), Size = [.8, .8], SizeRandom = .3,
                    ColorStart = [3, 3.5, 5, 1], ColorEnd = [2, 2.5, 5, 1], Alpha = [(0, 1), (1, 0)]
                });
                AddLayer(root, new Layer("Impact sparks")
                {
                    Rate = 80, ShapeCenter = [0, 0, 10], Velocity = [0, 0, -2], VelocitySpread = [3, 3, 1.5], Life = (.2, .4),
                    Size = [.02, .2], Gravity = [0, -4, 0], Drag = 3, ColorStart = [3, 3.5, 5, 1], ColorEnd = [1, 1.5, 4, 1],
                    Alpha = [(0, 1), (1, 0)], AlongVelocity = true
                });
                root.Comment("Reference · Beam (looping)\nA 10 m beam along the emitter's +Z (forward): a thin core and a wide glow " +
                    "(a procedural Cylinder placed by Transform Between Points, whose Width pulses with Effect Age), a glow at the source " +
                    "and a flash and sparks where it hits. Wire moving points to the placements' Start and End to aim the beam between them.\n" +
                    "ビーム。エミッターの +Z（前）へ 10 m：細い芯と太い光（Procedural の Cylinder を 2 点の間の変換で置く。太さは Effect Age で脈打つ）、根元の光、当たった所の閃光と火花。配置の始点と終点に動く点をつなぐと、その間にビームを向けられます。");
                break;
            default:
                throw new ArgumentException("Unknown reference effect.", nameof(name));
        }
        return root.Graph with { AutoDestroyWhenIdle = !loop };
    }

    // A CPU Particle from a layer: Emission (rate + burst), Spawn (shape, speed, life, size, colour), Update (gravity,
    // drag, size and colour over life) and a CPU Sprite Renderer with a procedural texture.
    // #170: each layer is the module stack of other engines: a shape, Initialize Particle, start velocity (Add
    // Velocity from Point for a radial burst) in Spawn; Drag, Noise Force, Integrate Motion (gravity), Size over Life
    // and Color over Life (its Alpha Curve holds the layer's alpha keys) in Update.
    private static Guid AddLayer(Builder root, Layer layer)
    {
        var spawn = new Builder();
        var entry = spawn.Add("CpuParticleStageEvent", "Spawn");
        var output = spawn.Add("CpuParticleAttributesOutput", "Spawn output");
        spawn.Wire(entry, output, "signal", "then");
        var emitter = spawn.Add("CpuParticleEmitterInput", "Emitter input");
        // Shape → position, moved with the emitter. A radial speed needs the place before that move, so it moves it itself.
        var kind = layer.Shape switch { EmitShape.Box => "Box", EmitShape.Circle or EmitShape.GroundCircle => "Disk", _ => "Sphere" };
        var half = layer.Shape is EmitShape.Box ? layer.ShapeSize : Enumerable.Repeat(layer.Shape == EmitShape.Point ? .02 : layer.ShapeSize[0], 3).ToArray();
        var follows = layer.RadialSpeed == (0, 0);
        var shape = spawn.Emit("Emit from the " + (kind == "Disk" ? "circle" : kind.ToLowerInvariant()),
            layer.Name + (kind == "Disk" ? " circle" : " " + kind.ToLowerInvariant()), kind, half, layer.ShapeCenter, follows, standing: layer.Shape == EmitShape.Circle);
        if (follows) spawn.Wire(shape, output, "position", "position");
        else
        {
            var position = spawn.Add("TransformPoint", "Move with the emitter");
            spawn.Wire(emitter, position, "matrix", "matrix");
            spawn.Wire(shape, position, "point", "position");
            spawn.Wire(position, output, "position", "value");
        }
        // Start velocity: base + random spread (+ radial speed from the shape centre), turned with the emitter.
        // #172: the Sample Index is typed only so the samples, whose node ids are new each time, compile the same.
        var spread = spawn.Add("RandomVector3", "Velocity spread", ("sampleIndex", "float", 3d),
            ("min", "vector3", layer.VelocitySpread.Select(value => -value).ToArray()), ("max", "vector3", layer.VelocitySpread));
        var velocity = spawn.Add("AddVector3", "Start velocity", ("b", "vector3", layer.Velocity));
        spawn.Wire(spread, velocity, "a", "value");
        var (total, totalPort) = (velocity, (string?)null);
        if (layer.RadialSpeed != (0, 0))
        {
            var radial = spawn.Module(Assets.CpuParticleModuleLibrary.AddVelocityFromPointId, "Radial speed",
                ("Point", layer.ShapeCenter), ("Speed Min", layer.RadialSpeed.Min), ("Speed Max", layer.RadialSpeed.Max));
            spawn.Wire(shape, radial.Node.Id, radial.In("Position"), "position");
            spawn.Wire(velocity, radial.Node.Id, radial.In("Velocity"));
            (total, totalPort) = (radial.Node.Id, radial.Out("Velocity"));
        }
        var turned = spawn.Add("TransformDirection", "Turn with the emitter");
        spawn.Wire(emitter, turned, "matrix", "matrix");
        spawn.Wire(total, turned, "direction", totalPort);
        spawn.Wire(turned, output, "velocity", "value");
        var init = spawn.Module(Assets.CpuParticleModuleLibrary.InitializeParticleId, null,
            ("Life Min", layer.Life.Min), ("Life Max", layer.Life.Max), ("Size", layer.Size), ("Size Random", layer.SizeRandom),
            ("Color", layer.ColorStart));
        spawn.Wire(init.Node.Id, output, "life", init.Out("Life"));
        spawn.Wire(init.Node.Id, output, "size", init.Out("Size"));
        spawn.Wire(init.Node.Id, output, "color", init.Out("Color"));

        var update = new Builder();
        var tick = update.Add("CpuParticleStageEvent", "Update");
        var input = update.Add("CpuParticleAttributesInput", "Particle attributes");
        var drag = update.Module(Assets.CpuParticleModuleLibrary.DragId, null, ("Drag", layer.Drag));
        update.Wire(input, drag.Node.Id, drag.In("Velocity"), "velocity");
        update.Wire(input, drag.Node.Id, drag.In("Delta"), "stepDelta");
        var (moving, movingPort) = (drag.Node.Id, drag.Out("Velocity"));
        if (layer.NoiseStrength != 0)
        {
            // Curl noise (#166): the position scaled by the frequency, flowing over time.
            var noise = update.Module(Assets.CpuParticleModuleLibrary.NoiseForceId, null, ("Strength", layer.NoiseStrength),
                ("Frequency", layer.NoiseFrequency), ("Flow Speed", layer.NoiseFlow));
            update.Wire(input, noise.Node.Id, noise.In("Position"), "position");
            update.Wire(moving, noise.Node.Id, noise.In("Velocity"), movingPort);
            update.Wire(input, noise.Node.Id, noise.In("Delta"), "stepDelta");
            (moving, movingPort) = (noise.Node.Id, noise.Out("Velocity"));
        }
        var motion = update.Add("CpuParticleIntegrateMotion", "Integrate motion (gravity)", ("acceleration", "vector3", layer.Gravity));
        update.Wire(input, motion, "position", "position");
        update.Wire(moving, motion, "velocity", movingPort);
        update.Wire(input, motion, "delta", "stepDelta");
        var (placed, placedPort, landed, landedPort) = (motion, "position", motion, "velocity");
        if (layer.GroundBounce is { } bounce)
        {
            // Collide Plane: the ground at y = 0 (no Field). Radius = half the sprite width so it rests on the ground.
            var ground = update.Add("CollidePlane", "Ground", ("normal", "vector3", new double[] { 0, 1, 0 }),
                ("radius", "float", layer.Size[0] * .5), ("bounce", "float", bounce), ("friction", "float", layer.GroundFriction));
            update.Wire(motion, ground, "position", "position");
            update.Wire(motion, ground, "velocity", "velocity");
            (placed, placedPort, landed, landedPort) = (ground, "value", ground, "velocity");
        }
        var size = update.Module(Assets.CpuParticleModuleLibrary.SizeOverLifeId, null, ("Size", layer.Size),
            ("Size Random", layer.SizeRandom), ("Start Scale", layer.SizeOverLife.Start), ("End Scale", layer.SizeOverLife.End));
        var colour = update.Module(Assets.CpuParticleModuleLibrary.ColorOverLifeId, null, ("Start Color", layer.ColorStart),
            ("End Color", layer.ColorEnd), ("Alpha Curve", layer.Alpha));
        var updated = update.Add("CpuParticleAttributesOutput", "Update output");
        update.Wire(tick, updated, "signal", "then");
        update.Wire(placed, updated, "position", placedPort);
        update.Wire(landed, updated, "velocity", landedPort);
        update.Wire(size.Node.Id, updated, "size", size.Out("Size"));
        update.Wire(colour.Node.Id, updated, "color", colour.Out("Color"));

        var particle = new Builder();
        var emission = ParticleEmission.Create(Guid.NewGuid(), layer.Rate, layer.Burst);
        particle.AddChild("ParticleEmission", "Emission", emission.ChildGraph!);
        particle.AddChild("CpuParticleSpawn", "Spawn", spawn.Graph);
        particle.AddChild("CpuParticleUpdate", "Update", update.Graph);
        var material = particle.Add("CpuParticleInputMaterial", "Material");
        var sprite = GraphNodeDefinition.All.Single(item => item.TypeName == "CpuParticleSpriteDraw");
        var render = layer.AlongVelocity
            ? RenderGraphPresets.Apply(sprite.Kind, null, RenderGraphPresets.StretchBySpeed)
            : RenderGraphSchema.CreateDefault(sprite.Kind);
        if (layer.Side is { } side) render = OnOneSide(render, side.Than, side.Nearer);
        var draw = particle.AddChild("CpuParticleSpriteDraw", "CPU Sprite Renderer", render);
        particle.Wire(material, draw, "material", "value");
        var node = root.AddChild("CpuParticle", layer.Name, particle.Graph, ("capacity", "int", layer.Capacity));
        if (layer.SharedMaterial is { } shared)
        {
            root.Wire(shared, node, CpuParticleSchema.PortId(material), "value");
            return node;
        }
        if (layer.Material is { } own)
        {
            root.Wire(ProceduralNode(root, "ProceduralMaterial", layer.Name + " material", own), node, CpuParticleSchema.PortId(material), "value");
            return node;
        }
        var texture = layer.Texture == Look.Smoke ? root.AddProcedural("ProceduralTexture", layer.Name + " texture", SmokeTexture)
            : root.Add("ProceduralTexture", layer.Name + " texture");
        // Smoke and fireballs are soft particles (#169): their material fades alpha where the puff meets the scene and
        // near the camera.
        var blend = layer.Additive ? "additive" : "alpha";
        var procedural = layer.Texture == Look.Smoke
            ? ProceduralNode(root, "ProceduralMaterial", layer.Name + " material", SoftSmokeMaterial with { Blend = blend })
            : layer.SameAtEveryExposure ? ProceduralNode(root, "ProceduralMaterial", layer.Name + " material", GlowAtEveryExposure with { Blend = blend })
            : root.Add("ProceduralMaterial", layer.Name + " material", ("blend", "string", blend));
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
        var draw = root.DirectRibbon("Trail ribbon", ("uvMode", "enum:864fea49-8719-4c36-a7d1-1f3000000e01", 4), ("repeatLength", "float", .5));
        var drawNode = root.Node(draw);
        var card = drawNode.ChildGraph!.Nodes.Single(node => RibbonRendererSchema.Is(node.Kind));
        root.Replace(draw, drawNode with
        {
            ChildGraph = drawNode.ChildGraph with { Nodes = [.. drawNode.ChildGraph.Nodes.Select(node =>
                node.Id == card.Id ? card with { ChildGraph = TaperAlongRibbon(card.ChildGraph!) } : node)] }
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
            Clouds(0, 3, 3, 4, .5f, 4, 5, 49, 56), Greys(4, .25f), Pixel(18, 3, 5, []), Pixel(24, 6, 0, [])
        ],
        OutputRegister = 7
    };

    // Texture 0 at the quad UV, its alpha times Depth Fade (0.6 m) times Camera Fade (from 0.3 m over 0.7 m): soft
    // particles (soft-particles.md). Where an engine cannot read the scene depth both fades are 1.
    private static readonly ProceduralRecipe SoftSmokeMaterial = ProceduralResourceSchema.Default("ProceduralMaterial") with
    {
        Operations =
        [
            Pixel(30, 0, 0, [0]), Pixel(ProceduralResourceSchema.DepthFadeKind, 0, 0, [.6f]),
            Pixel(ProceduralResourceSchema.CameraFadeKind, 0, 0, [.3f, .7f]), Pixel(18, 2, 3, []), Pixel(29, 1, 4, [])
        ],
        OutputRegister = 5
    };

    // The default material (texture x particle colour), its light free of the camera's exposure.
    private static readonly ProceduralRecipe GlowAtEveryExposure = ProceduralResourceSchema.Default("ProceduralMaterial") with
    {
        Operations = [Pixel(30, 0, 0, [0]), Pixel(ProceduralResourceSchema.ExposureCompensationKind, 1, 0, [1])], OutputRegister = 2
    };

    // #343: body (1 at the centre, 0 at the rim) x rising noise, different for each particle, - the normalized age. Masked
    // draws it from 0.5 up; the inner part is yellow, the rest orange, with a hard edge between them, times the particle's colour.
    private static readonly ProceduralRecipe ToonFlameMaterial = ProceduralResourceSchema.Default("ProceduralMaterial") with
    {
        Operations =
        [
            Pixel(36, 0, 0, []), Pixel(17, 0, 1, []), Clouds(2, 4, 2, 2, .5f, 0, 1, 3.33f, 40), Greys(3, .3f, .8f),
            Pixel(5, 0, 0, [.5f, .5f, 2]), Pixel(25, 5, 0, []), Pixel(18, 6, 4, []), Pixel(4, 7, 0, [2.8f]), Pixel(33, 0, 0, []),
            Pixel(19, 8, 9, []), Pixel(27, 10, 0, [1, .22f, .02f, 1, 1, .8f, .12f, 1, .99f, 1.01f]),
            Pixel(24, 10, 0, []), Pixel(29, 11, 12, [])
        ],
        OutputRegister = 13, Blend = "masked"
    };

    // An fBm noise that moves by whole turns in a number of seconds.
    internal static ProceduralPixelOperation Clouds(uint uv, int across, int up, int octaves, float gain, int turnsU, int turnsV, float seconds, uint seed = 1) =>
        ProceduralResourceSchema.CreatePixel(ProceduralResourceSchema.NoiseKind, uv) with
        {
            Mode = NoiseCard.Fbm, Stretch = across != up, Seed = seed, Values = [across, up, turnsU, turnsV, octaves, gain, 0, 0, 0, 2, 0, seconds]
        };

    // A noise that only scrolls: its picture stands still in a texture, which is drawn once, and the material moves its UV.
    private static ProceduralRecipe StillNoise(ProceduralPixelOperation noise, float low, int resolution) => ProceduralResourceSchema.Default("ProceduralTexture") with
    {
        Operations = [noise with { Values = [.. noise.Values.Select((value, index) => index is 2 or 3 ? 0 : value)] }, Greys(1, low)],
        OutputRegister = 2, Resolution = resolution
    };

    private static ProceduralPixelOperation Scrolled(uint uv, ProceduralPixelOperation noise) =>
        Pixel(ProceduralResourceSchema.ScrollUvKind, uv, 0, [noise.Values[2], noise.Values[3], noise.Values[11]]);

    // A softer contrast in all four numbers: greys from `low` to `high`, or to 1 - `low`.
    private static ProceduralPixelOperation Greys(uint a, float low, float high = 0) => Pixel(27, a, 0,
        high == 0 ? [low, low, low, low, 1 - low, 1 - low, 1 - low, 1 - low, 0, 1] : [low, low, low, low, high, high, high, high, 0, 1]);

    private static ProceduralPixelOperation Pixel(uint kind, uint a, uint b, float[] values)
    {
        var packed = new float[12]; values.CopyTo(packed, 0);
        return new() { Kind = kind, InputA = a, InputB = b, Values = packed };
    }

    private static Guid ProceduralNode(Builder root, string kind, string name, ProceduralRecipe recipe) =>
        root.AddProcedural(kind, name, recipe);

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

    // #171 a decal projected down onto the ground at the effect origin: a Direct Decal Renderer whose box is size metres
    // (width, depth, length) and whose color fades out over fadeSeconds. No material: the engine's default decal look.
    private static void AddDecal(Builder root, string name, double[] size, double[] color, double fadeSeconds)
    {
        var child = DirectDrawSchema.CreateDecalChild(out var card, out _);
        var render = child.Nodes.Single(node => node.Id == card).ChildGraph!;
        var output = render.Nodes.Single(node => node.Kind.Value == RenderGraphSchema.OutputKind);
        var sizeDefinition = GraphNodeDefinition.All.Single(item => item.Kind.Value == "FloatX3");
        var sizeNode = new GraphNodeSnapshot(Guid.NewGuid(), sizeDefinition.Kind, name + " size", 600, 300,
            sizeDefinition.PortType, sizeDefinition.PortCategory,
            Parameters: [new("value", "vector3", JsonSerializer.SerializeToElement(size))]);
        render = render with
        {
            Nodes = [.. render.Nodes, sizeNode],
            Connections = [.. render.Connections.Where(edge => !(edge.TargetNodeId == output.Id && edge.TargetPortId == "size")),
                new(sizeNode.Id, output.Id, "size")]
        };
        child = child with { Nodes = child.Nodes.Select(node => node.Id == card ? node with { ChildGraph = render } : node).ToArray() };
        var draw = root.AddChild(DirectDrawSchema.KindName, name, child);
        root.Replace(draw, DirectDrawAuthoring.WithFade(root.Node(draw), fadeSeconds, color));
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

    // A beam along +Z: a procedural Cylinder (centre pivot, 1 m along Y) placed by Transform Between Points (#206) from
    // the origin to (0, 0, length); its diameter (Width) pulses ±20 % with Effect Age. Wire moving points to Start and
    // End to aim it between them.
    private static void AddBeam(Builder root, string name, double diameter, double length, double[] color)
    {
        var age = root.Add("EffectAge", name + " age");
        var phase = root.Add("Multiply", name + " pulse speed", ("b", "float", 30d));
        root.Wire(age, phase, "a", "value");
        var wave = root.Add("Sin", name + " pulse");
        root.Wire(phase, wave, "a");
        var width = root.Add("Mad", name + " width", ("b", "float", diameter * .2), ("c", "float", diameter));
        root.Wire(wave, width, "a", "value");
        var placement = root.Add("TwoPointTransform", name + " placement", ("start", "vector3", new[] { 0d, 0, 0 }),
            ("end", "vector3", new[] { 0, 0, length }),
            ("lengthAxis", "enum:b0af61d2-29f6-4cc9-a71e-000000000205", 1));
        root.Wire(width, placement, "width", "value");
        AddDirectModel(root, name, new ProceduralRecipe
        {
            Shape = 8, SegmentsU = 24, SegmentsV = 1, Size = [1, 1, 1], PivotMode = 0
        }, color, placement);
    }
}
