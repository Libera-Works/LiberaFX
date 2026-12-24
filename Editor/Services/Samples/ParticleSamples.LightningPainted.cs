using LiberaFx.Models.Graph;

namespace LiberaFx.Services.Samples;

// #357 LightningStrikeToon and LightningStrikeInk: one painted strike in two looks, violet with a soft light and light blue with a dark line around it.
// Shapes, rhythm and layers are the same for both; only the bolt's material and the colour of the light on the ground are not. It keeps one of four drawn shapes, each a set of one Distance to Lines node (#405), and blinks in this shape.
// One time sheet in the Effect Graph says which drawing is on show in each 24th of a second. All layers read this one number, so they blink together.
// White core, coloured rim and soft light are read from one distance, so the light falls outwards from the edge without a seam.
public static partial class ParticleSamples
{
    // The drawings of the time sheet. Dark is a drawing too: nothing at all is there, the light included.
    private const int Dark = 0, Before = 1, Strongest = 2, OtherColour = 3, Full = 4, Thinner = 5, Pieces = 6, SmallerPieces = 7, LastPieces = 8, Drawings = 9;
    // One row for each strike to choose from, and the calm one, that never goes dark. Each number is on show for a 24th of a second.
    private static readonly int[][] TimeSheet =
    [
        [1, 0, 2, 2, 0, 3, 4, 4, 0, 5, 5, 5, 0, 0, 6, 7, 0, 8, 8, 0],
        [1, 0, 2, 2, 2, 0, 3, 4, 4, 0, 5, 5, 0, 0, 6, 6, 7, 0, 8, 0],
        [1, 0, 2, 2, 0, 0, 3, 4, 0, 5, 5, 5, 5, 0, 6, 7, 0, 0, 8, 8],
        [1, 0, 2, 0, 3, 4, 4, 4, 0, 0, 5, 5, 5, 0, 6, 7, 0, 8, 8, 0],
        [1, 1, 2, 2, 2, 4, 4, 4, 4, 5, 5, 5, 5, 5, 6, 6, 7, 7, 8, 0]
    ];
    private const double PaintedHit = 2 / 24.0, PaintedSeconds = 20 / 24.0;
    // Each time the bolt trembles its edges move by at most this part of the picture (10 m).
    private const double CrackleReach = .0035;

