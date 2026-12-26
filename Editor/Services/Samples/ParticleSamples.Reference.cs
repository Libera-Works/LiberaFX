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
        ["ReferenceFire", "ReferenceSmoke", "ReferenceSparks", "ReferenceExplosion",
         "ReferenceMuzzleFlash", "ReferenceMagicCircle", "ReferencePortal", "ReferenceTrail",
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
        public bool Upright { get; init; }                           // turns to the camera around the vertical axis only
        public bool AnyAngle { get; init; }                          // each sprite is born turned by another angle
        // Collide Plane on the ground (y = 0 in the effect's space) after Integrate Motion; null = no collision.
        public double? GroundBounce { get; init; }
        public double GroundFriction { get; init; } = .4;
        public Look Texture { get; init; } = Look.Glow;
        public bool SameAtEveryExposure { get; init; }               // the glow's material ends in Exposure Compensation 1 (#284)
        public ProceduralRecipe? Material { get; init; }             // in place of the Look's texture and material
        public (double[] Than, bool Nearer)? Side { get; init; }     // shows only what is nearer to the camera than this place, or only the rest
        public Guid? SharedMaterial { get; init; }                   // a material node that several layers use, in place of the others
    }

    // The body of a flame and the tongues around it: ReferenceFire has one, ReferenceMagicFire two.
    private static void AddFlames(Builder root, string fire, double x, (float At, float Red, float Green, float Blue, float Alpha)[] colours, bool sameAtEveryExposure)
    {
        string Named(string part) => fire.Length == 0 ? part : fire + " " + char.ToLowerInvariant(part[0]) + part[1..];
        ProceduralRecipe Ends(ProceduralRecipe material) => sameAtEveryExposure ? material with
        {
            Operations = [.. material.Operations, Pixel(ProceduralResourceSchema.ExposureCompensationKind, material.OutputRegister, 0, [1])],
            OutputRegister = (uint)material.Operations.Length + 1
        } : material;
        var picture = root.AddProcedural("ProceduralTexture", Named("Flame body picture"), FlamePicture.Fire(colours));
        var material = root.AddProcedural("ProceduralMaterial", Named("Flame body material"), Ends(SoftSmokeMaterial));
        root.Wire(picture, material, "texture0", "value");
        AddLayer(root, new Layer(Named("Flame body"))
        {
            Capacity = 1, Burst = 1, ShapeCenter = [x, 1, 0], Life = (1e6, 1e6), Size = [2.3, 2.3], Alpha = [(0, 1), (1, 1)], Upright = true, SharedMaterial = material
        });
        AddLayer(root, new Layer(Named("Flames"))
        {
            Rate = 11, Shape = EmitShape.GroundCircle, ShapeSize = [.22], ShapeCenter = [x, .62, 0], Velocity = [0, .5, 0], VelocitySpread = [.05, .25, .05],
            Life = (.6, 1.1), Size = [.6, 1.1], SizeRandom = .25, SizeOverLife = (1, .3), Gravity = [0, 2.8, 0],
            NoiseStrength = 1.2, NoiseFrequency = 1.4, NoiseFlow = .8, ColorStart = [.6, .6, .6, 1], ColorEnd = [.8, .8, .8, 1], Alpha = [(0, 0), (.3, 1), (1, 1)], Upright = true, Material = Ends(FlameTongueMaterial(colours))
        });
    }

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
                AddFlames(root, "", 0, FireColours, false);
                AddLayer(root, FireEmbers);
                AddLayer(root, new Layer("Smoke above the fire")
                {
                    Rate = 7, Shape = EmitShape.GroundCircle, ShapeSize = [.15], ShapeCenter = [0, 1.7, 0], Velocity = [0, 1, 0],
                    VelocitySpread = [.15, .2, .15], Life = (2, 3), Size = [.9, .9], SizeRandom = .2, SizeOverLife = (.7, 1.9), AnyAngle = true,
                    Drag = .2, NoiseStrength = .8, NoiseFrequency = .7, NoiseFlow = .3, ColorStart = [.45, .42, .4, 1], ColorEnd = [.8, .8, .8, 1],
                    Alpha = [(0, 0), (.25, .5), (1, .3)], Additive = false, Material = TornSmokeMaterial
                });
                root.Comment("Reference · Fire (looping)\nFlame body: one standing sprite whose Procedural Texture draws a flame; it turns to the camera around the vertical axis only. Flames: tall sprites born on a small circle on the ground; they rise faster and shrink with age, so the fire is wide at its foot. " +
                    "Their material is a pointed tongue torn by a noise. Particle Seed gives every flame a part of the noise of its own, and Life eats it away. " +
                    "The Color Ramp is yellow where much is left and red at the edges. The body is alpha-blended, so it also shows on a bright background; the flames add their light to it. Embers: small fast sparks. Smoke: puffs that grow as they rise. " +
                    "The Noise Force module (flowing curl noise) in Update pushes every layer; Size over Life and Color over Life shape it.\n" +
                    "炎の本体・炎の舌・火の粉・上の煙の 4 層。本体は、Procedural Texture で描いた炎を見せる 1 枚のスプライトで、縦の軸のまわりだけでカメラを向きます。炎の舌は、地面の小さな円から生まれる縦長のスプライトです。年を取るほど速く上がって小さくなるので、根元が広い炎になります。" +
                    "マテリアルは、先のとがった舌の形をノイズでちぎったものです。Particle Seed で 1 つずつノイズの違う場所を使い、寿命で欠けていきます。" +
                    "色のグラデーションは、多く残る所が黄色、縁が赤です（本体はアルファなので明るい背景でも見え、炎の舌はその上に光を足します）。" +
                    "各層は Update の Noise Force（流れるカール ノイズ）で押され、大きさと色は標準モジュール（Size over Life、Color over Life）で変わります。");
                break;
            case "ReferenceMagicFire":
                AddFlames(root, "Campfire", -1, FireColours, false);
                AddLayer(root, FireEmbers with { Name = "Campfire embers", ShapeCenter = [-1, .05, 0] });
                AddFlames(root, "Magic", 1, MagicFireColours, true);
                AddLayer(root, FireEmbers with
                {
                    Name = "Magic embers", ShapeCenter = [1, .05, 0], ColorStart = [.4, .7, 1, 1], ColorEnd = [.4, .15, .9, 1], SameAtEveryExposure = true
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
                    Rate = 12, Shape = EmitShape.Sphere, ShapeSize = [.2], Velocity = [0, 1, 0], VelocitySpread = [.2, .2, .2],
                    Life = (3, 4.5), Size = [1.1, 1.1], SizeRandom = .25, SizeOverLife = (.5, 2.3), AnyAngle = true, Gravity = [.15, .1, 0], Drag = .3,
                    NoiseStrength = 1, NoiseFrequency = .6, NoiseFlow = .25, ColorStart = [.7, .68, .66, 1], ColorEnd = [1, 1, 1, 1], Alpha = [(0, 0), (.12, .9), (1, .7)],
                    Additive = false, Material = TornSmokeMaterial
                });
                root.Comment("Reference · Smoke column (looping)\nAlpha-blended puffs: slow rise, sideways wind, drag, curl noise that makes the column billow, grow over life. The material is a noise that Life eats away: the puffs tear, they do not only fade. Its Color Ramp is dark where the smoke is thick and light at the edges.\n" +
                    "煙の柱。アルファブレンドのノイズのパフが、カール ノイズで揺らぎながらゆっくり上がり、大きくなります。マテリアルは寿命に食われていくノイズなので、薄くなるだけでなく、ちぎれて消えます。色のグラデーションは、濃い所が暗く、縁が明るいです。");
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
                AddGroundDisk(root, "Scorch mark", radius: 2.3, color: [1, 1, 1], ScorchMaterial, fadeSeconds: 6);
                AddLayer(root, new Layer("Smoke")
                {
                    Burst = 26, Shape = EmitShape.Sphere, ShapeSize = [.7], RadialSpeed = (1.5, 4), Velocity = [0, 1.1, 0],
                    Life = (2, 4), Size = [1.9, 1.9], SizeRandom = .3, SizeOverLife = (.6, 1.8), AnyAngle = true, Drag = 1.8,
                    ColorStart = [.22, .2, .19, 1], ColorEnd = [.6, .58, .56, 1], Alpha = [(0, 0), (.06, 1), (1, .8)],
                    Additive = false, Material = TornSmokeMaterial
                });
                AddLayer(root, new Layer("Fireball")
                {
                    Burst = 34, Shape = EmitShape.Sphere, ShapeSize = [.4], RadialSpeed = (2, 5.5), Velocity = [0, .6, 0], Life = (.45, .95),
                    Size = [1.9, 1.9], SizeRandom = .3, SizeOverLife = (.6, 1.3), AnyAngle = true, Drag = 3, Gravity = [0, 1.5, 0],
                    ColorStart = [1.6, 1.6, 1.6, 1], ColorEnd = [.8, .8, .8, 1], Alpha = [(0, 1), (1, 1)], Material = TornFlameMaterial
                });
                AddLayer(root, new Layer("Flash")
                {
                    Burst = 1, Life = (.12, .12), Size = [4, 4], SizeOverLife = (.6, 1.2),
                    ColorStart = [6, 4, 2, 1], ColorEnd = [4, 1.5, .4, 1], Alpha = [(0, 1), (1, 0)], Material = SoftFlashMaterial
                });
                AddLayer(root, new Layer("Debris sparks")
                {
                    Burst = 120, Shape = EmitShape.Sphere, ShapeSize = [.2], RadialSpeed = (6, 14), Life = (.6, 1.4),
                    Size = [.03, .3], Gravity = [0, -9.81, 0], Drag = .8, ColorStart = [5, 2.8, 1, 1], ColorEnd = [2.5, .5, .1, 1],
                    Alpha = [(0, 1), (.8, 1), (1, 0)], AlongVelocity = true
                });
                AddRing(root, "Shock ring", [3, 1.5, .55], growth: 9, startScale: .5, duration: .5, height: .05);
                root.Comment("Reference · Explosion (one shot)\nFlash, fireball, debris sparks (along velocity), smoke, a ground " +
                    "shock ring (Direct Draw of a Procedural Ring scaled by Instance Age) and a scorch mark fading over 6 s. " +
                    "The scorch mark is a flat Procedural Model 1 cm above the ground; its material tears the edge of a dark disk with a noise.\n" +
                    "閃光・火の玉・破片の火花・煙・地面の衝撃波・焦げ跡（6 秒で消える）の 6 層。焦げ跡は、地面の 1 cm 上に置いた平らな Procedural Model です。マテリアルが、暗い円の縁をノイズでちぎっています。1 回だけ再生します。");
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
                var circleOwner = root.Add(OwnerMatrixLowering.KindName, "Owner Matrix");
                AddCircle(root, "Outer circle", shape: 4, radius: 1.75, color: [.6, 1.4, 3], degreesPerSecond: 25, owner: circleOwner, innerRadius: .84f, material: MarkedRingMaterial());
                AddCircle(root, "Inner circle", shape: 4, radius: 1.0, color: [1.2, 2, 3.5], degreesPerSecond: -45, owner: circleOwner);
                AddGroundDisk(root, "Ground glow", radius: 1.8, color: [.04, .1, .22], EvenGlowMaterial, owner: circleOwner);
                AddLayer(root, new Layer("Rising motes")
                {
                    Rate = 40, Shape = EmitShape.GroundCircle, ShapeSize = [1.5], ShapeCenter = [0, .05, 0], Velocity = [0, .9, 0], VelocitySpread = [.05, .3, .05],
                    Life = (1.2, 2), Size = [.06, .06], SizeRandom = .4, SizeOverLife = (1, .3),
                    ColorStart = [1.5, 2.4, 4, 1], ColorEnd = [.6, 1, 3, 1], Alpha = [(0, 0), (.2, 1), (1, 0)]
                });
                root.Comment("Reference · Magic circle (looping)\nTwo ground-aligned procedural rings (Direct Draw) turning in " +
                    "opposite directions by Instance Age, a soft round glow just above the ground and motes rising from the rim.\n" +
                    "魔法陣。地面に沿った 2 つのリングが逆向きに回り、地面のすぐ上にやわらかい丸い光があり、縁から光の粒が上がります。");
                break;
            case "ReferencePortal":
                var portalOwner = root.Add(OwnerMatrixLowering.KindName, "Owner Matrix");
                AddCircle(root, "Portal rim", shape: 20, radius: 1.4, color: [2.2, .6, 3.5], degreesPerSecond: 60, upright: true, owner: portalOwner);
                AddUprightGlow(root, "Portal depth", radius: 1.3, height: 1.6, color: [.22, .05, .6], owner: portalOwner);
                AddCircle(root, "Portal swirl", shape: 19, radius: 1.25, color: [.8, .3, 2.5], degreesPerSecond: -120, upright: true, owner: portalOwner);
                AddCircle(root, "Slower swirl", shape: 19, radius: 1.25, color: [1.1, .25, 1.6], degreesPerSecond: -75, upright: true, owner: portalOwner);
                AddLayer(root, new Layer("Drawn-in motes")
                {
                    Rate = 60, Shape = EmitShape.Circle, ShapeSize = [1.8], ShapeCenter = [0, 1.6, 0], RadialSpeed = (-1.6, -1.1),
                    Life = (.9, 1.2), Size = [.05, .05], SizeOverLife = (1, .2), ColorStart = [1.4, .8, 4, 1], ColorEnd = [3, 1.2, 4, 1],
                    Alpha = [(0, 0), (.3, 1), (1, 0)]
                });
                root.Comment("Reference · Portal (looping)\nAn upright rim and two swirls (Direct Draw of procedural Flame Ring and " +
                    "Swirl) turning against each other in front of a soft glow, with motes drawn into the centre.\n" +
                    "ポータル。立てたリングと 2 つの渦が、やわらかい光の前で逆向きに回り、光の粒が中心へ吸い込まれます。");
                break;
            case "ReferenceTrail":
                AddReferenceTrail(root);
                root.Comment("Reference · Trail (looping)\nA glowing head circles and bobs (position from Instance Age). Ribbon " +
                    "Point History keeps its path with Max Length 3 m and Point spacing 0.05 m; a Direct Ribbon Renderer draws it " +
                    "with UV mode Tile (World), and its Render Graph makes the alpha weaker toward the tail (1 − Normalized " +
                    "Age). The width stays the same: the material Glowing Line makes a weaker line narrower. Across the trail it has a white core, a light color, the full color and a soft edge. The head glow and the sparks are CPU Particles emitted at the head.\n" +
                    "光の頭が回りながら上下し（位置は Instance Age から）、Ribbon Point History が最大の長さ 3 m で通り道を覚え、" +
                    "Direct Ribbon Renderer がタイル（ワールド）で描きます。Render Graph で末尾へ向かってアルファを小さくします。幅は変えません。アルファが弱いと「光る線」が自分で細くなります。マテリアルは「光る線」です。中央の白から明るい色、本来の色へと変わり、ふちはなめらかに消えます。頭の光と火花は頭から出る CPU パーティクルです。");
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
                AddCircle(root, "Ground ring", shape: 4, radius: .7, color: [.6, 1.2, 3], degreesPerSecond: 40,
                    owner: root.Add(OwnerMatrixLowering.KindName, "Owner Matrix"));
                root.Comment("Reference · Aura (looping)\nAround a character standing at the effect origin: additive wisps rising " +
                    "from a 0.55 m circle and swayed by curl noise, small sparks and a turning ring at the feet. Attach it to the " +
                    "character and it goes along; the wisps and sparks already in the air stay behind.\n" +
                    "オーラ。エフェクトの原点に立つキャラクターの周り：半径 0.55 m の円から上がり、カールノイズで揺れる加算の炎、小さな火花、足元で回るリング。キャラクターに付けると追従します。");
                break;
            case "ReferenceBeam":
                AddReferenceBeam(root);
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
            ("Color", layer.ColorStart), ("Rotation Min (deg)", layer.AnyAngle ? -180d : 0), ("Rotation Max (deg)", layer.AnyAngle ? 180d : 0));
        spawn.Wire(init.Node.Id, output, "life", init.Out("Life"));
        if (layer.AnyAngle) spawn.Wire(init.Node.Id, output, "rotation", init.Out("Rotation"));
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
            : layer.Upright ? UprightRender(sprite.Kind) : RenderGraphSchema.CreateDefault(sprite.Kind);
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
        var age = root.Add("InstanceAge", "Trail age");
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
        // Upright, so that the ribbon does not run straight at a camera in front, where it would fold.
        root.Wire(Lane(sin, "Circle y and z", [0, .8, .5]), xz, "b");
        var head = root.Add("AddVector3", "Head position", ("b", "vector3", new[] { 0, 1.2, 0d }));
        var withBob = root.Add("AddVector3", "Circle + bob");
        root.Wire(xz, withBob, "a");
        root.Wire(Lane(bob, "Bob y", [0, .15, 0]), withBob, "b");
        root.Wire(withBob, head, "a");

        var history = root.Add("RibbonPointHistory", "Head path", ("capacity", "int", 128), ("maxAge", "float", 2d),
            ("maxLength", "float", 3d), ("minDistance", "float", .05), ("width", "float", .34));
        root.Wire(head, history, "position");
        var draw = root.DirectRibbon("Trail ribbon", ("uvMode", "enum:864fea49-8719-4c36-a7d1-1f3000000e01", 4), ("repeatLength", "float", .5));
        var drawNode = root.Node(draw);
        var card = drawNode.ChildGraph!.Nodes.Single(node => RibbonRendererSchema.Is(node.Kind));
        root.Replace(draw, drawNode with
        {
            ChildGraph = drawNode.ChildGraph with { Nodes = [.. drawNode.ChildGraph.Nodes.Select(node =>
                node.Id == card.Id ? card with { ChildGraph = GlowAlongRibbon(card.ChildGraph!, under: .12) } : node)] }
        });
        root.Wire(history, draw, RibbonRendererSchema.PointsPin(card.Id));
        root.WireRibbon(root.AddProcedural("ProceduralMaterial", "Glowing line", GlowingLineMaterial.Create([1, .48f, .14f], soft: GlowingLineMaterial.SoftEnds.None, cooling: true)), draw);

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

    private static GraphSnapshot UprightRender(GraphNodeKind sprite)
    {
        var render = RenderGraphSchema.CreateDefault(sprite);
        return render with
        {
            Nodes = [.. render.Nodes.Select(node => node.Kind.Value != RenderGraphOrientationLowering.FacingKind ? node : node with
            {
                Parameters = [new("mode", "int", JsonSerializer.SerializeToElement(RenderGraphOrientationLowering.Axis)), new("axis", "vector3", JsonSerializer.SerializeToElement(new[] { 0, 1, 0d }))]
            })]
        };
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

    // The torn puff of the hit marks (HitTorn), as a soft particle: Depth Fade and Camera Fade as in SoftSmokeMaterial.
    private static ProceduralRecipe SoftTorn(float eatenFrom, float eatenTo, float[] thin, float[] thick, float thickAt)
    {
        var torn = HitTorn("alpha", eatenFrom, eatenTo, thin, thick, thickAt);
        var last = torn.OutputRegister;
        return torn with
        {
            Operations = [.. torn.Operations, Pixel(ProceduralResourceSchema.DepthFadeKind, 0, 0, [.6f]), Pixel(ProceduralResourceSchema.CameraFadeKind, 0, 0, [.3f, .7f]),
                Pixel(18, last + 1, last + 2, []), Pixel(29, last, last + 3, [])],
            OutputRegister = last + 4
        };
    }

    // Computed, because HitTorn is in another part of this class.
    private static ProceduralRecipe TornFlameMaterial => SoftTorn(.05f, .8f, [1.3f, .06f, .01f, 0], [2.4f, 1.1f, .16f, 1], .5f);
    private static ProceduralRecipe TornSmokeMaterial => SoftTorn(.05f, .7f, [.95f, .95f, .95f, 0], [.3f, .3f, .3f, .95f], .6f);
    // Even in the middle and weaker toward the rim: what stands on it stays the brightest.
    private static ProceduralRecipe EvenGlowMaterial => Light([Pixel(5, 0, 0, [.5f, .5f, 2]), Pixel(26, 1, 0, [.2f, 1]), Pixel(25, 2, 0, [])]);
    // On a ring, U runs around it and V from the inside out: thin lines that are equally bright all the way, and small marks at equal
    // distances, by which one sees it turn.
    private static (ProceduralRecipe, PictureSteps) MarkedRingMaterial()
    {
        var steps = new List<ProceduralPixelOperation>();
        var blocks = new PictureSteps(0);
        uint Add(uint kind, string name, uint a = 0, uint b = 0, params float[] values)
        {
            steps.Add(Called(name, Pixel(kind, a, b, values)));
            return (uint)steps.Count;
        }
        uint Near(string name, uint value, float middle, float half, float soft) =>
            Add(25, name, Add(26, name + ": edge", Add(63, name + ": distance", Add(4, name + ": from its middle", value, 0, 1, 0, -middle)), 0, half, half + soft));
        uint Marks(string name, uint around, uint across, uint count, float share, float half) => Add(18, name,
            Near(name + " around", Add(65, name + ": place in one part", Add(4, name + $": {count} parts", around, 0, count, 0)), .5f, share, share * .5f),
            Near(name + " across", across, .46f, half, .04f));
        blocks.Block(steps.Count, "Lines", "Two closed lines, equally bright all the way round. The outer one has a weak glow.\n閉じた 2 本の線です。どこも同じ明るさで、外の線には弱い光が付きます。");
        uint across = Add(4, "Across the ring", 0, 0, 0, 1), around = Add(4, "Around the ring", 0, 0, 1, 0);
        var lines = Add(17, "Both lines", Near("Inner line", across, .1f, .02f, .06f), Near("Outer line", across, .84f, .05f, .07f));
        lines = Add(17, "Lines and glow", lines, Add(18, "Weak glow", Near("Glow", across, .84f, 0, .16f), Add(1, "Weak", 0, 0, .25f, .25f, .25f, .25f)));
        blocks.Block(steps.Count, "Marks", "36 dots, and a bar at every third one. By them one sees the ring turn.\n36 個の点と、3 つごとの短い棒です。回っているのが分かります。");
        var marks = Add(17, "All marks", Marks("Dots", around, across, 36, .06f, .05f), Marks("Bars", around, across, 12, .012f, .3f));
        Add(24, "Opacity 0 to 1", Add(18, "Not too bright", Add(17, "Lines and marks", lines, marks), Add(1, "Brightness", 0, 0, .75f, .75f, .75f, .75f)));
        return (Light([.. steps]), blocks);
    }
    private static ProceduralRecipe DiskGlowMaterial => Light([Pixel(5, 0, 0, [.5f, .5f, 2]), Pixel(25, 1, 0, []), Pixel(23, 2, 0, [1.8f])]);
    private static (float At, float Red, float Green, float Blue, float Alpha)[] FireColours =>
        [(0, 1, .05f, .01f, 0), (.2f, 1.3f, .16f, .01f, .5f), (.45f, 1.8f, .5f, .05f, .85f), (.85f, 2.3f, 1.15f, .22f, 1)];

    private static (float At, float Red, float Green, float Blue, float Alpha)[] MagicFireColours =>
        [(0, .22f, .02f, 1, 0), (.2f, .2f, .08f, 1.3f, .5f), (.45f, .12f, .45f, 1.8f, .85f), (.85f, .55f, 1.5f, 2.3f, 1)];

    // A tongue that is wide at its foot and pointed at its top. A noise of its own tears it, and Life leaves less and less of it.
    private static ProceduralRecipe FlameTongueMaterial((float At, float Red, float Green, float Blue, float Alpha)[] colours)
    {
        var steps = new PictureSteps(5);
        var own = steps.Add(16, "Own place in the noise", [0, steps.Add(36, "Particle seed", [])], [9, .5f]);
        var clouds = steps.Noise("Clouds", "fbm", steps.Add(3, "A part of a large noise", [own], [.17f, .1f]), 16, 16, 10, 2);
        var across = steps.Curve("Side to side", steps.Add(4, "Across", [0], [1, 0, 0]), (0, -.7), (.3, .5), (.5, .9), (.7, .5), (1, -.7));
        var up = steps.Curve("Thin upwards", steps.Add(4, "Up", [0], [0, -1, 1]), (0, 1.5), (.1, .55), (.25, .1), (.4, .15), (.7, .6), (1, 1.4));
        var body = steps.Add(19, "Body", [across, up]);
        var torn = steps.Add(17, "Torn body", [body, steps.Curve("How far it tears", clouds, (0, -1), (.5, 0), (1, 1))]);
        var left = steps.Add(19, "What is left", [torn, steps.Curve("Eaten by Life", steps.Add(33, "Life", []), (0, .25), (.4, .35), (1, 1.1))]);
        var colour = steps.Ramp("Colour by what is left", left, colours, "smooth");
        return steps.Material(steps.Add(29, "Soft at the ground", [colour, steps.Add(ProceduralResourceSchema.DepthFadeKind, "Depth fade", [], [.12f])]), "additive");
    }

    // A round glow that ends softly 1 m before the ground.
    private static ProceduralRecipe SoftFlashMaterial => Light([Pixel(5, 0, 0, [.5f, .5f, 2]), Pixel(25, 1, 0, []), Pixel(23, 2, 0, [1.8f]),
        Pixel(ProceduralResourceSchema.DepthFadeKind, 0, 0, [1]), Pixel(18, 3, 4, [])]);

    // A noise less the distance from the middle: burnt black inside, torn at the rim.
    private static ProceduralRecipe ScorchMaterial => HitRecipe("alpha",
        Larger(0, .2f), Clouds(1, 16, 16, 4, .55f, 0, 0, 10), Greys(2, .25f), FromMiddle(), HitRamp("Burnt less at the rim", 4, 0, 1, .15f, .95f),
        Called("What is burnt", Pixel(19, 3, 5, [])), Called("Colour by what is burnt", Pixel(27, 6, 0, [.03f, .022f, .018f, 0, .012f, .01f, .009f, .85f, 0, .45f])));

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

    // A procedural model drawn by a Direct Draw, placed by a Transform: rotation / scale driven by Instance Age.
    private static void AddDirectModel(Builder root, string name, ProceduralRecipe model, double[] color, Guid placement,
        double fadeSeconds = 1e6, ProceduralRecipe? material = null, PictureSteps? blocks = null)
    {
        var modelNode = ProceduralNode(root, "ProceduralModel", name + " model", model);
        var look = root.AddProcedural("ProceduralMaterial", name + " material",
            (material ?? ProceduralResourceSchema.Default("ProceduralMaterial") with { Blend = "additive", Emission = 1.5f }, blocks ?? new PictureSteps(0)));
        if (material is null) root.Wire(root.Add("ProceduralTexture", name + " texture"), look, "texture0", "value");
        var child = DirectDrawSchema.CreateModelChild(out var modelPin, out var materialPin);
        var draw = root.AddChild(DirectDrawSchema.KindName, name, child);
        root.Replace(draw, DirectDrawAuthoring.WithFade(root.Node(draw), fadeSeconds, color));
        root.Wire(modelNode, draw, modelPin, "value");
        root.Wire(look, draw, materialPin, "value");
        root.Wire(placement, draw, "drawMatrix", "value");
    }

    // A ground ring that grows from startScale by growth m/s and fades over duration.
    private static void AddRing(Builder root, string name, double[] color, double growth, double startScale, double duration, double height)
    {
        var age = root.Add("InstanceAge", name + " age");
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

    // A flat square 1 cm above the ground whose material draws something round: a glow, a scorch mark.
    private static void AddGroundDisk(Builder root, string name, double radius, double[] color, ProceduralRecipe material, double fadeSeconds = 1e6,
        Guid? owner = null)
    {
        var placement = root.Add("Transform", name + " placement", ("position", "vector3", new[] { 0, .01, 0 }), ("rotation", "vector3", new[] { 90d, 0, 0 }), ("scale", "vector3", new[] { radius, radius, 1 }));
        if (owner is { } at) root.Wire(at, placement, "parent", "value");
        AddDirectModel(root, name, new ProceduralRecipe { Shape = 14, SegmentsU = 1, SegmentsV = 1, Size = [2, 2, 1] }, color, placement, fadeSeconds, material);
    }

    // The same standing upright, 5 cm behind what turns in front of it.
    private static void AddUprightGlow(Builder root, string name, double radius, double height, double[] color, Guid owner)
    {
        var placement = root.Add("Transform", name + " placement", ("position", "vector3", new[] { 0, height, .05 }), ("scale", "vector3", new[] { radius, radius, 1 }));
        root.Wire(owner, placement, "parent", "value");
        AddDirectModel(root, name, new ProceduralRecipe { Shape = 14, SegmentsU = 1, SegmentsV = 1, Size = [2, 2, 1] }, color, placement, material: DiskGlowMaterial);
    }

    // A ring-like model turning about its axis by degreesPerSecond; upright stands it on the XY plane.
    private static void AddCircle(Builder root, string name, int shape, double radius, double[] color, double degreesPerSecond,
        bool upright = false, Guid? owner = null, float innerRadius = .82f, (ProceduralRecipe, PictureSteps)? material = null)
    {
        var age = root.Add("InstanceAge", name + " age");
        var degrees = root.Add("Multiply", name + " degrees", ("b", "float", degreesPerSecond));
        root.Wire(age, degrees, "a", "value");
        var spin = root.Add("ScalarToVector3", name + " angle ×3");
        root.Wire(degrees, spin, "a");
        // A Swirl is made standing (XY); every other ring lies flat (XZ).
        var stands = shape == 19;
        var axis = root.Add("MultiplyVector3", name + " spin axis", ("b", "vector3", stands ? new[] { 0, 0, 1d } : new[] { 0, 1, 0d }));
        root.Wire(spin, axis, "a");
        var turn = root.Add("Transform", name + " turn");
        root.Wire(axis, turn, "rotation");
        var stand = root.Add("Transform", name + " placement", ("position", "vector3", upright ? new[] { 0, 1.6, 0 } : new[] { 0, .02, 0 }),
            ("rotation", "vector3", upright && !stands ? new[] { 90d, 0, 0 } : new[] { 0d, 0, 0 }), ("scale", "vector3", new[] { radius, radius, radius }));
        if (owner is { } at) root.Wire(at, stand, "parent", "value");
        root.Wire(stand, turn, "parent", "value");
        AddDirectModel(root, name, new ProceduralRecipe
        {
            Shape = shape, SegmentsU = 96, SegmentsV = 2, Size = stands ? [2, 2, 1] : [2, 1, 2], InnerRadius = innerRadius, PivotMode = 3, Turns = 3
        }, color, turn, material: material?.Item1, blocks: material?.Item2);
    }
}
