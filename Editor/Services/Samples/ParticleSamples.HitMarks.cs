using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;

namespace LiberaFx.Services.Samples;

// Hit marks for a game (#354). All follow one clock, in seconds after the hit:
//   0     a small white core, and at once light on everything around
//   .05   the brightest and nearly the largest moment: uneven spikes, not a ball
//   .1    the middle is empty; what is left is outside, in the element's colour
//   .2    the body is gone: it gets thin and torn, it does not fade
//   .5    the last sparks
// A size is an F-Curve over the age in seconds; a colour is the Color over Life module.
public static partial class ParticleSamples
{
    public const string HitMarkName = "HitMarkBasic", HitMarkFireName = "HitMarkFire", HitMarkCriticalName = "HitMarkCritical";

    private static GraphSnapshot HitMark()
    {
        var root = new Builder();
        double[] white = [6, 5, 3.6, 1], orange = [3, .72, .08, 1], red = [1.3, .07, .02, 1];
        HitGlow(root, .17, 5.2, [1, .1, .03, 1]);
        HitCore(root, .13, 1.9, white, orange);
        HitSpikes(root, 10, .24, 9.4, orange, red);
        HitSparks(root, "Sparks", 16, (12, 30), (.2, .55), .75, .2, [6, 2.6, .7, 1], red, FireMaterial(root, "Spark material", StreakFireMaterial), gravity: -5);
        root.Comment("HitMarkBasic · a plain hit, the base of the other kinds (one shot, 0.5 s)\n" +
            "The clock of a hit mark: at 0 s a small white core and light on everything around. At 0.05 s it is brightest and nearly at its largest, with spikes of uneven length. At 0.1 s the middle is empty. At 0.2 s the body is gone: it gets thin, it does not fade. Only sparks last longer.\n" +
            "Another element: change the colours in Color over Life of each system. Keep white in the core only.\n" +
            "基本のヒットマークです（1 回だけ、0.5 秒）。0 秒で小さく白い芯と、まわりを照らす光。0.05 秒で一番明るく、ほぼ一番大きく、長さのそろわないトゲが出ます。0.1 秒で真ん中が空きます。0.2 秒で本体は終わり、薄くなるのではなく細くなって消えます。残るのは火花だけです。\n" +
            "別の属性にするには、各システムの Color over Life の色を変えます。白は芯だけに残します。");
        return root.Graph;
    }

    // Fire that is torn to pieces, and the black smoke behind it that stays.
    private static GraphSnapshot HitMarkFire()
    {
        var root = new Builder();
        double[] white = [6, 5, 3.4, 1], yellow = [6, 2.6, .5, 1], red = [1.6, .1, .02, 1];
        var flame = FireMaterial(root, "Flame material", HitFlameMaterial);

        HitTufts(root, "Black smoke", 6, (4, 9), (.6, .95), FireMaterial(root, "Smoke material", HitSmokeMaterial),
            [(0, 0), (.06, .8), (.2, 3), (.9, 3.9)], drag: 4.5, rise: .8, [(0, 1), (1, 1)]);
        HitGlow(root, .26, 7.6, [1.2, .12, .03, 1]);
        HitTufts(root, "Fire ball", 2, (0, 1), (.17, .2), flame, [(0, 1.6), (.05, 4.4), (.2, 5.4)], drag: 0, rise: 0, [(0, 1.6), (.4, 1), (1, .7)]);
        HitTufts(root, "Flames", 11, (22, 32), (.2, .3), flame, [(0, .7), (.08, 2.6), (.3, 3.1)], drag: 9, rise: 0, [(0, 1.5), (.4, 1), (1, .6)]);
        HitCore(root, .17, 2, white, yellow);
        var spark = FireMaterial(root, "Spark material", StreakFireMaterial);
        HitSparks(root, "Fast streaks", 14, (24, 40), (.1, .2), .6, .2, yellow, red, spark, gravity: 0);
        HitSparks(root, "Embers", 22, (6, 22), (.3, .85), .55, .03, yellow, red, spark, gravity: .8, wander: true);
        root.Comment("HitMarkFire · fire that is torn to pieces, and black smoke (one shot, 0.9 s)\n" +
            "The same clock as HitMarkBasic. Flames fly out, brake hard, and a noise eats them. Each reads the noise at its own place, so no two look alike. At 0.25 s they are gone. Black smoke, alpha-blended, waits behind the fire and is what remains.\n" +
            "The colours of the fire are in the Colour Ramp of the Flame material: red where little is left, yellow where much is.\n" +
            "HitMarkBasic と同じ時間の配分です。炎は飛び出して急に止まり、ノイズに食われてちぎれます。粒ごとにノイズの別の場所を読むので、同じ形になりません。0.25 秒で終わります。後ろの黒煙（アルファ合成）が余韻として残ります。\n" +
            "炎の色は Flame material の Colour Ramp にあります。残りが少ない所は赤、多い所は黄色です。");
        return root.Graph;
    }

