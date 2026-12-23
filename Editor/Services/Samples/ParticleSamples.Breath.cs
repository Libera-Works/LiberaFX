using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;

namespace LiberaFx.Services.Samples;

// #357 FireBreath (docs/site/breath-and-lightning.md): a stream along the emitter's forward axis, for as long as the game wants. Finish ends it: nothing new leaves the mouth
// and the last flames burn out. All flames read one noise that is drawn once; each particle takes its own place in it, and its age eats it.
public static partial class ParticleSamples
{
    public const string FireBreathName = "FireBreath";

    private static GraphSnapshot FireBreath()
    {
        var root = new Builder();
        var noise = root.AddProcedural("ProceduralTexture", "Flame noise", BreathNoise(false));
        Guid Material(string name, ProceduralRecipe recipe)
        {
            var material = root.AddProcedural("ProceduralMaterial", name, recipe);
            root.Wire(noise, material, "texture0", "value");
            return material;
        }
        var flame = Material("Flame material", BreathFlame());
        double[] one = [1, 1, 1, 1];

        // Behind: black smoke that leaves the end of the stream.
        Stream(root, "Smoke", 26, (8, 11), 1.1, (.9, 1.5), [(0, 0), (.45, .5), (.7, 2), (1.5, 3.4)], one, one, [(0, 0), (.35, .1), (.6, .55), (1, 0)],
            Material("Smoke material", BreathSmoke()), drag: 1.7, rise: 2.4);
        Stream(root, "Light", 14, (6, 9), .3, (.5, .7), [(0, 1.2), (.7, 5)], [.8, .16, .03, 1], [.6, .06, .01, 1], [(0, 0), (.2, .22), (1, 0)],
            FireMaterial(root, "Soft light material", SoftMaterial), drag: 1, rise: 1);
        // The body: thrown out fast, braked, larger and torn to the end.
        Stream(root, "Flames", 80, (11, 16), 1.5, (.4, .75), [(0, .22), (.12, .55), (.3, 1.3), (.75, 2.6)], one, one,
            [(0, 1), (1, 1)], flame, drag: 1.7, rise: 3, stretch: .13);
        // The hot jet out of the mouth.
        Stream(root, "Jet", 70, (15, 18), .45, (.16, .3), [(0, .2), (.3, .62)], [1.9, 2.1, 2.6, 1], one, [(0, 1), (1, 1)], flame, drag: .5, rise: 0, stretch: .1);
        Sparks(root);
        root.Comment("FireBreath · a stream of fire along the emitter's +Z axis (#357)\n" +
            "It burns until the game calls Finish; then the last flames burn out. All flames read one picture, Flame noise: each at a place of its own, and its age eats it away. In Flame material, change Colours first. Eaten by age says how long a flame stays whole. The speed and the width of the stream are in Out of the mouth.\n" +
            "ゲームが Finish を呼ぶまで燃え続け、そのあと残った炎が燃え尽きます。すべての炎が 1 枚の絵 Flame noise を読みます。場所は粒子ごとに違い、年齢とともに削られていきます。まず Flame material の Colours を変えてみてください。Eaten by age は炎が形を保つ長さです。勢いと広がりは Out of the mouth で決まります。");
        return root.Graph with { AutoDestroyWhenIdle = false };
    }

    // Particles that leave the mouth in a narrow cone. Sizes are over the age in seconds.
    private static void Stream(Builder root, string name, double rate, (double Min, double Max) speed, double spread, (double, double) life,
        (double, double)[] size, double[] from, double[] to, (double, double)[] strength, Guid material, double drag, double rise, double stretch = 0)
    {
        var spawn = new FireStage(false);
        spawn.AtEmitter(null, spawn.G.Add("RandomVector3", "Out of the mouth", ("sampleIndex", "float", 3d),
            ("min", "vector3", new[] { -spread, -spread, speed.Min }), ("max", "vector3", new[] { spread, spread, speed.Max })));
        spawn.Init(life, [1, 1], 0, [1, 1, 1, 1]);
        if (stretch == 0) spawn.Set("rotation", spawn.Random("Any angle", 8, 0, 6.28), "value");
        var update = new FireStage(true);
        update.Move(drag, rise);
        update.HitSize(size, own: (.75, 1.2));
        update.HitColour(from, to, strength);
        FireSystem(root, name, 256, ParticleEmission.Create(Guid.NewGuid(), rate, 0).ChildGraph!, spawn, update, material, stretch);
    }

