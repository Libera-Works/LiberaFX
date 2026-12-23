using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;

namespace LiberaFx.Services.Samples;

// #357 LightningStrike (docs/site/breath-and-lightning.md; the toon one is in ParticleSamples.LightningPainted.cs): one strike. The clock, in seconds:
//   0     a thin leader runs from the sky to the ground
//   .1    the strike: the bolt at its widest, light on everything, sparks
//   .14   and after: the bolt jumps to other shapes, each time weaker, but always ends in the same place
//   .5    the bolt is gone; the ground glows and smokes until 1.3
// The bolt is one sprite that reads two pictures, both drawn once: the way of the bolt, and its branches.
public static partial class ParticleSamples
{
    public const string LightningStrikeName = "LightningStrike", LightningStrikeToonName = "LightningStrikeToon", LightningStrikeInkName = "LightningStrikeInk";
    private const double Hit = .1;
    // The realistic bolt, in parts of its half second. At each flash other branches stand on the trunk, and the trunk moves a little.
    private static readonly double[] Flashes = [0, .4, .68];
    private const double NextTrunk = .03;

    // Each strike of a game is another one, and a replay of the game shows the same ones.
    private static GraphSnapshot LightningStrike(string name) =>
        (name == LightningStrikeName ? RealisticStrike() : PaintedStrike(outlined: name == LightningStrikeInkName)) with { Seed = new(SeedSource.Shared) };

    private static GraphSnapshot RealisticStrike()
    {
        var root = new Builder();
        var path = root.AddProcedural("ProceduralTexture", "Bolt path", BoltPath());
        var bolt = root.AddProcedural("ProceduralMaterial", "Bolt material", Bolt());
        root.Wire(path, bolt, "texture0", "value");
        root.Wire(root.AddProcedural("ProceduralTexture", "Branches", BoltBranches()), bolt, "texture1", "value");
        var soft = FireMaterial(root, "Soft light material", SoftMaterial);
        double[] white = [1.7, 1.9, 2.6, 1], blue = [.22, .38, 1.3, 1], violet = [.12, .1, .7, 1], one = [1, 1, 1, 1];

        // Smoke of the burnt ground, behind everything.
        var noise = Puffs(root);
        Placed(root, "Light in the sky", .5, [0, 5.4, 0], [(0, [5, 8]), (.09, [5, 9]), (Hit, [9, 13]), (.5, [8, 12])], blue, violet, [(0, 0), (.18, 0), (.2, .4), (.4, .16), (.5, .3), (.6, .08), (1, 0)], soft);
        // The ground is only as bright as the bolt that lights it.
        Placed(root, "Light on the ground", .75, [0, .1, 0], [(0, [0, 0]), (Hit - .01, [0, 0]), (Hit, [9, 9]), (.75, [7, 7])], blue, violet, [(0, 1), (.13, 1), (.19, .4), (.26, .8), (.4, .2), (.45, .4), (.6, .1), (1, 0)], GroundLight(root, noise), OnTheGround());
        Placed(root, "Bolt", .5, [0, 4.5, 0], [(0, [8, 9]), (.5, [8, 9])], one, one, [(0, 1), (1, 1)], bolt, Upright());
        // The flash sits on the point where the bolt ends. The ground cuts its lower half, so the same light also lies on the ground and goes on there.
        Placed(root, "Flash on the ground", .34, [0, .02, 0], [(0, [0, 0]), (Hit - .01, [0, 0]), (Hit, [3.4, 3.4]), (.16, [2.4, 2.4]), (.34, [0, 0])], white, blue, [(0, 1), (1, 1)], FireMaterial(root, "Core on the ground material", GlintMaterial), OnTheGround());
        Placed(root, "Flash", .34, [0, .03, 0], [(0, [0, 0]), (Hit - .01, [0, 0]), (Hit, [3.4, 3.4]), (.16, [2.4, 2.4]), (.34, [0, 0])], white, blue, [(0, 1), (1, 1)], FireMaterial(root, "Core material", GlintMaterial));
        StrikeSparks(root, false);
        root.Comment("LightningStrike · one strike from the sky, 9 m high, over after 1.3 s (#357)\n" +
            "The bolt hits the place of the effect after 0.1 s. It is one sprite: Bolt path has the bends, Bolt material draws the trunk along them and its light, which gets smoother the farther away it is, and Branches has four sets of drawn lines, measured once. Which branches takes another set at each flash, and Flicker is the strength. Change Colours in Bolt material first, or draw other branches.\n" +
            "0.1 秒後にエフェクトの位置へ落ちます。稲妻は 1 枚のスプライトです。Bolt path が曲がり方を持ち、Bolt material がそれに沿って幹と光を描きます。光は幹から離れるほどなめらかになります。Branches には線で描いた枝が 4 組あり、線までの距離を 1 度だけ計算します。Which branches は光るたびに別の組を選び、Flicker が明るさを決めます。まず Bolt material の Colours を変えるか、別の枝を描いてみてください。");
        return root.Graph;
    }