    private static GraphSnapshot PaintedStrike(bool outlined)
    {
        var root = new Builder();
        var sheet = PaintedTimes(root);
        var lines = root.AddProcedural("ProceduralTexture", "Bolt lines", PaintedLines(outlined ? PaintedBolt + "\n" + PaintedCurls : PaintedBolt, .16f, 1024));
        var pieces = root.AddProcedural("ProceduralTexture", "Bolt pieces", PaintedPieces());
        var bolt = root.AddProcedural("ProceduralMaterial", "Bolt material", outlined ? PaintedInk() : PaintedLight(true, false));
        root.Wire(lines, bolt, "texture0", "value");
        root.Wire(pieces, bolt, "texture2", "value");
        if (outlined) root.Wire(root.AddProcedural("ProceduralTexture", "Ink gaps", InkGaps()), bolt, "texture3", "value");
        else root.Wire(root.AddProcedural("ProceduralTexture", "Accent lines", PaintedAccents()), bolt, "texture1", "value");
        var floor = root.AddProcedural("ProceduralTexture", "Floor lines", PaintedLines(PaintedFloor, .12f, 512));
        var arms = root.AddProcedural("ProceduralMaterial", "Floor material", PaintedLight(false, outlined));
        root.Wire(floor, arms, "texture0", "value");
        double[] one = [1, 1, 1], light = outlined ? [.1, .42, 1] : [.32, .26, 1], white = [1.6, 1.5, 2.2];

        Blinking(root, sheet, "Light on the ground", PaintedSeconds, [0, .04, 0], [(0, [9, 9]), (PaintedSeconds, [7.5, 7.5])], light, [0, 0, .8, .65, .65, .5, .22, .15, .08], FireMaterial(root, "Soft light material", SoftMaterial), OnTheGround());
        Blinking(root, sheet, "Arms on the floor", PaintedSeconds, [0, .05, 0], [(0, [9, 9]), (PaintedSeconds, [9, 9])], one, null, arms, OnTheGround());
        // The picture is 10.2 m: the strike is drawn 9 m high in it, with room for its light. Its foot stands on the ground.
        Blinking(root, sheet, "Bolt", PaintedSeconds, [0, 4.81, 0], [(0, [10.23, 10.23]), (PaintedSeconds, [10.23, 10.23])], one, null, bolt, Upright());
        Blinking(root, sheet, "Flash", PaintedSeconds, [0, .05, 0], [(0, [4.2, 4.2]), (.17, [4.2, 4.2]), (.4, [2.2, 2.2]), (PaintedSeconds, [1.2, 1.2])], white, [0, 0, 1, .8, .7, .45, 0, 0, 0], FireMaterial(root, "Core material", GlintMaterial), null);
        StrikeSparks(root, true);
        root.Comment((outlined ? "LightningStrikeInk" : "LightningStrikeToon") + " · one painted strike from the sky, 9 m high, over after 1 s (#357)\n" +
            "The bolt hits the place of the effect after 2 drawings (0.08 s). It keeps one shape, blinks in it, and at the end breaks into pieces. It never fades. Time sheet says which drawing is on show in each 24th of a second: 0 is dark, 1 a first thin sign, 2 the strongest, 3 the other colour, 4 full, 5 thinner, 6 in pieces, 7 smaller pieces, 8 the last ones. From 5 on nothing gets wider or brighter again. It has a row for each second: 0 to 3 are four strikes with other pauses, and row 4 never goes dark. Change its keys to change the rhythm.\n" +
            "Flicker is an input for the game, on at first: when it is off, the bolt stays lit and only breaks into pieces at the end. Quick flashes that fill much of the screen can cause seizures in people with photosensitive epilepsy: offer it in the options of your game, and turn it off where many strikes come one after another.\n" +
            "The bolt is one sprite. Bolt lines has four drawn shapes, measured once as distances to their edges, and Bolt material makes the white core, the rim and the light from that one number.\n" +
            "2 コマ（0.08 秒）のあと、エフェクトの位置へ落ちます。形は 1 つのままで点滅し、最後はちぎれて消えます。だんだん暗くはなりません。Time sheet が、24 分の 1 秒ごとにどの絵を出すかを決めます。0 は真っ暗、1 は細い前ぶれ、2 は一番強い絵、3 は別の色、4 は全体、5 は少し細い絵、6 はちぎれた絵、7 は小さくなったかけら、8 は最後のかけらです。5 からあとは、どこも太くも明るくもなりません。1 秒ごとに 1 行あり、0〜3 行目は間の違う 4 種類、4 行目は消えない行です。キーを変えるとリズムが変わります。\n" +
            "Flicker はゲームからの入力で、初めはオンです。オフにすると点滅せず、光ったまま最後にちぎれます。画面の広い範囲が速く点滅すると、光過敏性てんかんの人に発作が起きることがあります。ゲームの設定で選べるようにし、続けて何本も落とす場面ではオフにしてください。\n" +
            "稲妻は 1 枚のスプライトです。Bolt lines に 4 つの形の線があり、縁までの距離を 1 度だけ計算します。Bolt material はその 1 つの数から、白い芯、縁、光を作ります。");
        return root.Graph;
    }

