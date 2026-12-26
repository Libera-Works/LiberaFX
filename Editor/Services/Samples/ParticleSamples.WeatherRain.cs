using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;

namespace LiberaFx.Services.Samples;

// #163 Rain by itself. Three depths of the same drop: near ones are few, wide and faint, as a lens
// sees them; the middle ones hit the ground and make rings and droplets there; far ones are many and thin. Mist lies over the ground.
public static partial class ParticleSamples
{
    public const string WeatherRainName = "WeatherRain";
    private const string RainHits = "Drops on the ground";
    private const double RainFrom = 8, RainSpeed = 10, RainWind = 1.3; // metres; metres per second

    private sealed record RainLayer(string Name, int Capacity, double Rate, double Wide, double Deep, double Away, double Thick, double Stretch, double[] Colour, bool Hits);

    private static GraphSnapshot WeatherRain()
    {
        var root = new Builder();
        root.Block("Rain", "The same drop three times. Near: few, wide and faint. Middle: they hit the ground. Far: many and thin. The camera looks along +Z from about 9 m in front of the middle.\n" +
            "同じ雨粒を 3 つの奥行きで出します。手前は少なく、太く、薄い。中ほどは地面に当たる。奥は多くて細い。");
        root.Add("OwnerMatrix", "Owner Matrix"); // where the game puts the effect
        var drop = FireMaterial(root, "Drop material", RainDropMaterial());
        RainFall(root, drop, new("Near drops", 128, 45, 5.5, 1.6, -5.6, .018, 1.2, [.60, .70, .85, .10], false));
        RainFall(root, drop, new("Rain", 2048, 900, 9, 5, 0, .011, 1.0, [.62, .74, .92, .34], true));
        RainFall(root, drop, new("Far rain", 4096, 2200, 17, 5, 11, .016, 1.2, [.50, .62, .80, .20], false));

        root.Block("Where a drop hits", "Event Points hold the place of every hit. Each one gives a ring that lies on the ground, and three droplets.\n" +
            "雨粒が当たった場所は Event Points に入ります。1 か所ごとに、地面に広がる輪 1 つと、はねる粒 3 つが出ます。");
        RainRings(root);
        RainDroplets(root, drop);

        root.Block("Mist", "A few very large, very thin sprites that drift with the wind.\n大きくてとても薄いスプライトが、風に流れます。");
        RainMist(root);
        Events(root, "Rain", RainHits);
        return root.Graph with { AutoDestroyWhenIdle = false, WarmupTime = 2 };
    }

    private static void RainFall(Builder root, Guid material, RainLayer layer)
    {
        var spawn = new FireStage(update: false);
        spawn.G.Block("Where and how fast", "Anywhere in a flat box high above. Every drop has nearly the same wind, so all streaks slant the same way.\n高い所の平たい箱のどこかから。風はほぼ同じなので、筋は同じ向きに傾きます。");
        // They drift with the wind on their way down, so they start that much further to the left.
        spawn.Set("position", spawn.G.Emit(layer.Name + " area", layer.Name + " area", "Box", [layer.Wide, .4, layer.Deep], [-RainWind * RainFrom / RainSpeed / 2, RainFrom, layer.Away], follow: true), "position");
        spawn.Set("velocity", spawn.G.Add("RandomVector3", "Fall and wind", ("sampleIndex", "float", 3d),
            ("min", "vector3", new[] { RainWind - .15, -RainSpeed - 1, -.15 }), ("max", "vector3", new[] { RainWind + .15, -RainSpeed + 1, .15 })), "value");
        // Only the middle layer asks for the ground. The others live as long as the way takes.
        spawn.Init(layer.Hits ? (1.5, 1.5) : (.72, .86), [layer.Thick, .05], .5, layer.Colour);
        var (update, motion) = Falling(0);
        if (layer.Hits) EndsOnTheGround(update, ref motion);
        Moved(update, motion);
        FireSystem(root, layer.Name, layer.Capacity, ParticleEmission.Create(Guid.NewGuid(), layer.Rate, 0).ChildGraph!, spawn, update, material, layer.Stretch);
    }

    private static void RainRings(Builder root)
    {
        var spawn = new FireStage(update: false);
        var place = spawn.G.Add("AddVector3", "Just above the ground", ("b", "vector3", new[] { 0, .01, 0 }));
        spawn.G.Wire(AtEvent(spawn.G, RainHits, 1), place, "a", "Position");
        spawn.Set("position", place, null);
        spawn.Init((.35, .6), [.05, .05], 0, [.55, .68, .85, .5]);
        var update = new FireStage(update: true);
        update.Size([.26, .26], .5, .1, 1);
        update.Colour([.55, .68, .85, 1], [.55, .68, .85, 1], [(0, .55), (.3, .3), (1, 0)]);
        FireSystem(root, "Rings", 1024, Emission(0, RainHits, 1), spawn, update, FireMaterial(root, "Ring material", RainRingMaterial()), drawn: OnTheGround());
    }