    // One sprite at a place, with a width and a height over the age in seconds.
    private static void Placed(Builder root, string name, double seconds, double[] place, (double Second, double[] Size)[] size, double[] from, double[] to,
        (double, double)[] strength, Guid material, GraphSnapshot? drawn = null)
    {
        var spawn = new FireStage(false);
        spawn.AtEmitter(spawn.G.Add("RandomVector3", "Its place", ("sampleIndex", "float", 3d), ("min", "vector3", place), ("max", "vector3", place)), null);
        spawn.Init((seconds, seconds), size[0].Size, 0, [1, 1, 1, 1]);
        var update = new FireStage(true);
        Guid Side(string side, int lane)
        {
            var curve = update.G.AddCurve(side + " at this second", new([.. size.Select(key => new FCurveKey(Guid.NewGuid(), key.Second, key.Size[lane], 0, 0, CurveInterpolation.Linear))]));
            update.G.Wire(update.In, curve, "time", "age");
            return curve;
        }
        var both = update.G.Add("ComposeVector2", "Width and height");
        update.G.Wire(Side("Width", 0), both, "x"); update.G.Wire(Side("Height", 1), both, "y");
        update.Set("size", both, "value");
        update.HitColour(from, to, strength);
        FireSystem(root, name, 4, HitBurst(1), spawn, update, material, drawn: drawn);
    }

    // Turns to the camera around the vertical axis only, so the foot of the bolt stays on its place when the camera looks down.
    private static GraphSnapshot Upright()
    {
        var sprite = GraphNodeDefinition.All.Single(item => item.TypeName == "CpuParticleSpriteDraw").Kind;
        var graph = RenderGraphPresets.Apply(sprite, null, RenderGraphPresets.ParticleFacing);
        return graph with { Nodes = [.. graph.Nodes.Select(node => node.Kind.Value != RenderGraphOrientationLowering.FacingKind ? node : node with
                { Name = "Upright", Parameters = [.. node.Parameters!.Where(value => value.Id != "mode"),
                    node.Parameters!.Single(value => value.Id == "mode") with { Value = System.Text.Json.JsonSerializer.SerializeToElement(RenderGraphOrientationLowering.Axis) }] })] };
    }

    // Lies flat on the ground.
    private static GraphSnapshot OnTheGround()
    {
        var sprite = GraphNodeDefinition.All.Single(item => item.TypeName == "CpuParticleSpriteDraw").Kind;
        var graph = RenderGraphPresets.Apply(sprite, null, RenderGraphPresets.CameraBillboard);
        var output = graph.Nodes.Single(node => node.Kind.Value == RenderGraphSchema.OutputKind);
        var turning = graph.Nodes.Where(node => node.Kind.Value is RenderGraphOrientationLowering.FacingKind or RenderGraphOrientationLowering.RollAxesKind).Select(node => node.Id).ToHashSet();
        var flat = new Builder();
        var right = flat.Add("FloatX3", "Along the ground", ("value", "vector3", new double[] { 1, 0, 0 }));
        var up = flat.Add("FloatX3", "Also along the ground", ("value", "vector3", new double[] { 0, 0, 1 }));
        return graph with
        {
            Nodes = [.. graph.Nodes.Where(node => !turning.Contains(node.Id)), .. flat.Graph.Nodes],
            Connections = [.. graph.Connections.Where(edge => !turning.Contains(edge.SourceNodeId) && !turning.Contains(edge.TargetNodeId)), new(right, output.Id, "right"), new(up, output.Id, "up")]
        };
    }