    // Instance Age and one of the rows give the number of the drawing that is on show now.
    private static Guid PaintedTimes(Builder root)
    {
        var flicker = root.Add("InputProperty", "Flicker", ("name", "string", "Flicker"), ("valueType", "enum:1e309707-1fa0-4d38-aed9-42d000000001", 6), ("initialValue", "bool", true));
        var blinks = root.Add("BoolToFloat", "1 when it is on");
        root.Wire(flicker, blinks, "a", "value");
        var row = root.Add("Lerp", "Which row", ("a", "float", TimeSheet.Length - 1.0));
        root.Wire(root.Add("RandomInt", "One of four rhythms", ("sampleIndex", "float", 1d), ("min", "float", 0d), ("max", "float", TimeSheet.Length - 2.0)), row, "b", "value");
        root.Wire(blinks, row, "c");
        var second = root.Add("Min", "Stays in its row", ("b", "float", .95));
        root.Wire(root.Add("InstanceAge", "Seconds since the start"), second, "a", "value");
        var place = root.Add("Add", "Place in the time sheet");
        root.Wire(second, place, "a", "value");
        root.Wire(row, place, "b", "value");
        // A key stands a thousandth early, so that a game with 60 or 120 frames a second changes the drawing on the frame and not one later.
        var sheet = root.AddCurve("Time sheet", new([.. TimeSheet.SelectMany((drawings, at) => drawings.Append(Dark).Select((drawing, tick) => (At: at + Math.Max(0, tick / 24.0 - .001), drawing)))
            .Select(key => new FCurveKey(Guid.NewGuid(), Math.Round(key.At, 4), key.drawing, 0, 0, CurveInterpolation.Constant))]));
        root.Wire(place, sheet, "time");
        return sheet;
    }

    // One sprite that looks as the time sheet says: `strength` has a brightness for each drawing, or the material reads the number itself.
    private static void Blinking(Builder root, Guid sheet, string name, double seconds, double[] place, (double Second, double[] Size)[] size, double[] colour, double[]? strength, Guid material, GraphSnapshot? drawn)
    {
        var spawn = new FireStage(false);
        spawn.AtEmitter(spawn.G.Add("RandomVector3", "Its place", ("sampleIndex", "float", 3d), ("min", "vector3", place), ("max", "vector3", place)), null);
        spawn.Init((seconds, seconds), size[0].Size, 0, [0, 0, 0, 0]);
        var update = new FireStage(true);
        var both = update.G.Add("ComposeVector2", "Width and height");
        for (var lane = 0; lane < 2; ++lane)
        {
            var side = update.G.AddCurve((lane == 0 ? "Width" : "Height") + " at this second", new([.. size.Select(key => new FCurveKey(Guid.NewGuid(), key.Second, key.Size[lane], 0, 0, CurveInterpolation.Linear))]));
            update.G.Wire(update.In, side, "time", "age");
            update.G.Wire(side, both, lane == 0 ? "x" : "y");
        }
        update.Set("size", both, "value");
        var number = update.G.Add("CpuParticleInputFloat", "Drawing");
        var tint = update.G.Add("ComposeVector4", "Its light", ("r", "float", colour[0]), ("g", "float", colour[1]), ("b", "float", colour[2]), ("a", "float", 1d));
        if (strength is not null)
        {
            var now = update.G.AddCurve("How bright each drawing is", new([.. strength.Select((bright, at) => new FCurveKey(Guid.NewGuid(), at, bright, 0, 0, CurveInterpolation.Constant))]));
            update.G.Wire(number, now, "time");
            update.G.Wire(now, tint, "a");
        }
        var light = update.G.Add("Vector4ToColor", "Colour");
        update.G.Wire(tint, light, "a", "value");
        update.Set("color", light, null);
        if (strength is null)
        {
            var tell = update.G.Add("CpuParticleSetMaterialScalar", "Tell the material", ("parameterName", "string", "Drawing"));
            update.G.Wire(update.Out, tell, "signal", "then");
            update.G.Wire(number, tell, "value");
        }
        root.Wire(sheet, FireSystem(root, name, 4, HitBurst(1), spawn, update, material, drawn: drawn), CpuParticleSchema.PortId(number));
    }

    // All four shapes in one picture: red, green, blue and alpha are the distances of the first to the fourth.
    private static ProceduralRecipe PaintedLines(string drawn, float reach, int resolution)
    {
        var steps = new PictureSteps((byte)(resolution == 1024 ? 21 : 22));
        return steps.Result(PixelSource.Of(steps.DistanceToLines("Four shapes", 0, reach, Strips(drawn)), 4), resolution);
    }