    // A critical hit: a broken ring and a long cross of light that stay a moment longer than the flash.
    private static GraphSnapshot HitMarkCritical()
    {
        var root = new Builder();
        double[] white = [6, 5, 3.6, 1], gold = [3.2, 1.6, .5, 1], brown = [1.2, .4, .08, 1];
        HitGlow(root, .36, 6.2, [.75, .38, .15, 1]);
        HitCore(root, .13, 2.6, white, gold);
        HitSpikes(root, 14, .15, 6, gold, brown);
        HitFigure(root, "Ring", .36, [(0, .8), (.05, 3.7), (.36, 4.2)], turn: .4, [(0, 1.4), (.3, 1), (1, .8)], gold, gold,
            FireMaterial(root, "Ring material", HitRingMaterial));
        HitFigure(root, "Cross", .36, [(0, 1.5), (.045, 7.4), (.24, 6.4), (.36, 0)], turn: .5, [(0, 1), (.6, 1), (1, .8)], white, gold,
            FireMaterial(root, "Cross material", HitCrossMaterial));
        HitSparks(root, "Sparks", 18, (12, 28), (.2, .5), .7, .12, white, brown, FireMaterial(root, "Spark material", StreakFireMaterial), gravity: -6);
        root.Comment("HitMarkCritical · a ring and a cross of light (one shot, 0.5 s)\n" +
            "The same clock as HitMarkBasic, but two things stay until 0.35 s so that the eye catches them: a thin ring, broken from the start, and a long cross that turns a little and shortens to nothing. For critical hits and parries.\n" +
            "HitMarkBasic と同じ時間の配分ですが、目に残るように 2 つだけ 0.35 秒まで残します。最初からちぎれた細い輪と、少し回りながら短くなって消える長い十字の光です。会心の一撃や受け流しに向いています。");
        return root.Graph;
    }

    // The light of the hit: a wide soft ball, there from the first frame, in the element's colour.
    private static void HitGlow(Builder root, double seconds, double size, double[] colour) =>
        HitFigure(root, "Glow ball", seconds, [(0, size * .85), (.05, size), (seconds, size * .8)], 0, [(0, 1.4), (.15, 1), (.5, .2), (1, 0)],
            colour, colour, FireMaterial(root, "Soft light material", SoftMaterial));

    private static void HitCore(Builder root, double seconds, double size, double[] from, double[] to) =>
        HitFigure(root, "Core", seconds, [(0, size * .7), (.03, size), (seconds * .6, size * .8), (seconds, 0)], 0, [(0, 1), (1, 1)],
            from, to, FireMaterial(root, "Core material", GlintMaterial));

    // One sprite at the hit.
    private static void HitFigure(Builder root, string name, double seconds, (double, double)[] size, double turn, (double, double)[] strength,
        double[] from, double[] to, Guid material)
    {
        var spawn = HitSpawn((seconds, seconds));
        if (turn > 0) spawn.Set("rotation", spawn.Random("Another angle each time", 8, -.6, .6), "value");
        var update = new FireStage(true);
        update.HitSize(size);
        update.HitColour(from, to, strength);
        if (turn > 0) update.HitTurn(turn);
        FireSystem(root, name, 4, HitBurst(1), spawn, update, material);
    }