    // The same burst, some time after the start.
    private static GraphSnapshot Later(double count, double seconds)
    {
        var graph = HitBurst((int)count);
        var delay = GraphNodeDefinition.All.Single(item => item.TypeName == "Delay");
        var wait = new GraphNodeSnapshot(Guid.NewGuid(), delay.Kind, "Until the strike", 280, 460, delay.PortType, delay.PortCategory,
            Parameters: [new("seconds", "float", System.Text.Json.JsonSerializer.SerializeToElement(seconds))]);
        var start = graph.Nodes.Single(node => node.Kind.Value.Contains("EmissionStart") || GraphNodeDefinition.Find(node.Kind)?.TypeName == "EmissionStart").Id;
        var first = graph.Connections.Single(edge => edge.SourceNodeId == start);
        return graph with { Nodes = [.. graph.Nodes, wait], Connections = [.. graph.Connections.Where(edge => edge != first), first with { TargetNodeId = wait.Id, TargetPortId = "signal" }, first with { SourceNodeId = wait.Id, SourcePortId = "then" }] };
    }

    private static void StrikeSparks(Builder root, bool toon)
    {
        var spawn = new FireStage(false);
        spawn.AtEmitter(null, spawn.G.Add("RandomVector3", "Thrown up", ("sampleIndex", "float", 3d), ("min", "vector3", new double[] { -7, 1.5, -7 }), ("max", "vector3", new double[] { 7, 11, 7 })));
        spawn.Init((.3, .9), [1, 1], 0, [1, 1, 1, 1]);
        var update = new FireStage(true);
        update.HitMove(2.2, -14);
        update.Size(toon ? [.06, .08] : [.07, .09], .5, 1, .1);
        update.HitColour(toon ? [1.6, 1.5, 2, 1] : [4, 4.6, 7, 1], toon ? [.42, .3, 1, 1] : [.5, .5, 3, 1], [(0, 1), (1, 1)]);
        FireSystem(root, "Sparks", 64, Later(toon ? 14 : 32, toon ? PaintedHit : Hit), spawn, update, FireMaterial(root, "Spark material", StreakFireMaterial), toon ? .03 : .045);
    }

    // The strike lights the ground unevenly: the noise of the smoke moves the border of the light in and out and makes places darker.
    private static Guid GroundLight(Builder root, Guid noise)
    {
        var steps = new PictureSteps(4);
        var spots = steps.Lines("Dark and bright places", steps.Texture("Noise", steps.Add(3, "A part of the noise", [0], [.55f, .55f])), false, (0, .25), (.3, .2), (.5, .07), (.7, -.06), (1, -.1));
        var border = steps.Add(17, "Uneven border", [steps.Add(5, "Distance from the middle", [0], [.5f, .5f, 2]), spots]);
        var light = steps.Lines("Falls outwards", border, false, (0, 1), (.08, .7), (.2, .36), (.4, .13), (.65, .04), (1, 0));
        var inside = steps.Add(18, "Nothing at the rim of the sprite", [light, steps.Lines("Not over the rim", steps.Add(5, "Distance to the rim", [0], [.5f, .5f, 2]), false, (0, 1), (.6, 1), (1, 0))]);
        var material = root.AddProcedural("ProceduralMaterial", "Ground light material", steps.Material(steps.Add(29, "White, as bright as this", [steps.Add(1, "White", [], [1, 1, 1, 1]), inside]), "additive"));
        root.Wire(noise, material, "texture0", "value");
        return material;
    }