    // Which short pieces have another colour, again one shape in each lane: 1 is amber, 0 is cyan, and a half is no accent.
    private const float AccentReach = .03f;
    private static ProceduralRecipe PaintedAccents()
    {
        var steps = new PictureSteps(25);
        var amber = steps.DistanceToLines("Amber pieces", 0, AccentReach, Strips(PaintedAmber));
        var cyan = steps.DistanceToLines("Cyan pieces", 0, AccentReach, Strips(PaintedCyan));
        var half = .5f / AccentReach;
        var between = steps.Add(18, "To the full range", [steps.Add(19, "Amber less cyan", [PixelSource.Of(amber, 4), PixelSource.Of(cyan, 4)]), steps.Add(1, "Range", [], [half, half, half, half])]);
        return steps.Result(steps.Add(17, "A half is no accent", [between, steps.Add(1, "Half", [], [.5f, .5f, .5f, .5f])]), 256);
    }

    // Where the bolt breaks at the end: the trunk and the branches of the same four shapes in pieces, each a little wider than the line there and with a point
    // at both ends. The material takes what is inside of both, so a piece is never wider than the line was. A thin line gets thinner in the same time as the
    // trunk, because the depth in it counts more. Every third piece lasts longer, and only those are left in the last drawing.
    private const double PieceDepth = .025;
    private static ProceduralRecipe PaintedPieces()
    {
        var steps = new PictureSteps(26);
        var (pieces, count) = (new List<(int Depth, PictureLineStrip Strip)>(), 0);
        double Next(double from, double to) => from + (to - from) * (++count * .6180339887 % 1);
        foreach (var line in Strips(PaintedBolt).Where(strip => strip.Points[0].Fall < 3))
        {
            var trunk = line.Points[0].Fall == 1;
            var lengths = line.Points.Zip(line.Points.Skip(1)).Select(pair => Math.Sqrt(Math.Pow(pair.Second.X - pair.First.X, 2) + Math.Pow(pair.Second.Y - pair.First.Y, 2))).ToArray();
            (double X, double Y, double Width) At(double along)
            {
                var piece = 0;
                while (piece < lengths.Length - 1 && along > lengths[piece]) along -= lengths[piece++];
                var (from, to, part) = (line.Points[piece], line.Points[piece + 1], Math.Min(1, along / lengths[piece]));
                return (from.X + (to.X - from.X) * part, from.Y + (to.Y - from.Y) * part, from.Width + (to.Width - from.Width) * part);
            }
            for (var start = trunk ? 0 : Next(.01, .05); start < lengths.Sum() - .02;)
            {
                var end = Math.Min(lengths.Sum(), start + (trunk ? Next(.07, .13) : Next(.03, .07)));
                var points = Enumerable.Range(0, 5).Select(at => At(start + (end - start) * at / 4)).ToArray();
                var depth = new[] { 8, 6, 4, 3, 2, 1 }.FirstOrDefault(times => PieceDepth * 2 / times >= points.Max(point => point.Width), 1);
                var wide = PieceDepth * 2 / depth * (count % 3 == 0 ? 1.5 : 1.15);
                pieces.Add((depth, new([.. points.Select((point, at) =>
                    new PictureLinePoint((float)Math.Round(point.X, 4), (float)Math.Round(point.Y, 4), (float)Math.Round(at is 0 or 4 ? 0 : at == 2 ? wide : wide * .75, 4), 1))], Set: line.Set)));
                start = end + (trunk ? Next(.012, .035) : Next(.02, .06));
            }
        }
        var half = steps.Add(1, "Half", [], [.5f, .5f, .5f, .5f]);
        var all = pieces.GroupBy(piece => piece.Depth).OrderBy(group => group.Key).Select(group => steps.Lines($"Depth x {group.Key}",
            steps.Add(17, "The edge at a half", [PixelSource.Of(steps.DistanceToLines($"Pieces, depth x {group.Key}", 0, .08f, group.Select(piece => piece.Strip)), 4), half]), false, (0, -.5), (.5, 0), (.5 + .4 / group.Key, .4), (1, .4))).ToArray();
        return steps.Result(all.Aggregate((one, other) => steps.Add(21, "Pieces of the four shapes", [one, other])), 512);
    }

    // Where the ink line of the outlined look has gaps.
    private static ProceduralRecipe InkGaps()
    {
        var steps = new PictureSteps(28);
        return steps.Result(steps.Noise("Gaps", "perlin", 0, 34, 34, 9), 256);
    }

