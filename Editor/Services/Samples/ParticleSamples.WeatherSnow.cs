using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;

namespace LiberaFx.Services.Samples;

// #163 Snow by itself. Three depths, as in the rain. A flake falls slowly, sways on its own way, turns, and
// all of them go with the same soft gusts. A flake that reaches the ground lies there for some seconds and melts.
public static partial class ParticleSamples
{
    public const string WeatherSnowName = "WeatherSnow";
    private const string SnowHits = "Flakes on the ground";
    private const double SnowFrom = 7;

    private sealed record SnowLayer(string Name, int Capacity, double Rate, double Wide, double Deep, double Away, double Large, double Sway, double[] Colour, bool Lands)
    {
        /// <summary>The material gets the direction of the light as the turned sprite sees it.</summary>
        public bool Crystals { get; init; }
    }
    private const string SnowLight = "Light";

    private static GraphSnapshot WeatherSnow()
    {
        var root = new Builder();
        root.Block("White ground", "One large sprite lies flat: a thin white cover, thicker in some places. Far away it takes the colour of the haze.\n平らに寝かせた大きなスプライト 1 枚です。うすい雪で、所々が厚くなります。遠くは、もやの色になります。");
        var noise = root.AddProcedural("ProceduralTexture", "Flake noise", BreathNoise(false));
        var cover = FireMaterial(root, "Cover material", SnowCoverMaterial());
        root.Wire(noise, cover, "texture0", "value");
        var ground = new FireStage(update: false);
        ground.Set("position", ground.G.AtEmitter(ground.G.Add("FloatX3", "On the ground", ("value", "vector3", new[] { 0, .006, 8 }))), "value");
        ground.Init((600, 600), [100, 100], 0, [.70, .77, .89, .92]);
        FireSystem(root, "White ground", 1, CloudBurst(1), ground, new FireStage(update: true), cover, drawn: OnTheGround());

        root.Block("Snow", "Snow in three depths. Near: few and large. They are snow crystals with six arms, which Snow Crystal grows at export, and four crystals in any turn make them all different. Middle: they come to lie on the ground. Far: many and tiny. The camera looks along +Z from about 9 m in front of the middle.\n" +
            "雪を 3 つの奥行きで出します。手前は少なく、大きい。Snow Crystal が書き出しのときに育てた六角形の結晶で、4 つの結晶の向きを変えて、どれも違って見せます。中ほどは地面に積もる。奥は多くて小さい。");
        root.Add("OwnerMatrix", "Owner Matrix"); // where the game puts the effect
        var crystals = CrystalTexture(root, "Four crystals", 4, 96, 256, 11);
        var near = CrystalMaterial(root, "Near flake material", crystals, 4, (graph, look) =>
        {
            graph.Wire(graph.Add("ImageParticleColor", "Particle Color"), look.Node.Id, look.In("Colour"), "value");
            graph.Wire(graph.Add("ImageParticleParam", SnowLight, ("parameterName", "string", SnowLight), ("parameterWidth", "int", 2)), look.Node.Id, look.In("Light direction"), "value");
        });
        var flake = FireMaterial(root, "Flake material", SnowFlakeMaterial());
        root.Wire(noise, flake, "texture0", "value");
        SnowFall(root, near, new("Near flakes", 256, 26, 4.5, 1.6, -5.6, .16, .5, [.90, .95, 1, .9], false) { Crystals = true });
        SnowFall(root, flake, new("Snow", 2048, 220, 9, 5, 0, .092, .45, [.88, .93, 1, .8], true));
        SnowFall(root, flake, new("Far snow", 8192, 520, 18, 5, 12, .085, .3, [.62, .70, .85, .42], false));

        root.Block("Haze", "One wide, soft sprite stands far away, over the edge where the white ground ends and the sky begins.\n遠くに立つ、横に長くて柔らかいスプライト 1 枚です。白い地面と空の境目を隠します。");
        var haze = new FireStage(update: false);
        haze.Set("position", haze.G.AtEmitter(haze.G.Add("FloatX3", "Far away", ("value", "vector3", new[] { 0, 0d, 36 }))), "value");
        haze.Init((600, 600), [170, 14], 0, [.45, .56, .70, 1]);
        FireSystem(root, "Haze", 1, CloudBurst(1), haze, new FireStage(update: true), FireMaterial(root, "Haze material", SnowHazeMaterial()));

        root.Block("Lying flakes", "Event Points hold the place where a flake came down. There one lies flat, gets smaller and fades: it melts.\n" +
            "雪が落ちた場所は Event Points に入ります。そこに平らな雪が残り、小さくなりながら消えて、溶けます。");
        var spawn = new FireStage(update: false);
        // Across from the event, the height from the effect's ground: a flake that moves in long steps is seen a little above it.
        var fell = spawn.G.Add("BreakVector3", "Where it fell"); spawn.G.Wire(AtEvent(spawn.G, SnowHits, 1), fell, "a", "Position");
        var floor = spawn.G.Add("BreakVector3", "Height of the ground"); spawn.G.Wire(spawn.G.AtEmitter(spawn.G.Add("FloatX3", "Just above the ground", ("value", "vector3", new[] { 0, .012, 0 }))), floor, "a", "value");
        var place = spawn.G.Add("ComposeVector3", "On the ground there");
        spawn.G.Wire(fell, place, "x", "x"); spawn.G.Wire(floor, place, "y", "y"); spawn.G.Wire(fell, place, "z", "z");
        spawn.Set("position", place, "value");
        spawn.Init((9, 14), [.18, .18], .45, [.88, .93, 1, .85]);
        var update = new FireStage(update: true);
        update.Size([.18, .18], .45, 1, .6);
        update.Colour([.88, .93, 1, 1], [.45, .55, .72, 1], [(0, .95), (.7, .9), (1, 0)]);
        FireSystem(root, "Lying flakes", 4096, Emission(0, SnowHits, 1), spawn, update, flake, drawn: OnTheGround());
        Events(root, "Snow", SnowHits);
        // The ground is white at once. Few steps a second: slow flakes need no more, and all steps run in the first frame.
        return root.Graph with { AutoDestroyWhenIdle = false, WarmupTime = 16, WarmupFps = 5 };
    }