    // Needles of light from the middle, drawn by the material on one sprite: each has its own length, width and place, and
    // another hit has others. The sprite is as large as the longest needle can be, and longer than high: so each hit has a direction.
    private static void HitSpikes(Builder root, int needles, double seconds, double size, double[] from, double[] to)
    {
        var spawn = HitSpawn((seconds, seconds));
        spawn.Set("rotation", spawn.Random("Any angle", 8, 0, 6.28), "value");
        var update = new FireStage(true);
        update.HitSize([(0, size * .5), (.04, size * .95), (seconds, size)], height: (.45, .7));
        update.HitColour(from, to, [(0, 1.5), (.35, 1.2), (1, .7)]);
        FireSystem(root, "Spikes", 4, HitBurst(1), spawn, update, FireMaterial(root, "Spike material", HitSpikeMaterial(needles)));
    }

    // Pieces that fly out, stop, and are eaten by their material.
    private static void HitTufts(Builder root, string name, int count, (double, double) speed, (double, double) life, Guid material,
        (double, double)[] size, double drag, double rise, (double, double)[] strength)
    {
        var spawn = HitSpawn(life, count, speed);
        spawn.Set("rotation", spawn.Random("Any angle", 8, 0, 6.28), "value");
        var update = new FireStage(true);
        update.HitMove(drag, rise);
        update.HitSize(size, own: (.75, 1.2));
        update.HitColour([1, 1, 1, 1], [1, 1, 1, 1], strength);
        FireSystem(root, name, 16, HitBurst(count), spawn, update, material);
    }

    // Fast, braked hard, long along their speed, thin at the end.
    private static void HitSparks(Builder root, string name, int count, (double, double) speed, (double, double) life, double size, double stretch,
        double[] from, double[] to, Guid material, double gravity, bool wander = false)
    {
        var spawn = HitSpawn(life, count, speed);
        var update = new FireStage(true);
        update.HitMove(drag: 8, gravity, wander);
        update.G.Block("Size", "Thinner to the end.\n終わりに向かって細くなります。");
        update.Size([size * .7, size], .5, 1, .15);
        update.HitColour(from, to, [(0, 1.5), (.3, 1), (1, .6)]);
        FireSystem(root, name, 32, HitBurst(count), spawn, update, material, stretch);
    }

    // One particle, or `count` of them thrown evenly in all directions.
    private static FireStage HitSpawn((double, double) life, int count = 0, (double Min, double Max) speed = default)
    {
        var spawn = new FireStage(false);
        Guid? thrown = null;
        if (count > 0) thrown = spawn.Scale(spawn.EvenDirection(spawn.G.Add("CpuParticleSpawnIndex", "Spawn Index"), count), null,
            spawn.Random("Speed", 4, speed.Min, speed.Max), "Thrown out");
        spawn.AtEmitter(null, thrown);
        spawn.Init(life, [1, 1], 0, [1, 1, 1, 1]);
        return spawn;
    }

    private static GraphSnapshot HitBurst(int count) => ParticleEmission.Create(Guid.NewGuid(), 0, count).ChildGraph!;