    // The number of the drawing on show, from 0 to 1 as a picture's curves want it.
    private static uint DrawingNow(PictureSteps steps) => steps.Add(4, "Drawing, 0 to 1", [steps.ParticleValue("Drawing")], [1f / Drawings, 0, 0]);

    // The value that a drawing has, by its number.
    private static uint PerDrawing(PictureSteps steps, string name, uint drawing, params double[] values) =>
        steps.Lines(name, drawing, true, [.. values.Select((value, at) => (at == 0 ? 0 : (at - .5) / Drawings, value))]);

    // The distance to the edge of the chosen shape in this drawing: 0.5 is the edge, and more is inside.
    private static uint PaintedShape(PictureSteps steps, uint drawing, bool bolt, out uint place, out uint chosen)
    {
        steps.Block("Which shape, and the place in it", "Seed takes one of four drawn shapes, turned or not, for the whole strike. The place shakes a little.\nシードで 4 つの形から 1 つを選び、左右も決めます。落雷の間は変わりません。読む場所は少し震えます。");
        var strike = steps.Add(36, "Particle Seed", []);
        // One shape for the whole strike: it never jumps to another one. Half of the strikes are turned around, so there are eight.
        chosen = Chosen(steps, SetNumber(steps, "Which shape", strike));
        var turned = steps.Add(ProceduralResourceSchema.CurveKind, "Left is right", [strike], mode: "repeat",
            curve: new() { Keys = [.. Enumerable.Range(0, 9).Select(at => new Converter.Gpu.GpuCurveKey(at / 8.0, at % 2 == 0 ? 1 : -1, Interpolation: 2))] });
        var across = steps.Add(4, "From the left again", [steps.Add(18, "Turned around", [steps.Add(4, "From the middle", [0], [1, 0, -.5f]), turned])], [1, 0, .5f]);
        place = Crackling(steps, steps.Add(40, "Place in the shape", [across, steps.Add(4, "Down the shape", [0], [0, 1, 0])]));
        steps.Block("Distance to the line and to its pieces", "0.5 is the edge. While it vanishes, a place is inside only if it is in the line and in a piece.\n0.5 が縁です。消えるときは、線とかけらの両方の内側だけが残ります。");
        var shapes = steps.Texture("Four shapes", place);
        var line = steps.Add(17, "Thick or thin", [OneSet(steps, "Distance to the edge", shapes, chosen, .5f), PerDrawing(steps, "Thicker or thinner", drawing,
            bolt ? [0, -.0024, .004, .002, 0, -.0012, -.0015, -.0018, -.0024] : [0, 0, .004, .002, 0, -.0012, -.004, -.0052, -.0065])]);
        if (!bolt) return line;
        // What is inside of the line and of a piece: so nothing gets wider while the bolt vanishes. A 1 leaves the line whole.
        line = steps.Add(20, "Inside of the line and of a piece", [line, steps.Add(17, "Smaller and smaller pieces", [OneSet(steps, "Distance to the edge of a piece", steps.Texture("Pieces", place, 2), chosen, .5f),
            PerDrawing(steps, "How much of a piece is left", drawing, 1, -.03, 1, 1, 1, 1, 0, -.015, -.03)])]);
        // The smaller the pieces, the less light is around them: what became too thin is gone, and no dull line stays. Inside, the depth stays as it is.
        var from = steps.Add(4, "From the edge", [line], [1, 0, -.5f]);
        var less = steps.Add(20, "Less light outside", [from, steps.Add(18, "Farther away", [from, PerDrawing(steps, "How much farther", drawing, 1, 14, 1, 1, 1, 1, 3, 6, 14)])]);
        return steps.Add(4, "Around the edge again", [less], [1, 0, .5f]);
    }