    private static void Sparks(Builder root)
    {
        var spawn = new FireStage(false);
        spawn.AtEmitter(null, spawn.G.Add("RandomVector3", "Out of the mouth", ("sampleIndex", "float", 3d),
            ("min", "vector3", new[] { -2.2, -1.6, 7 }), ("max", "vector3", new[] { 2.2, 2.6, 17 })));
        spawn.Init((.5, 1.3), [1, 1], 0, [1, 1, 1, 1]);
        var update = new FireStage(true);
        update.HitMove(1.6, 1.2, wander: true);
        update.Size([.07, .09], .5, 1, .1);
        update.HitColour([6, 2.4, .5, 1], [2, .2, .02, 1], [(0, 1), (1, 1)]);
        FireSystem(root, "Embers", 256, ParticleEmission.Create(Guid.NewGuid(), 60, 0).ChildGraph!, spawn, update,
            FireMaterial(root, "Ember material", StreakFireMaterial), .03);
    }

    // Drawn once: nothing in it changes.
    private static ProceduralRecipe BreathNoise(bool toon)
    {
        var steps = new PictureSteps(5);
        var clouds = steps.Noise("Clouds", "fbm", 0, 8, 8, 11, toon ? 2 : 5, .55f);
        return steps.Result(steps.Lines("More contrast", clouds, false, (0, 0), (.22, 0), (.78, 1), (1, 1)), toon ? 256 : 512);
    }

    // What is left of a flame: the noise at a place of its own, less what its age has eaten, less the rim of the sprite.
    private static uint Left(PictureSteps steps, float across, float along, (double, double)[] eaten, (double, double)[] rim)
    {
        var place = steps.Add(3, "A part of the noise", [steps.Add(16, "Own place in the noise", [0, steps.Add(36, "Particle Seed", [])], [9, .5f])], [across, along]);
        var worn = steps.Add(19, "Less its age", [steps.Texture("Noise", place), steps.Lines("Eaten by age", steps.Add(33, "Particle Normalized Age", []), false, eaten)]);
        return steps.Add(19, "What is left", [worn, steps.Curve("Eaten at the rim", steps.Add(5, "Distance from the middle", [0], [.5f, .5f, 2]), rim)]);
    }

    // No hard line where a sprite meets the ground or a wall.
    private static ProceduralRecipe Softly(PictureSteps steps, uint colours, float over = .5f) =>
        steps.Material(steps.Add(29, "Soft where it meets the scene", [colours, steps.Add(ProceduralResourceSchema.DepthFadeKind, "Distance to the scene", [], [over])]), "alpha");

    private static ProceduralRecipe BreathFlame()
    {
        var steps = new PictureSteps(6);
        var left = Left(steps, .42f, .13f, [(0, -.35), (.2, -.12), (.5, .12), (1, .8)], [(0, -.25), (.35, -.05), (.65, .3), (.88, 1), (1, 1.5)]);
        return Softly(steps, steps.Ramp("Colours", left, [(0, 1f, .09f, .006f, 0), (.2f, 1.1f, .15f, .01f, .35f), (.45f, 1.25f, .28f, .018f, .85f), (.72f, 1.5f, .62f, .07f, 1), (1, 1.7f, 1.2f, .45f, 1)], "smooth"));
    }

    private static ProceduralRecipe BreathSmoke()
    {
        var steps = new PictureSteps(8);
        var left = Left(steps, .22f, .22f, [(0, 0), (.5, .1), (1, .7)], [(0, 0), (.4, .1), (1, 1)]);
        return Softly(steps, steps.Ramp("Colours", left, [(0, .012f, .010f, .009f, 0), (.35f, .016f, .013f, .012f, .85f), (1, .03f, .022f, .018f, .95f)], "smooth"));
    }
}