    private sealed partial class FireStage
    {
        // An F-Curve over the age in seconds; `own` gives each particle its own part of it.
        public void HitSize((double Second, double Value)[] keys, (double Min, double Max)? own = null, (double Min, double Max)? height = null)
        {
            G.Block("Size", "A curve over the age in seconds: large at once, then hardly larger.\n年齢（秒）のカーブです。すぐ大きくなり、その後はほとんど広がりません。");
            var curve = G.AddCurve("Size at this second", new FCurveSnapshot([.. keys.Select(key =>
                new FCurveKey(Guid.NewGuid(), Math.Round(key.Second, 4), Math.Round(key.Value, 3), 0, 0, CurveInterpolation.Linear))]));
            G.Wire(_input, curve, "time", "age");
            var (now, port) = (curve, (string?)null);
            if (own is { } part)
            {
                now = G.Add("Multiply", "Own size");
                G.Wire(curve, now, "a"); G.Wire(Random("Larger or smaller", 5, part.Min, part.Max), now, "b", "value");
            }
            var two = G.Add(height is null ? "ScalarToVector2" : "ComposeVector2", "Width and height");
            G.Wire(now, two, height is null ? "a" : "x", port);
            if (height is { } less)
            {
                var high = G.Add("Multiply", "Less high than long");
                G.Wire(now, high, "a", port); G.Wire(Random("How high", 9, less.Min, less.Max), high, "b", "value");
                G.Wire(high, two, "y");
            }
            Set("size", two, height is null ? null : "value");
        }

        public void HitColour(double[] from, double[] to, (double, double)[] strength)
        {
            G.Block("Colour", "From Start Color to End Color over the life. The Alpha Curve is the strength of the light.\n寿命に沿って Start Color から End Color へ変わります。Alpha Curve は光の強さです。");
            Colour(from, to, strength);
        }

        public void HitMove(double drag, double rise, bool wander = false)
        {
            G.Block("Motion", "Thrown out fast, then braked hard.\n速く飛び出し、急に止まります。");
            Move(drag, rise, wander ? (14, .8) : null);
        }

        public void HitTurn(double speed)
        {
            G.Block("Turn", "Turns a little while it is seen.\n見えている間に少し回ります。");
            var step = G.Add("Multiply", "Radians in this step", ("b", "float", speed));
            G.Wire(_input, step, "a", "stepDelta");
            var angle = G.Add("Add", "Angle now");
            G.Wire(_input, angle, "a", "rotation"); G.Wire(step, angle, "b");
            Set("rotation", angle, null);
        }
    }

    // The last operation gives the colour and the alpha.
    private static ProceduralRecipe HitRecipe(string blend, params ProceduralPixelOperation[] operations) =>
        ProceduralResourceSchema.Default("ProceduralMaterial") with
        {
            Operations = operations, OutputRegister = (uint)operations.Length, Blend = blend, DoubleSided = true
        };

    private static ProceduralPixelOperation HitRamp(string name, uint input, float from, float to, float lower, float upper) =>
        Pixel(27, input, 0, [from, from, from, from, to, to, to, to, lower, upper]) with { Name = name };

    private static ProceduralPixelOperation Called(string name, ProceduralPixelOperation operation) => operation with { Name = name };

    private static ProceduralPixelOperation FromMiddle(uint uv = 0) => Called("Distance from the middle", Pixel(5, uv, 0, [.5f, .5f, 2]));

    // Needles around the middle: Polar UV cut into one tile for each. A tile's random value gives its needle a length, with the width that
    // belongs to it, and moves it a little to one side. Life opens a hole from the middle, so that the points stay last. Sums instead of colour ramps: one sprite may not cost more than five simple ones.
    private static ProceduralRecipe HitSpikeMaterial(int needles) => Light(
    [
        Called("Around the middle", Pixel(ProceduralResourceSchema.PolarUvKind, 0, 0, [.5f, .5f, 1])), Pixel(36, 0, 0, []),
        Called("A tile for each needle", Pixel(ProceduralResourceSchema.TilesKind, 1, 2, [needles, 2])) with { Mode = TileCard.Bricks, Stretch = true },
        Called("A little to one side", Pixel(4, PixelSource.Of(3, TileCard.CellValue), 0, [.5f, 0, -.25f])),
        Called("Beside the needle", Pixel(17, PixelSource.Of(3, TileCard.CellUv), 4, [])),
        Called("Narrow", Pixel(3, 5, 0, [20 * MathF.PI / needles, 0, 0, 1, 0, .5f, 0])), Called("Longer beside the needle", Pixel(5, 6, 0, [.5f, 0, 2])),
        Called("From the middle to the point", Pixel(18, PixelSource.Of(1, 2), 7, [])), Called("Own length", Pixel(4, PixelSource.Of(3, TileCard.CellValue), 0, [-1.2f, 0, 2.2f])),
        Called("Of its own length", Pixel(18, 8, 9, [])), Called("Bright in the middle", Pixel(25, 10, 0, [])), Called("Needles", Pixel(26, 11, 0, [0, 1])),
        Pixel(33, 0, 0, []), Called("Hole grows", Pixel(4, 13, 0, [.8f, 0, -.31f])), Called("Outside the hole", Pixel(19, PixelSource.Of(1, 2), 14, [])),
        Called("Soft edge of the hole", Pixel(26, 15, 0, [0, .15f])), Called("Needles with a hole", Pixel(18, 12, 16, []))
    ]);