    private static (ProceduralRecipe, PictureSteps) PaintedLight(bool bolt, bool lightBlue)
    {
        var steps = new PictureSteps((byte)(bolt ? 23 : 24));
        var drawing = DrawingNow(steps);
        var distance = PaintedShape(steps, drawing, bolt, out var place, out var chosen);
        steps.Block("Light outwards", "It only gets darker from the edge outwards.\n縁から外へ、暗くなっていくだけです。");
        var reach = bolt ? .16 : .12;
        (double, double)[] light = bolt ? [(0, .95), (.004, .8), (.01, .6), (.02, .35), (.035, .17), (.055, .08), (.08, .034), (.11, .012), (.14, .003)]
            : [(0, 1.3), (.006, .7), (.015, .4), (.03, .2), (.055, .08), (.09, .015)];
        var around = steps.Lines("Light outwards", steps.Add(17, "Light goes with its line", [distance, PerDrawing(steps, "Less light around the last ones", drawing, 0, 0, 0, 0, 0, 0, -.003, bolt ? -.003 : -.012, bolt ? -.003 : -.03)]), false, [(0, 0), (.5 - reach, 0), .. light.Reverse().Select(key => (.5 - key.Item1, key.Item2)), (1, light[0].Item2)]);
        if (bolt) around = steps.Add(18, "Not over the picture's top", [around, steps.Lines("Light at the top", steps.Add(4, "Down", [0], [0, 1, 0]), false, (0, 0), (.07, 1), (1, 1))]);
        steps.Block("Colours", "Change these ramps first.\n色を変えるときは、まずここのグラデーションです。");
        var hues = steps.Ramp("Colours from left to right", steps.Add(4, "A little slanted", [0], [1, -.35f, .25f]),
            bolt ? [(.12f, .10f, .22f, 1, 1), (.42f, .16f, .19f, 1, 1), (.58f, .30f, .16f, 1, 1), (.92f, .30f, .12f, 1, 1)] : lightBlue ? [(0, .05f, .5f, 1.2f, 1), (1, .05f, .5f, 1.2f, 1)] : [(0, .26f, .2f, 1, 1), (1, .3f, .18f, 1, 1)], "linear");
        // Alpha says how much of the other colour is there; the colour below has the rest.
        uint Over(string name, uint below, uint above) => steps.Add(17, name, [steps.Add(18, name + ", the rest", [below, steps.Add(4, name + ", how much", [steps.Add(28, name + ", alpha", [above], [3])], [-1, 0, 1])]), above]);
        if (bolt)
            hues = Over("Colours with accents", hues, steps.Ramp("Cyan and amber pieces", OneSet(steps, "Accent of this shape", steps.Texture("Accents", place, 1), chosen, 0),
                [(.22f, .04f, .62f, 1, 1), (.42f, 0, 0, 0, 0), (.58f, 0, 0, 0, 0), (.78f, 1, .45f, .12f, 1)], "linear"));
        hues = Over("Colours of this drawing", hues, steps.Add(18, "Only in its drawing", [steps.Add(1, "Other colour", [], [1, .62f, .1f, 1]), PerDrawing(steps, "When the other colour", drawing, 0, 0, 0, 1, 0)]));
        steps.Block("White core, and how bright now", "How bright is the light in each drawing.\nHow bright は、絵ごとの明るさです。");
        // The white begins inside the edge: the rim keeps its colour, and a hairline has no white at all. It is above 1: with bloom it shines, and without it is white.
        var core = steps.Lines("White core", distance, false, (0, 0), (.5005, 0), (.5025, 1.5), (1, 1.5));
        var all = steps.Add(17, "One light", [steps.Add(18, "Light in its colour", [hues, around]), core]);
        return (steps.Material(steps.Add(18, "Light now", [all, PerDrawing(steps, "How bright", drawing, 0, bolt ? 1 : 0, 1.15, 1, 1, 1, 1, 1)]), "additive"), steps);
    }