    private static Guid Puffs(Builder root)
    {
        var spawn = new FireStage(false);
        spawn.AtEmitter(null, spawn.G.Add("RandomVector3", "Low and wide", ("sampleIndex", "float", 3d), ("min", "vector3", new[] { -2.6, .5, -2.6 }), ("max", "vector3", new[] { 2.6, 1.5, 2.6 })));
        spawn.Init((.7, 1.2), [1, 1], 0, [1, 1, 1, 1]);
        spawn.Set("rotation", spawn.Random("Any angle", 8, 0, 6.28), "value");
        var update = new FireStage(true);
        update.HitMove(3, .6);
        update.HitSize([(0, .4), (.15, 1.5), (1.2, 2.3)], own: (.7, 1.2));
        update.HitColour([1, 1, 1, 1], [1, 1, 1, 1], [(0, 1), (1, 1)]);
        var noise = root.AddProcedural("ProceduralTexture", "Smoke noise", BreathNoise(false));
        var smoke = root.AddProcedural("ProceduralMaterial", "Smoke material", BurntSmoke());
        root.Wire(noise, smoke, "texture0", "value");
        FireSystem(root, "Smoke", 32, Later(9, Hit), spawn, update, smoke);
        return noise;
    }

    private static ProceduralRecipe BurntSmoke()
    {
        var steps = new PictureSteps(9);
        var left = Left(steps, .2f, .2f, [(0, -.1), (.4, .1), (1, .8)], [(0, 0), (.3, .15), (.6, .6), (.85, 1.1), (1, 1.6)]);
        var colours = steps.Ramp("Colours", left, [(0, .05f, .06f, .10f, 0), (.4f, .07f, .08f, .13f, .25f), (1, .12f, .13f, .2f, .55f)], "smooth");
        return Softly(steps, colours, 1.6f);
    }

    // Where the bolt runs: how far it stands beside the middle at each height, one bolt in every column. Another column is another shape.
    // Alpha is the whole way, red its middle bends and green its sharp kinks. The material takes red and green back with the distance.
    // Blue is how much nearer a leaning piece is than it looks from the side, as a part of the distance.
    private static ProceduralRecipe BoltPath()
    {
        var steps = new PictureSteps(10);
        var down = steps.Add(4, "Down", [0], [0, 1, 0]);
        var far = steps.Lines("How far", down, false, (0, .02), (.3, .1), (.5, .12), (.85, .07), (1, 0));
        var large = steps.Add(18, "Large bends", [steps.Lines("To both sides", steps.Noise("Calm noise", "fbm", 0, 8, 5, 5), false, (0, -.55), (.2, -.36), (.8, .36), (1, .55)), far]);
        var ground = steps.Lines("Fixed at the ground", down, false, (0, .5), (.12, 1), (.86, 1), (1, 0));
        var middle = steps.Add(18, "Middle bends", [steps.Lines("Middle bends to both sides", steps.Noise("Bends", "fbm", 0, 8, 11, 8), false, (0, -.04), (1, .04)), ground]);
        var smooth = steps.Add(17, "The smooth way", [large, middle]);
        // A noise that is folded at its middle has sharp corners there. They stand on the smooth way and are for the core only.
        uint Folded(string name, float up, uint seed, double size) =>
            steps.Lines(name + ", folded", steps.Noise(name, "fbm", 0, 8, up, seed), false, (0, 1.25 * size), (.5, -.75 * size), (1, 1.25 * size));
        var small = steps.Add(18, "Sharp kinks", [steps.Add(17, "Two sizes", [Folded("Kinks", 17, 21, .016), Folded("Smaller kinks", 37, 3, -.006)]), ground]);
        // How far the smooth way leans: the same way a little lower less the same way a little higher. A leaning line is nearer than it looks from the side.
        const double Apart = .008;
        var one = steps.Add(1, "One", [], [1, 1, 1, 1]);
        uint Moved(string name, float degrees) => steps.Add(ProceduralResourceSchema.DisplaceKind, name, [smooth, one], [(float)(2 * Apart), degrees]);
        var lean = steps.Add(4, "Leaning, 0.5 is upright", [steps.Add(19, "Lower less higher", [Moved("A little lower", 90), Moved("A little higher", 270)])], [1, 0, .5f]);
        (double, double) Nearer(double apart) => (.5 + apart, 1 / Math.Sqrt(1 + Math.Pow(apart / (2 * Apart) * 5 / 9, 2)) - 1);
        var nearer = steps.Lines("How much nearer", lean, false, [.. new[] { -.12, -.08, -.055, -.04, -.028, -.018, -.01, -.005, 0, .005, .01, .018, .028, .04, .055, .08, .12 }.Select(Nearer)]);
        return steps.Result(steps.Add(42, "Bends, kinks, leaning, the whole way", [middle, small, nearer, steps.Add(17, "The whole way", [smooth, small])]), 512);
    }