    // Fire and smoke: a noise, less what Life has eaten, less the rim of the sprite. A ramp over what is left gives colour and
    // alpha. Warp UV by the Particle Seed gives every particle its own place in the noise.
    private static ProceduralRecipe HitTorn(string blend, float eatenFrom, float eatenTo, float[] thin, float[] thick, float thickAt) => HitRecipe(blend,
        Pixel(36, 0, 0, []), Called("Own place in the noise", Pixel(16, 0, 1, [9, .5f])), Larger(2, .125f), Clouds(3, 16, 16, 4, .55f, 0, 0, 10), Greys(4, .25f),
        Pixel(33, 0, 0, []), HitRamp("Eaten by Life", 6, eatenFrom, eatenTo, 0, 1), Called("Noise less Life", Pixel(19, 5, 7, [])),
        FromMiddle(), HitRamp("Eaten at the rim", 9, 0, .8f, .25f, 1), Called("What is left", Pixel(19, 8, 10, [])),
        Called("Colour by what is left", Pixel(27, 11, 0, [.. thin, .. thick, 0, thickAt])));

    // A noise tiles: with a Scale of 2 it has four different corners, so it repeats and may be dark everywhere. A Scale of 16 made larger
    // has 256.
    private static ProceduralPixelOperation Larger(uint uv, float part) => Called("A part of a large noise", Pixel(3, uv, 0, [part, part]));

    private static readonly ProceduralRecipe HitFlameMaterial = HitTorn("alpha", .08f, .75f, [1.1f, .05f, .01f, 0], [1.7f, .8f, .1f, 1], .5f);
    private static readonly ProceduralRecipe HitSmokeMaterial = HitTorn("alpha", .2f, .7f, [.012f, .01f, .009f, 0], [.012f, .01f, .009f, .92f], .25f);

    // Life and a noise take parts of the ring away; some are missing from the start.
    private static readonly ProceduralRecipe HitRingMaterial = Light(
    [
        Pixel(6, 0, 0, [.5f, .5f, .43f, .002f, .016f]), Pixel(36, 0, 0, []), Called("Own place in the noise", Pixel(16, 0, 2, [9, .5f])), Larger(3, .15f),
        Clouds(4, 16, 16, 1, .5f, 0, 0, 10) with { Mode = NoiseCard.Value }, Pixel(33, 0, 0, []), HitRamp("Taken by Life", 6, .28f, .95f, .1f, 1),
        Called("What is left", Pixel(19, 5, 7, [])), Called("Soft ends", Pixel(26, 8, 0, [0, .14f])), Called("Broken ring", Pixel(18, 1, 9, []))
    ]);

    // Two needles across each other.
    private static readonly ProceduralRecipe HitCrossMaterial = Light(
    [
        Called("Narrow, upright", Pixel(3, 0, 0, [30, 1, 0, 0, 0, .5f, .5f])), FromMiddle(1), Called("Narrow, across", Pixel(3, 0, 0, [1.2f, 34, 0, 0, 0, .5f, .5f])), FromMiddle(3),
        Called("The nearer needle", Pixel(20, 2, 4, [])), HitRamp("Cross", 5, 1, 0, 0, 1)
    ]);
}