    // The outlined look: a flat white core, a flat rim with a hard step, a dark line around it that is broken in places, dark splinters beside it and a short light.
    private static (ProceduralRecipe, PictureSteps) PaintedInk()
    {
        var steps = new PictureSteps(27);
        var drawing = DrawingNow(steps);
        var distance = PaintedShape(steps, drawing, true, out var place, out _);
        steps.Block("Paint", "A white core, a flat rim and a short light. One drawing has another colour.\n白い芯、平らな縁、短い光です。1 枚だけ別の色になります。");
        uint Look(string name, (float R, float G, float B) far, (float R, float G, float B) near, (float R, float G, float B) rim) => steps.Ramp(name, distance,
            [(.43f, far.R, far.G, far.B, 0), (.45f, far.R, far.G, far.B, .02f), (.465f, far.R, far.G, far.B, .07f), (.48f, far.R, far.G, far.B, .2f), (.49f, near.R, near.G, near.B, .42f), (.4995f, near.R, near.G, near.B, .72f),
                (.5005f, rim.R, rim.G, rim.B, 1), (.5058f, rim.R, rim.G, rim.B, 1), (.5066f, 1.5f, 1.5f, 1.5f, 1), (1, 1.5f, 1.5f, 1.5f, 1)], "linear");
        var other = PerDrawing(steps, "When the other colour", drawing, 0, 0, 0, 1, 0);
        var paint = steps.Add(17, "Painted", [steps.Add(18, "Mostly", [Look("From outside to inside", (.02f, .16f, .75f), (.05f, .5f, 1.2f), (.12f, .95f, 1.25f)), steps.Add(4, "Not then", [other], [-1, 0, 1])]),
            steps.Add(18, "In its drawing", [Look("The other colour", (.5f, .3f, .03f), (1, .7f, .12f), (1.3f, 1.1f, .35f)), other])]);
        steps.Block("Dark line and splinters", "Around the rim, broken in places.\n縁を囲む黒い線です。ところどころ切れています。");
        var gaps = steps.Texture("Gaps", place, 3);
        var line = steps.Add(18, "Broken in places", [steps.Lines("Line around the rim", distance, false, (0, 0), (.4945, 0), (.4958, 1), (.4992, 1), (.5005, 0), (1, 0)), steps.Lines("Where there is a line", gaps, false, (0, 0), (.38, 0), (.43, 1), (1, 1))]);
        var splinters = steps.Add(18, "Short splinters", [steps.Lines("Splinters beside it", distance, false, (0, 0), (.4835, 0), (.4855, 1), (.4885, 1), (.4905, 0), (1, 0)), steps.Lines("Only a few", gaps, false, (0, 0), (.62, 0), (.66, 1), (1, 1))]);
        var ink = steps.Add(18, "Not before the strike", [steps.Add(21, "Ink", [line, splinters]), PerDrawing(steps, "Has ink", drawing, 0, 0, 1)]);
        steps.Block("Ink over paint", "The dark line lies on the colours. In a dark drawing there is nothing.\n色の上に黒い線を重ねます。真っ暗な絵では何も出しません。");
        var all = steps.Add(17, "Ink over paint", [steps.Add(18, "Paint without ink", [paint, steps.Add(4, "Where no ink is", [ink], [-1, 0, 1])]), steps.Add(18, "Ink colour", [steps.Add(1, "Nearly black", [], [.004f, .006f, .02f, 1]), ink])]);
        return (steps.Material(steps.Add(18, "Nothing in the dark", [all, PerDrawing(steps, "Is there anything", drawing, 0, 1)]), "alpha"), steps);
    }

    // A place in the picture that jumps a little to and fro, everywhere another way: thin twigs shake, and a thick trunk only at its edges.
    private static uint Crackling(PictureSteps steps, uint from)
    {
        const int Jumps = 10; // one for two drawings
        var jump = steps.Lines("Crackle", steps.Add(33, "Particle Normalized Age", []), true, [.. Enumerable.Range(0, Jumps).Select(at => (at / (double)Jumps, at * .618 % 1))]);
        double[] zigzag = [0, .8, -.5, .2, -1, .6, -.1, 1, -.7, .3, -.9, .5, 0];
        uint Moved(string name, float across, float down) => steps.Add(ProceduralResourceSchema.CurveKind, name + ", to and fro",
            [steps.Add(17, name + " now", [steps.Add(4, name + " by its place", [from], [across, down, 0]), jump])], mode: "repeat",
            curve: new() { Keys = [.. zigzag.Select((aside, at) => new Converter.Gpu.GpuCurveKey(at / (zigzag.Length - 1.0), aside * CrackleReach, Interpolation: 1))] });
        return steps.Add(17, "Crackling place", [from, steps.Add(40, "Aside and up", [Moved("Aside", 0, 5), Moved("Up", 5, 0)])]);
    }
}