    // How far every place is from the branches, a set in each number. The trunk is the middle of this picture, which is as wide as high.
    private static ProceduralRecipe BoltBranches()
    {
        var steps = new PictureSteps(13);
        return steps.Result(PixelSource.Of(steps.DistanceToLines("Four sets of branches", 0, .06f, Strips(StrikeBranches)), 4), 512);
    }

    // Of the four sets in one picture, the one with this number: a half, and an eighth more for each next set.
    private static uint OneSet(PictureSteps steps, string what, uint picture, uint chosen, float more)
    {
        var only = steps.Add(18, "Only this set", [picture, chosen]);
        return steps.Add(17, what, [steps.Add(4, "First and second", [only], [1, 1, more]),
            steps.Add(17, "Third and fourth", [steps.Add(28, "Third", [only], [2]), steps.Add(28, "Fourth", [only], [3])])]);
    }

    // The number of the set less the number of each lane is a half only in its own lane.
    private static uint Chosen(PictureSteps steps, uint number) =>
        steps.Lines("1 for its own lane", steps.Add(19, "Less the lane", [number, steps.Add(1, "Lanes", [], [0, .125f, .25f, .375f])]), true, (0, 0), (.45, 1), (.55, 0));

    // Each quarter from 0 to 1 is one set, and it goes on around.
    private static uint SetNumber(PictureSteps steps, string name, uint from) => steps.Add(ProceduralResourceSchema.CurveKind, name, [from], mode: "repeat",
        curve: new() { Keys = [.. Enumerable.Range(0, 5).Select(at => new Converter.Gpu.GpuCurveKey(at / 4.0, .5 + Math.Min(at, 3) / 8.0, Interpolation: 2))] });