    private static void RainDroplets(Builder root, Guid material)
    {
        const int each = 3;
        var spawn = new FireStage(update: false);
        spawn.Set("position", AtEvent(spawn.G, RainHits, each), "Position");
        spawn.Set("velocity", spawn.G.Add("RandomVector3", "Up and out", ("sampleIndex", "float", 3d), ("min", "vector3", new[] { -.5, .7, -.6 }), ("max", "vector3", new[] { .8, 1.7, .6 })), "value");
        spawn.Init((.14, .3), [.018, .022], .5, [.70, .82, 1, .55]);
        var (update, motion) = Falling(-9.81);
        Moved(update, motion);
        FireSystem(root, "Droplets", 2048, Emission(0, RainHits, each), spawn, update, material, .6);
    }

    private static void RainMist(Builder root)
    {
        var spawn = new FireStage(update: false);
        spawn.Set("position", spawn.G.Emit("Mist area", "Mist area", "Box", [15, .5, 9], [-1.5, 1.1, 6], follow: true), "position");
        spawn.Set("velocity", spawn.G.Add("RandomVector3", "Drifts with the wind", ("sampleIndex", "float", 3d), ("min", "vector3", new[] { .35, -.02, 0 }), ("max", "vector3", new[] { .75, .03, 0 })), "value");
        spawn.Init((7, 10), [8, 2.3], .35, [1, 1, 1, 1]);
        var (update, motion) = Falling(0);
        Moved(update, motion);
        update.Colour([.42, .50, .62, 1], [.42, .50, .62, 1], [(0, 0), (.25, .15), (.7, .15), (1, 0)]);
        var material = FireMaterial(root, "Mist material", RainMistMaterial());
        root.Wire(root.AddProcedural("ProceduralTexture", "Mist noise", BreathNoise(false)), material, "texture0", "value");
        FireSystem(root, "Mist", 64, ParticleEmission.Create(Guid.NewGuid(), 3.5, 0).ChildGraph!, spawn, update, material);
    }

    // A streak: soft at its sides, thin at the top and brighter at its foot, where the drop is now.
    private static ProceduralRecipe RainDropMaterial()
    {
        var steps = new PictureSteps(0x61);
        var side = steps.Curve("Soft sides", steps.Add(4, "Across", [0], [1, 0, 0]), (0, 0), (.25, .35), (.5, 1), (.75, .35), (1, 0));
        var along = steps.Curve("Brighter at the foot", steps.Add(4, "Up", [0], [0, 1, 0]), (0, 0), (.12, .55), (.6, .75), (.88, 1), (1, 0));
        return steps.Material(RainTinted(steps, steps.Add(24, "Opacity 0 to 1", [steps.Add(18, "Streak", [side, along])])), "additive");
    }

    private static ProceduralRecipe RainRingMaterial()
    {
        var steps = new PictureSteps(0x62);
        var out1 = steps.Add(5, "From the middle", [0], [.5f, .5f, 2]);
        return steps.Material(RainTinted(steps, steps.Add(24, "Opacity 0 to 1", [steps.Curve("A ring, and a weak one inside", out1, (0, 0), (.42, 0), (.52, .22), (.62, .02), (.80, .1), (.90, 1), (1, 0))])), "additive");
    }

    // The noise without the rim of the sprite, and soft where it meets the ground.
    private static ProceduralRecipe RainMistMaterial()
    {
        var steps = new PictureSteps(0x63);
        var place = steps.Add(3, "A part of the noise", [steps.Add(16, "Own place in the noise", [0, steps.Add(36, "Particle Seed", [])], [9, .5f])], [.35f, .12f]);
        var rim = steps.Curve("Soft to the rim", steps.Add(5, "From the middle", [0], [.5f, .5f, 2]), (0, 1), (.35, .6), (.7, .15), (1, 0));
        var mist = steps.Add(18, "Mist", [steps.Curve("Soft patches, and gaps", steps.Texture("Noise", steps.Add(ProceduralResourceSchema.ScrollUvKind, "The patches move", [place], [1, 0, 60])), (0, 0), (.38, .02), (.6, .5), (.85, 1), (1, 1)), rim]);
        var soft = steps.Add(18, "Soft at the ground", [mist, steps.Add(ProceduralResourceSchema.DepthFadeKind, "Distance to the scene", [], [.9f])]);
        return steps.Material(RainTinted(steps, steps.Add(24, "Opacity 0 to 1", [soft])), "alpha");
    }

    // White, with this shape in the alpha. The colour and the alpha of the particle come on top by themselves.
    private static uint RainTinted(PictureSteps steps, uint shape) => steps.Add(29, "White, in this shape", [steps.Add(1, "White", [], [1, 1, 1, 1]), shape]);
}