    private static void SnowFall(Builder root, Guid material, SnowLayer layer)
    {
        var spawn = new FireStage(update: false);
        spawn.Set("position", spawn.G.Emit(layer.Name + " area", layer.Name + " area", "Box", [layer.Wide, .3, layer.Deep], [-1.6, SnowFrom, layer.Away], follow: true), "position");
        spawn.Set("velocity", spawn.G.Add("RandomVector3", "Slow fall", ("sampleIndex", "float", 3d), ("min", "vector3", new[] { -.1, -1.25, -.1 }), ("max", "vector3", new[] { .1, -.8, .1 })), "value");
        spawn.Init(layer.Lands ? (12, 12) : (6, 8), [layer.Large, layer.Large], .75, layer.Colour);
        var update = new FireStage(update: true);
        var g = update.G;
        Guid Wave(string name, Guid turns, string? port = "value", string kind = "Sin") { var wave = g.Add(kind, name); g.Wire(turns, wave, "a", port); return wave; }
        Guid Turns(string name, double sample, double slow, double fast)
        {
            var angle = g.Add("Mad", name);
            g.Wire(update.In, angle, "a", "age"); g.Wire(update.Random(name + ": own pace", sample, slow, fast), angle, "b", "value"); g.Wire(update.Random(name + ": own start", sample + 1, 0, 6.283), angle, "c", "value");
            return angle;
        }
        g.Block("Sway", "Each flake swings to the side and to the front at its own pace.\nひとつずつ、自分の速さで左右と前後に揺れます。");
        var sway = g.Add("ComposeVector3", "Sway", ("y", "float", 0d));
        var (aside, forward) = (g.Add("Multiply", "To the side", ("b", "float", layer.Sway)), g.Add("Multiply", "To the front", ("b", "float", layer.Sway * .7)));
        g.Wire(Wave("Swings aside", Turns("Aside", 11, 1.1, 2.4)), aside, "a", "value"); g.Wire(Wave("Swings to the front", Turns("Front", 13, .9, 2.0)), forward, "a", "value");
        g.Wire(aside, sway, "x"); g.Wire(forward, sway, "z");
        g.Block("Gusts", "The same slow wind for all flakes. It never stops quite and never turns round.\nすべての雪に同じ、ゆっくりした風です。止まらず、逆にも吹きません。");
        var slow = g.Add("Multiply", "Slowly", ("b", "float", .8)); g.Wire(g.Add("Time", "Time"), slow, "a");
        var strength = g.Add("Mad", "Wind now", ("b", "float", .28), ("c", "float", .42)); g.Wire(Wave("Comes and goes", slow, null), strength, "a", "value");
        var wind = g.Add("ComposeVector3", "Along X", ("y", "float", 0d), ("z", "float", 0d)); g.Wire(strength, wind, "x", "value");
        g.Block("Fall", "Its own fall, with the sway and the wind.\n自分の落ちる速さに、揺れと風を足します。");
        var together = update.Sum(sway, "value", wind, "value");
        var now = update.Sum(update.In, "velocity", together, null);
        var step = g.Add("CpuParticleIntegrateMotion", "Move", ("acceleration", "vector3", new[] { 0d, 0, 0 }));
        g.Wire(update.In, step, "position", "position"); g.Wire(now, step, "velocity"); g.Wire(update.In, step, "delta", "stepDelta");
        (Guid Node, string Position, string Velocity) motion = (step, "position", "velocity");
        if (layer.Lands) EndsOnTheGround(update, ref motion);
        update.Set("position", motion.Node, motion.Position); // the velocity stays its own fall
        g.Block("Turn", "It turns in the picture, and gets narrow when it turns its edge to us.\n画面の中で回り、横を向くと細くなります。");
        var angle = Turns("Turn", 15, -1.6, 1.6);
        update.Set("rotation", angle, "value");
        if (layer.Crystals)
        {
            g.Block("Light", "The light comes from above left, however the flake is turned. So its direction turns the other way for the material.\n光は、雪がどう回っても左上から来ます。そのため、マテリアルに渡す向きを逆に回します。");
            var from = g.Add("Subtract", "Against the turn", ("a", "float", 2.2)); g.Wire(angle, from, "b", "value");
            var light = g.Add("ComposeVector2", SnowLight); g.Wire(Wave("Across", from, null, "Cos"), light, "x", "value"); g.Wire(Wave("Up", from, null), light, "y", "value");
            var tell = g.Add("CpuParticleSetMaterial", "Tell the material", ("parameterName", "string", SnowLight), ("type", "string", "FloatX2"));
            g.Wire(update.Out, tell, "signal", "then"); g.Wire(light, tell, "value", "value");
            g.Block("Turn");
        }
        var narrow = g.Add("Mad", "How wide", ("b", "float", .3), ("c", "float", .7)); g.Wire(Wave("Turns its edge to us", Turns("Tumble", 17, 1.5, 3.5)), narrow, "a", "value");
        var sized = g.Module(CpuParticleModuleLibrary.SizeOverLifeId, null, ("Size", new[] { layer.Large, layer.Large }), ("Size Random", .75), ("Start Scale", 1d), ("End Scale", 1d));
        var shape = g.Add("ComposeVector2", "Narrower", ("y", "float", 1d)); g.Wire(narrow, shape, "x", "value");
        var size = g.Add("MultiplyVector2", "Size now"); g.Wire(sized.Node.Id, size, "a", sized.Out("Size")); g.Wire(shape, size, "b", "value");
        update.Set("size", size, null);
        FireSystem(root, layer.Name, layer.Capacity, ParticleEmission.Create(Guid.NewGuid(), layer.Rate, 0).ChildGraph!, spawn, update, material);
    }