    private static (ProceduralRecipe, PictureSteps) Bolt()
    {
        var steps = new PictureSteps(11);
        steps.Block("Where this bolt runs", "Seed takes one column of Bolt path. At each flash it moves a little.\nシードで Bolt path の 1 列を選びます。光るたびに少し動きます。");
        var life = steps.Add(33, "Particle Normalized Age", []);
        var down = steps.Add(4, "Down", [0], [0, 1, 0]);
        // Another column of the path is another shape. One column a little beside it is nearly the same: so far the trunk moves from flash to flash.
        var place = steps.Add(17, "Own shape", [steps.Add(36, "Particle Seed", []), steps.Lines("The trunk at each flash", life, true, [.. Flashes.Select((start, at) => (start, at * NextTrunk))])]);
        var path = steps.Texture("Bolt path", steps.Add(40, "Shape and height", [place, down]));
        steps.Block("Distance to the trunk, and its light", "The farther away, the fewer sharp kinks the light has.\n幹から離れるほど、光の折れ目が減ります。");
        // One light for the core and everything around it: only the distance from the bolt counts. The sharp kinks are taken back close to the
        // core, the middle bends farther out, so the light follows the core where it touches it and gets smoother the farther away it is.
        var beside = steps.Add(19, "Less the way", [steps.Add(4, "Across", [0], [1.6f, 0, -.3f]), steps.Add(28, "The whole way", [path], [3])]);  // in parts of 5 m; the sprite is 8 m wide, so that long branches end in it
        uint Back(string name, double from, double to) => steps.Lines(name, beside, false, (0, 1), (.5 - to, 1), (.5 - from, 0), (.5 + from, 0), (.5 + to, 1), (1, 1));
        var near = steps.Lines("Leaning counts near the bolt", beside, false, (0, 0), (.3, 0), (.35, -.05), (.375, -.0625), (.4, -.0667), (.425, -.0625), (.45, -.05), (.55, .05), (.575, .0625), (.6, .0667), (.625, .0625), (.65, .05), (.7, 0), (1, 0));
        var parts = steps.Add(18, "Taken back", [path, steps.Add(41, "With the distance", [Back("Middle bends go", .01, .14), Back("Sharp kinks go", .0045, .05), near])]);
        var smoother = steps.Add(17, "Smoother farther away", [beside, steps.Add(17, "All three", [steps.Add(4, "Both bends", [parts], [1, 1, 0]), steps.Add(28, "Leaning", [parts], [2])])]);
        var trunk = steps.Lines("Light around the bolt", smoother, false, [.. BoltLight.Reverse().Select(at => (.5 - at.Away, at.Bright)), .. BoltLight.Select(at => (.5 + at.Away, at.Bright))]);
        steps.Block("Branches of this flash", "Which branches takes one of the four drawn sets.\nWhich branches が 4 組の枝から 1 つを選びます。");
        var number = SetNumber(steps, "Which branches", steps.Add(17, "Others for each strike", [steps.Add(36, "Particle Seed", []), steps.Lines("Others at each flash", life, true, [.. Flashes.Select((start, at) => (start, at / 4.0))])]));
        var distance = OneSet(steps, "Distance to the branches", steps.Texture("Branches", steps.Add(40, "On its way", [steps.Add(4, "9 m wide", [beside], [5f / 9, 0, 2f / 9]), down]), 1), Chosen(steps, number), .5f);
        // 0.5 is the edge of a branch: a thin end never gets as far inside as its start, so it is darker.
        var branches = steps.Lines("Light of the branches", distance, false, (0, 0), (.455, 0), (.475, .012), (.487, .035), (.494, .07), (.4975, .1), (.5, .13), (.502, .5), (.5045, .85), (1, .85));
        steps.Block("Light now, and its colour", "The leader runs down, then the flashes. Colours goes from the outside to the core.\n先駆けの光が下り、そのあと光ります。Colours は外側から芯への色です。");
        var all = steps.Add(21, "With its branches", [trunk, branches]);
        var light = steps.Add(18, "Thick and thin here", [all, steps.Lines("Thick and thin", down, false, (0, 0), (.02, .2), (.12, .9), (.2, 1.1), (.3, .9), (.42, 1.12), (.52, .95), (.62, 1.12), (.74, .9), (.86, 1.08), (.95, .9), (1, .5))]);
        // The leader runs down in the first fifth, with a thin tip.
        var reached = steps.Add(26, "Down to here", [steps.Add(19, "Below the tip", [steps.Lines("Tip of the leader", life, false, (0, 0), (.19, 1.02), (.2, 1.3), (1, 1.3)), down])], [0, .12f]);
        // Strength changes how wide the bolt is, because the colours stand after it.
        var power = steps.Lines("Flicker", life, false, (0, .3), (.19, .34), (.2, 1), (.27, .8), (.28, .35), (.33, .3), (.4, .9), (.45, .5), (.52, .3), (.55, .62), (.67, .25), (.68, .4), (.85, .12), (1, 0));
        var now = steps.Add(18, "Light", [steps.Add(18, "Light now", [light, power]), reached]);
        // From the outside to the middle. The core is above 1: a game with bloom lets it shine, and without bloom it is white.
        return (steps.Material(steps.Ramp("Colours", now, BoltColours, "linear"), "additive"), steps);
    }

    // (distance from the middle of the bolt, brightness): steep at the core, then a long way to nothing without a border.
    private static readonly (double Away, double Bright)[] BoltLight =
        [(.0013, 1), (.0026, .82), (.005, .64), (.01, .5), (.02, .385), (.04, .275), (.07, .19), (.11, .125), (.17, .068), (.24, .028), (.31, .008), (.38, 0)];

    // Linear between the keys: a smooth ramp stands still at each key and shows it as a contour. Only the core is above 1.
    private static readonly (float At, float Red, float Green, float Blue, float Alpha)[] BoltColours =
        [(0, 0, 0, 0, 0), (.08f, .018f, .022f, .05f, 1), (.18f, .086f, .106f, .24f, 1), (.3f, .198f, .242f, .55f, 1), (.45f, .36f, .422f, .85f, 1),
            (.62f, .524f, .578f, .95f, 1), (.8f, .79f, .829f, 1.1f, 1), (.93f, 1.431f, 1.477f, 1.8f, 1), (1, 4.655f, 4.761f, 5.5f, 1)];
}