    // Collide Plane, then Emit Event and Life 0.
    private static void EndsOnTheGround(FireStage update, ref (Guid Node, string Position, string Velocity) motion)
    {
        update.G.Block("Hit the ground", "Collide Plane says when. Then Emit Event keeps the place, and Life 0 ends the particle.\nCollide Plane が当たった時を教えます。Emit Event が場所を残し、Life 0 で粒を消します。");
        var ground = CollideHit(update, ref motion, "CollidePlane", "Ground", 0, 0, 0, ("normal", "vector3", Ground));
        var touched = update.G.Add("Compare", "Hit the ground?", ("operation", "enum:e9778c40-209b-4ce8-918d-35c000000010", 5), ("mode", "enum:e9778c40-209b-4ce8-918d-35c000000011", 1));
        update.G.Wire(ground, touched, "a", "hit");
        update.G.Wire(update.G.Add("Float", "Half", ("value", "float", .5)), touched, "b");
        var hit = update.G.Add("CpuParticleEmitEvent", "Emit Event");
        update.G.Wire(touched, hit, "signal", "event");
        update.G.Wire(hit, update.G.Add("CpuParticleSetLife", "Life 0", ("value", "float", 0d)), "signal", "then");
    }

    private static ProceduralRecipe SnowHazeMaterial()
    {
        var steps = new PictureSteps(0x66);
        return steps.Material(RainTinted(steps, steps.Curve("Soft on all sides", steps.Add(5, "From the middle", [0], [.5f, .5f, 2]), (0, 1), (.25, .9), (.6, .3), (1, 0))), "alpha");
    }

    private static ProceduralRecipe SnowCoverMaterial()
    {
        var steps = new PictureSteps(0x65);
        var drifts = steps.Texture("Drifts", steps.Add(3, "Nine times across", [0], [9, 9]));
        var out1 = steps.Add(5, "From the middle", [0], [.5f, .5f, 2]);
        var thick = steps.Add(18, "Thick here, thin there", [steps.Lines("Never bare", drifts, false, (0, .66), (1, 1)), steps.Curve("Soft rim", out1, (0, 1), (.7, 1), (1, 0))]);
        var far = steps.Ramp("Far away: the colour of the haze", out1, [(.12f, 1, 1, 1, 1), (.5f, .64f, .73f, .79f, 1)], "linear");
        return steps.Material(steps.Add(29, "The colour, in this thickness", [far, thick]), "alpha");
    }

    // A small clump, not a round dot: the rim is eaten by a noise, at a place of its own for each flake.
    private static ProceduralRecipe SnowFlakeMaterial()
    {
        var steps = new PictureSteps(0x64);
        var place = steps.Add(3, "A part of the noise", [steps.Add(16, "Own place in the noise", [0, steps.Add(36, "Particle Seed", [])], [9, .5f])], [.22f, .22f]);
        var body = steps.Curve("Full in the middle", steps.Add(5, "From the middle", [0], [.5f, .5f, 2]), (0, 1.2), (.5, .72), (1, -.15));
        var clump = steps.Add(19, "Eaten by the noise", [body, steps.Add(18, "Not too much", [steps.Texture("Noise", place), steps.Add(1, "Part", [], [.6f, .6f, .6f, .6f])])]);
        return steps.Material(RainTinted(steps, steps.Curve("Soft edge", clump, (0, 0), (.25, .18), (.6, .62), (1, 1))), "alpha");
    }
}
