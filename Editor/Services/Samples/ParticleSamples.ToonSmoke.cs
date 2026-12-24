using LiberaFx.Models.Graph;

namespace LiberaFx.Services.Samples;

// #468: the smoke of a drawn explosion out of models. One lumpy ball (a Sphere with smaller Spheres copied onto uneven places) is drawn
// for each particle, and all lumps go the same way, one behind the other: along the ground, up the stem, out over the top and down at the
// edge. So the smoke is one body. Curves over the way say where a lump is and how large. "Burning" makes light dust or heavy smoke of it.
public static partial class ParticleSamples
{
    public const string ToonSmokeName = "CpuToonSmoke";
    /// <summary>What the game sets: 0 is light dust, 1 heavy smoke with fire in it.</summary>
    public const string ToonSmokeBurning = "Burning";
    private const int SmokeLumps = 74;

    // How the smoke ends. The same numbers stand in the group "Numbers of the end".
    private static class SmokeEnd
    {
        public const double Starts = 2.5; // seconds: from here every lump only drifts outward
        public const double RimLater = .45, UnevenBy = .08, LumpTakes = 1.1; // seconds: the last shred goes at the sum of the four
        public const double Outward = .10, OutwardPerMetre = .17, Upward = .13, Grows = .08;
        public static double Last => Starts + RimLater + UnevenBy + LumpTakes;
    }

    // The same uneven values each time: the play's own chance comes on top, in Update.
    private static double Uneven(int at, int row, double low, double high) => low + (high - low) * ((at * .754877666 + row * .569840291) % 1);

    // The Update of the smoke and of its fire. A value is a Pin; a number in a call stands on the node.
    private sealed class SmokeStage(int count) : NumberStage(count)
    {
        public Guid Drawings { get; private set; }
        public Guid Burning { get; private set; }
        public Guid? Turn { get; private set; }

        private (Pin Real, Pin Now, Pin Late, Pin Burning, Pin Quick) Clock(Pin? starts)
        {
            Begin("Time and weight", "The time stands still between two drawings. Burning also gives the weight: heavy smoke rises slower and rolls more, light smoke rises and spreads faster.\n" +
                "2 枚の絵の間、時間は止まります。Burning は重さも決めます。重い煙はゆっくり昇ってよく巻き、軽い煙は速く昇って広がります。");
            var held = Make("CpuParticleInputFloat", "Drawings");
            var asked = Make("CpuParticleInputFloat", "Burning");
            (Drawings, Burning) = (held.Node, asked.Node);
            var real = Add("Time of this drawing", Make("Divide", "Time so far", ("a", Make("Floor", "This drawing", ("a", Mad("Drawings so far", new Pin(Input, "age"), held, .02)))), ("b", held)), .02);
            var burning = Held("Burning, 0 to 1", asked, 0, 1);
            var quick = Mad("How quick", burning, -.5, 1.35);
            if (starts is not { } from) return (real, real, real, burning, quick);
            var late = Max("Since the tearing began", Less("After its start", real, from), 0.0);
            var now = Mad("Time of the movement: stops softly at the tearing", Brake("Runs out", 10.0, late), .1, Make("Min", "Until the tearing", ("a", real), ("b", from)));
            return (real, now, late, burning, quick);
        }
        private Pin Height(Pin now, Pin quick) =>
            Mad("Height of the smoke", Brake("Burst", Times("Burst rate", quick, 2.9), now), 1.86, Mad("Rises on", Times("Quick time", quick, now), .03, .42));
        private Pin Hot(Pin now, Pin burning) => Times("Fire now", Curve("No fire in dust", burning, (0, 0), (1 / 3d, 1)),
            Curve("Fire burns down", Less("Later when it burns harder", now, Mad("Burns until", burning, .8, .7)), (0, 1), (.75, 0)));
        private Pin Emitter() => Make("CpuParticleEmitterInput", "Emitter input") with { Port = "matrix" };

        // Five glowing balls up the middle: the lumps leave openings to them.
        public void Glow()
        {
            var (_, now, _, burning, quick) = Clock(null);
            Begin("Fire", "Stands up the middle of the smoke, and shrinks when it has burnt down.\n煙の中央に立ち、燃え尽きると小さくなります。");
            var hot = Hot(now, burning);
            var beside = Times("Beside the middle", Table("How far beside", at => new[] { 0, .2, .2, .2, .12 }[at]), Make("Min", "Moves apart", ("a", Mad("Apart", now, 2.0, .4)), ("b", 1.0)));
            var height = Times("Height of this ball", Table("Which height", at => new[] { .17, .30, .42, .54, .63 }[at]), Height(now, quick));
            Set("position", Make("TransformPoint", "In the world", ("matrix", Emitter()), ("point", Make("ComposeVector3", "Place in the smoke",
                ("x", Times("X", Table("Direction, X", at => Math.Cos(at * 2.4)), beside)), ("y", height), ("z", Times("Z", Table("Direction, Z", at => Math.Sin(at * 2.4)), beside))))));
            var size = Times("Size now", Times("Burning size", Make("Pow", "Shrinks late", ("a", hot), ("b", .6)), Mad("Shrinks", hot, .35, .65)),
                Times("Grown", Table("Which size", at => new[] { .41, .39, .39, .38, .35 }[at]), Make("Min", "Grows fast", ("a", Mad("Growth", now, 2.4, .28)), ("b", 1.0))));
            Set("size", Make("ScalarToVector2", "Size of the ball", ("a", size)));
        }

        public void Smoke()
        {
            Begin("Numbers of the end", "Change here how the smoke goes: when it begins to tear, how long that takes, and how far the shreds drift.\n" +
                "煙の消え方はここで変えます。ちぎれ始める時間、かかる長さ、切れ端が流れる距離です。");
            Pin Number(string name, double value) => Make("Float", name, ("value", value));
            Pin starts = Number("Tearing starts (s)", SmokeEnd.Starts), rimLater = Number("Rim later by (s)", SmokeEnd.RimLater), unevenBy = Number("Uneven by (s)", SmokeEnd.UnevenBy),
                takes = Number("One lump takes (s)", SmokeEnd.LumpTakes), outward = Number("Drifts out (m)", SmokeEnd.Outward), perMetre = Number("Drifts out, for each metre from the middle", SmokeEnd.OutwardPerMetre),
                upward = Number("Drifts up (m)", SmokeEnd.Upward), grows = Number("Grows by", SmokeEnd.Grows);

            var (real, now, late, burning, quick) = Clock(starts);

            Begin("The way", "All lumps go the same way, one behind the other: 0 on the ground, about 0.4 in the stem, 0.75 on top, 1 under the edge.\n" +
                "すべての塊が、前後に並んで同じ道を進みます。0 は地面、約 0.4 は柱、0.75 は頂上、1 は縁の下です。");
            var flow = Mad("Flow", Brake("Fast at first", Times("Rate at first", quick, 1.5), now), .95, Times("Flows on", Times("Not so fast that the foot runs empty", Make("Min", "At most 1", ("a", quick), ("b", 1.0)), now), .30));
            const double gap = 1.95 / SmokeLumps;
            var gone = Mad("How long on its way", new Pin(Input, "id"), -gap, Add("Ahead of the first", flow, .40 + gap));
            var way = Along("Way", gone, (0, 0), (.30, .17), (.62, .52), (1.05, .90), (1.50, 1.15));
            var there = Less("Has it come?", 1.0, Make("Step", "Still to come", ("a", 0.0), ("b", gone)));

            Begin("The whole smoke", "How high it is, and how wide its foot, its stem and its cap are.\n煙の高さと、裾、柱、傘の広さです。");
            var high = Height(now, quick);
            var foot = Times("Width of the foot", Mad("Runs out", Brake("Foot: opens", 3.0, now), .56, .16),
                Less("Dust draws in a little", 1.0, Times("Draws in by", Times("Only dust", Max("Less when it burns", Mad("Dust", burning, -1.2, 1.0), 0.0), .18), Ease("Later", now, 1.3, 2.4))));
            var stem = Mad("Width of the stem", Brake("Stem: opens", 3.0, now), .23, Mad("Widens", now, .04, .12));
            var cap = Mad("Width of the cap", Brake("Cap: opens", 1.9, now), .88, Mad("Spreads on", Times("Quick time", quick, now), .09, .12));
            var opening = Brake("Opening", 3.8, now);

            Begin("Size", "By its place on the way. In the stem it leaves gaps, through which one sees the fire.\n道の上の場所で決まります。柱では、火が見えるすき間を空けます。");
            var hot = Hot(now, burning);
            var gaps = Along("Where the gaps are", way, (0, 0), (.16, .2), (.30, 1), (.52, 1), (.68, 0), (1.2, 0));
            var bySize = Times("Its own size", Along("Size on the way", way, (0, .34), (.08, .44), (.24, .47), (.45, .44), (.62, .55), (.76, .66), (.86, .63), (.98, .50), (1.15, .24)),
                Times("Larger or smaller", Table("Its own part", at => new[] { 1.10, .90, 1.0, .84 }[at % 4] * Uneven(at, 3, .94, 1.06)), Chance("A little of chance", .96, 1.04, 3)));
            var grown = Times("Grown", Mad("With the smoke", opening, .58, .42), Mad("Comes in", Ease("Its first moment", gone, 0, .10), .2, .8));
            var size = Times("Size", Times("Grown size", bySize, grown), Times("Gap and there", Mad("Gap", Times("Gap now", hot, gaps), -.14, 1.0), there));

            Begin("Place", "How far out and how high, by its place on the way.\n道の上の場所で、中央からの距離と高さが決まります。");
            var footPart = Along("Part of the foot", way, (0, .45), (.07, 1), (.14, .85), (.24, .42), (.36, .10), (.46, 0), (1, 0));
            var stemPart = Along("Part of the stem", way, (0, 0), (.12, .35), (.30, 1), (.56, 1), (.70, .45), (.9, 0), (1.2, 0));
            var capPart = Along("Part of the cap", way, (0, 0), (.42, 0), (.58, .10), (.70, .26), (.80, .60), (.90, .92), (.98, 1), (1.06, .80), (1.15, .45));
            var outwards = Times("Outwards", Mad("With the cap", capPart, cap, Mad("With the stem", stemPart, stem, Times("With the foot", footPart, foot))), Table("Its own distance", at => Uneven(at, 4, .90, 1.03)));
            var part = Along("Part of the height", way, (0, .06), (.10, .08), (.20, .15), (.36, .37), (.55, .69), (.67, .92), (.76, 1.0), (.85, .98), (.95, .83), (1.04, .70), (1.15, .62));
            var height = Max("Height", Times("Height on the way", Times("Of the whole height", part, high), Table("Its own height", at => Uneven(at, 5, .96, 1.05))), Times("Not into the ground", size, .5));

            Begin("The end", "The inside tears first, the rim and the stem last. The shreds drift outward and a little up, and grow: nothing draws in. A lump that is over dies.\n" +
                "内側が先に、縁と柱が最後にちぎれます。切れ端は外へ、少し上へ流れて広がります。中央へは集まりません。終わった塊は消えます。");
            var rim = Max("How late", Make("Min", "How near the rim", ("a", Make("Divide", "Part of the width", ("a", outwards), ("b", Mix("Width here", foot, cap, Make("Step", "Is it up in the cap?", ("a", height), ("b", Times("Below the cap", high, .45))))))), ("b", 1.0)), Times("The stem holds", stemPart, .8));
            var since = Less("Since it began", real, Mad("Begins", rim, rimLater, Mad("Begins inside", Table("Uneven", at => Uneven(at, 6, 0, 1)), unevenBy, starts)));
            var eaten = Ease("Eaten", Make("Divide", "Part of its end", ("a", since), ("b", takes)), 0, 1);
            var drift = Brake("Drift", 1.5, late);
            var low = Curve("On the ground", height, (.15, 1), (.65, 0));
            var drifts = Times("Slows down", Times("On the ground it goes further", Mad("How far", outwards, perMetre, outward), Mad("Further", low, .35, 1.0)), drift);
            var scatters = Times("Scatters", Mad("Scatters by", stemPart, .3, Mad("More outside", outwards, .22, .08)), Times("When it is thin", eaten, eaten));
            var farOut = Add("Outwards at last", outwards, Add("Drifts and scatters", drifts, scatters));
            var highUp = Mad("Height at last", Times("Drifts up", upward, Less("Not on the ground", 1.0, low)), drift, height);
            Set("size", Make("ScalarToVector2", "Size of the lump", ("a", Times("Size at last", size, Mad("Swells", drift, grows, 1.0)))));
            // Under the edge a lump is hidden, and the way ends there. Once the smoke tears, the flow stands and none goes this way any more.
            var under = Make("Step", "Gone under the edge", ("a", Mad("Only before the tearing", late, -20.0, way)), ("b", 1.14));
            Set("life", Times("Dies when it is over", Times("Neither over nor under the edge", Make("Step", "Not over yet?", ("a", takes), ("b", since)), Less("Not under the edge", 1.0, under)), 1e3));

            Begin("Place and roll", "Out from the middle in its own direction. It rolls about the line across that direction: up inside, down outside.\nTurn turns the whole smoke.\n中央から自分の向きへ外に出ます。その向きと直交する線を軸に巻きます。内側で上へ、外側で下へ回ります。Turn は煙全体を回します。");
            var turn = Make("CpuParticleInputFloat", "Turn");
            Turn = turn.Node;
            var direction = Add("Direction", Table("Its own direction", at => at * 2.39996 % Math.Tau + Uneven(at, 2, -.25, .25)), Add("Turned", Chance("A little beside", -.04, .04, 2), turn));
            (_cos, _sin, _matrix) = (Make("Cos", "Direction, X", ("a", direction)), Make("Sin", "Direction, Z", ("a", direction)), Emitter());
            Set("position", Make("TransformPoint", "In the world", ("matrix", _matrix), ("point", Way("Place in the smoke", farOut, highUp))));
            var axis = Make("TransformDirection", "Axis in the world", ("matrix", _matrix), ("direction", Make("ComposeVector3", "Across its direction", ("x", _sin), ("y", 0.0), ("z", Times("Minus X", _cos, -1.0)))));
            var rolled = Times("Rolled", Mad("How much it rolls", burning, .6, .58), Mad("With the way", way, 4.2, Times("And with the time", now, .5)));
            Set("orientation", Make("QuaternionAxisAngle", "Roll", ("axis", axis), ("angle", Times("Roll in degrees", rolled, 180 / Math.PI))));

            Begin("Way to the fire", "Which way the fire is, and how hot it is here.\n火がどちらにあるか、ここがどれだけ熱いかです。");
            var fireAt = Make("Min", "Not into the cap", ("a", Held("Nearest height of the fire", Less("A little lower", highUp, .1), .3, 1.5)), ("b", Times("Top of the fire", high, .62)));
            var toFire = Way("Way to the fire", Times("Back to the middle", farOut, -1.0), Less("Up or down to it", fireAt, highUp));
            var strength = Times("Strength of the fire", hot, Mad("Harder, brighter", burning, .45, .75));
            var heat = Times("Heat", Times("Heat here", strength, Make("Exp", "Falls off", ("a", Mad("With the distance", Make("LengthVector3", "How far", ("a", toFire)), -1.6, .40)))),
                Less("The foot cools first", 1.0, Times("Foot cools", Ease("After the burst", now, .35, .65), footPart)));
            var split = Make("BreakVector3", "Its three parts", ("a", Make("NormalizeVector3", "Only the direction", ("a", Make("TransformDirection", "To the fire, in the world", ("matrix", _matrix), ("direction", toFire))))));

            Begin("What the material gets", "Fire: the way to the fire and its heat. Lump: which side of the smoke it is on, how hard it still burns, how far it is eaten, and the edge of the light tone.\n" +
                "Fire は火への向きと熱です。Lump は煙のどちら側か、まだどれだけ燃えているか、どれだけ食べられたか、明るい色の境目です。");
            var up = Times("Upwards", Along("Looks up or down", way, (0, .35), (.35, .10), (.60, .5), (.77, 1.3), (.90, .6), (1.15, -.8)), Max("At least 0.25", outwards, .25));
            var side = Make("DotVector3", "On the light side?", ("a", Make("NormalizeVector3", "Out of the smoke", ("a", Make("TransformDirection", "Outwards in the world", ("matrix", _matrix), ("direction", Way("Out of its place", Max("At least 0.05", outwards, .05), up)))))), ("b", new[] { -.583, .758, -.292 }));
            var cools = Make("Min", "Cooled", ("a", Mad("Cools with the time", now, .09, Along("Cools on the way", way, (0, .24), (.30, .14), (.60, .24), (1.15, .48)))), ("b", 1.0));
            var burns = Held("Burns now", Times("Burning here", burning, Mad("Hottest at first", cools, -.38, 1.12)), 0, 1);
            Tell("Fire", Make("ComposeVector4", "Fire", ("r", new Pin(split.Node, "x")), ("g", new Pin(split.Node, "y")), ("b", new Pin(split.Node, "z")), ("a", heat)));
            Tell("Lump", Make("ComposeVector4", "Lump", ("r", side), ("g", burns), ("b", eaten), ("a", Mad("Edge of the light tone", burning, .24, .5))));
        }

        private Pin _matrix, _cos, _sin;
        private Pin Way(string name, Pin outwards, object up) => Make("ComposeVector3", name, ("x", Times(name + ", X", _cos, outwards)), ("y", up), ("z", Times(name + ", Z", _sin, outwards)));
    }

    // One particle system of the smoke: all its particles are there from the start, and its Update moves them.
    private static Guid SmokeSystem(Builder root, string name, int count, double life, Action<SmokeStage> move, Guid model, Guid material, Guid drawings, Guid burning, Guid turn)
    {
        var stage = new SmokeStage(count);
        move(stage);
        var spawn = new FireStage(false);
        spawn.Set("life", spawn.G.Add("Float", "Lifetime", ("value", "float", life)), null);
        spawn.Set("size", spawn.G.Add("FloatX2", "Size", ("value", "vector2", new[] { 0d, 0 })), null);
        var particle = new Builder();
        particle.AddChild("ParticleEmission", "Emission", ParticleEmission.Create(Guid.NewGuid(), 0, count).ChildGraph!);
        particle.AddChild("CpuParticleSpawn", "Spawn", spawn.G.Graph);
        particle.AddChild("CpuParticleUpdate", "Update", stage.Finish());
        Guid modelPin = particle.Add("CpuParticleInputModel", "Model"), materialPin = particle.Add("CpuParticleInputMaterial", "Material");
        var draw = particle.Add("CpuParticleModelDraw", "CPU Model Renderer");
        particle.Replace(draw, AsLargeAsItsSize(particle.Node(draw)));
        particle.Wire(modelPin, draw, "model", "value");
        particle.Wire(materialPin, draw, "material", "value");
        var system = root.AddChild("CpuParticle", name, particle.Graph, ("capacity", "int", count));
        root.Wire(model, system, CpuParticleSchema.PortId(modelPin), "value");
        root.Wire(material, system, CpuParticleSchema.PortId(materialPin), "value");
        root.Wire(drawings, system, CpuParticleSchema.PortId(stage.Drawings));
        root.Wire(burning, system, CpuParticleSchema.PortId(stage.Burning), "value");
        if (stage.Turn is { } turns) root.Wire(turn, system, CpuParticleSchema.PortId(turns), "value");
        return system;
    }

    private static GraphNodeSnapshot AsLargeAsItsSize(GraphNodeSnapshot renderer)
    {
        var graph = renderer.ChildGraph!;
        var output = graph.Nodes.Single(node => node.Kind.Value == RenderGraphSchema.OutputKind);
        var made = new Builder();
        Guid particle = made.Add("RenderParticle", "Render Particle: Size"), split = made.Add("BreakVector2", "Width"), scale = made.Add("ScalarToVector3", "As large as the Size");
        return renderer with { ChildGraph = graph with
        {
            Nodes = [.. graph.Nodes, made.Node(particle) with { X = output.X - 960, Y = output.Y + 530 }, made.Node(split) with { X = output.X - 640, Y = output.Y + 530 }, made.Node(scale) with { X = output.X - 320, Y = output.Y + 530 }],
            Connections = [.. graph.Connections, new(particle, split, "a", "size"), new(split, scale, "a", "x"), new(scale, output.Id, "scale", GraphNodeDefinition.Find(made.Node(scale).Kind)!.OutputPorts?.FirstOrDefault()?.Id)]
        } };
    }

    private static GraphSnapshot ToonSmoke()
    {
        var root = new Builder();
        Guid drawings = root.Add("Float", "Drawings a second", ("value", "float", 12d)), burning = root.Add("InputProperty", ToonSmokeBurning, ("name", "string", ToonSmokeBurning),
            ("valueType", "enum:1e309707-1fa0-4d38-aed9-42d000000001", 0), ("initialValue", "float", .7));
        // One smoke has 74 lumps in fixed places. Seen from another side at every play, it does not look like the last one.
        var turn = root.Add("RandomFloat", "Turned another way at every play", ("sampleIndex", "float", 1d), ("min", "float", 0d), ("max", "float", Math.Round(Math.Tau, 4)));
        var ball = root.AddChild("ProceduralModel", "Ball of fire", OneBall(16, 10));
        var lump = root.AddChild("ProceduralModel", "Lump", SmokeLumpModel());
        SmokeSystem(root, "Smoke", SmokeLumps, SmokeEnd.Last + .1, stage => stage.Smoke(), lump, root.AddProcedural("ProceduralMaterial", "Tones of the smoke", SmokeTones()), drawings, burning, turn);
        SmokeSystem(root, "Fire", 5, 2.3, stage => stage.Glow(), ball, root.AddProcedural("ProceduralMaterial", "Fire", FireTones()), drawings, burning, turn);
        root.Comment("CpuToonSmoke · the smoke of a drawn explosion, out of models (#468)\n" +
            "Smoke draws one lumpy ball for each of 74 particles, Fire five glowing balls inside. No force moves them: in Update every lump finds its place by its number and the time. All go the same way, one behind the other: along the ground, up the stem, over the top and down at the edge, so the smoke stays one body. After 2.5 s holes eat the lumps, the side towards the fire first, and the shreds drift outward.\n" +
            "Burning is an Input Property for the game: 0 is light dust without fire, 0.7 burning smoke, 1 heavy black smoke. Drawings a second lets the time stand still between two drawings: 12 looks drawn, 60 is smooth.\n" +
            "The light and the tones are painted in the material Tones of the smoke. They do not follow the lights of the scene.\n" +
            "手描き風の爆発の煙を、モデルで作っています。Smoke は 74 個の粒子ごとにでこぼこの玉を 1 つ、Fire は中で光る玉を 5 つ描きます。力では動かしていません。Update で、塊ごとに番号と時間から場所を決めています。すべての塊が、地面から柱、頂上、縁へと同じ道を並んで進むので、煙は 1 つのまとまりに見えます。2.5 秒からは穴が開いて、火に向いた側から先に消え、切れ端は外へ流れます。\n" +
            "Burning はゲームから変えられる Input Property です。0 は火のない軽い土ぼこり、0.7 は燃える煙、1 は重く黒い煙です。Drawings a second は 1 秒の絵の枚数です。12 なら手描き風に、60 ならなめらかに動きます。\n" +
            "光と色はマテリアル Tones of the smoke に描いてあります。シーンのライトには合わせて動きません。");
        // Another smoke at every play, from the game's own source of chance.
        return root.Graph with { Seed = SeedSetting.Saved(new(SeedSource.Shared)) };
    }

    private static GraphSnapshot OneBall(int around, int rings)
    {
        var graph = new Builder();
        graph.Wire(SmokeBall(graph, "Ball", 2, around, rings), graph.Add(ProceduralGeometryGraph.ResultKind, "Geometry Result"), "geometry", "value");
        return graph.Graph;
    }
    private static Guid SmokeBall(Builder graph, string name, double size, int around, int rings) => graph.Add("GeometryShape", name, ("shape", "string", "Sphere"),
        ("segmentsU", "int", around), ("segmentsV", "int", rings), ("size", "vector3", new[] { size, size, size }), ("pivotMode", "string", "Origin"));

    // A ball with ten balls on it, and on those six low domes: only the outer half of a dome is there, the inner one is never seen.
    private static GraphSnapshot SmokeLumpModel()
    {
        var graph = new Builder();
        Guid On(string name, double at, int around, int rings, double uneven, int seed, double from, double to, Guid one)
        {
            var places = graph.Add("GeometryNoise", name + ": uneven", ("amplitude", "float", uneven), ("frequency", "float", 1.7), ("seed", "int", seed));
            graph.Wire(SmokeBall(graph, name + ": places", at * 2, around, rings), places, "geometry", "value");
            var copies = graph.Add(ProceduralGeometryGraph.CopyKind, name, ("scaleFrom", "float", from), ("scaleTo", "float", to), ("rotationTo", "vector3", new[] { 0d, 360, 0 }), ("seed", "int", seed));
            graph.Wire(one, copies, "geometry", "value");
            graph.Wire(places, copies, "points", "value");
            return copies;
        }
        var lump = graph.Add(ProceduralGeometryGraph.MergeKind, "Lump");
        graph.Wire(SmokeBall(graph, "Middle", 1.36, 8, 6), lump, "geometry1", "value");
        graph.Wire(On("Larger balls", .58, 4, 3, .16, 5, .34, .62, SmokeBall(graph, "Larger balls: one", 2, 10, 7)), lump, "geometry2", "value");
        var dome = graph.Add("GeometryShape", "Small domes: one", ("shape", "string", "Hemisphere"), ("segmentsU", "int", 8), ("segmentsV", "int", 3),
            ("size", "vector3", new[] { 2d, 1.3, 2 }), ("capped", "bool", false), ("pivotMode", "string", "Origin"));
        graph.Wire(On("Small domes", .66, 4, 2, .08, 9, .22, .32, dome), lump, "geometry3", "value");
        graph.Wire(lump, graph.Add(ProceduralGeometryGraph.ResultKind, "Geometry Result"), "geometry", "value");
        return graph.Graph;
    }

    // White in the middle, yellow, then orange at the rim: hard edges, as the smoke has them.
    private static ProceduralRecipe FireTones()
    {
        var steps = new PictureSteps(71);
        var facing = steps.Add(ProceduralResourceSchema.FresnelKind, "Faces the camera", [], [1], "middle");
        return steps.Material(steps.Ramp("White, yellow, orange", facing, [(0, .96f, .5f, .09f, 1), (.45f, 1, .77f, .29f, 1), (.71f, 1, .95f, .72f, 1)], "step"), "opaque");
    }
    // Four tones with hard edges, by the side a point faces; the side towards a hot fire is yellow. At the end holes eat the lump, the side
    // towards the fire first. Nothing here follows the lights of the scene: the smoke is a drawing.
    private static (ProceduralRecipe, PictureSteps) SmokeTones()
    {
        var steps = new PictureSteps(69);
        uint Times(string name, uint a, uint b) => steps.Add(18, name, [a, b]);
        uint Plus(string name, uint a, uint b) => steps.Add(17, name, [a, b]);
        uint Less(string name, uint a, uint b) => steps.Add(19, name, [a, b]);
        uint Number(string name, float value) => steps.Add(1, name, [], [value, value, value, value]);
        uint Line(string name, uint at, float factor, float offset) => Plus(name, Times(name + ": times", at, Number(name + ": factor", factor)), Number(name + ": offset", offset));
        uint Edge(string name, uint at, float from) => steps.Add(26, name, [at], [from - .012f, from + .012f]);
        uint Of(string name, uint value, int channel) => steps.Add(28, name, [value], [channel]);
        // Dust, burning and heavy smoke, as one sees them on a screen.
        uint Tone(string name, uint at, double[] dust, double[] burning, double[] heavy)
        {
            static float Light(double seen) => (float)(seen / 255 <= .04045 ? seen / 255 / 12.92 : Math.Pow((seen / 255 + .055) / 1.055, 2.4));
            return steps.Ramp(name, at, [.. new[] { 0, .35, .7, .85, 1 }.Select(e =>
            {
                var seen = Enumerable.Range(0, 3).Select(c => Light(e < .7 ? dust[c] + (burning[c] - dust[c]) * e / .7 : burning[c] + (heavy[c] - burning[c]) * (e - .7) / .3)).ToArray();
                return ((float)e, seen[0], seen[1], seen[2], 1f);
            })], "linear");
        }

        steps.Block("Which way it faces", "To the light of the drawing, and to the fire.\n面の向きです。絵の中の光に向くか、火に向くかを調べます。");
        var faces = steps.Add(ProceduralResourceSchema.SurfaceNormalKind, "Surface Normal", [], mode: "world");
        uint fire = steps.ParticleValue("Fire", 4), lump = steps.ParticleValue("Lump", 4);
        var toFire = steps.Add(ProceduralResourceSchema.DotKind, "Faces the fire", [faces, fire], mode: "3");
        var toLight = steps.Add(ProceduralResourceSchema.DotKind, "Faces the light", [faces, steps.Add(1, "Where the light is", [], [-.583f, .758f, -.292f, 0])], mode: "3");
        var tone = Plus("Tone", Line("On the light side", toLight, .82f, 0), Times("And its side of the smoke", Of("Side", lump, 0), Number("Side counts", .30f)));

        steps.Block("The tones", "Light, body, dark and deep, each from its edge on. Burning makes them darker.\n明、中、暗、最暗の 4 色です。Burning で暗くなります。");
        var burns = Of("Burns", lump, 1);
        var light = Tone("Light", burns, [236, 227, 211], [186, 172, 163], [118, 106, 108]);
        var isLight = Edge("Is light", Less("Over the edge of the light tone", tone, Of("Edge of the light tone", lump, 3)), 0);
        var isBody = Edge("Is body", tone, -.12f);
        var isDark = Edge("Is dark", tone, -.80f);
        var colour = Plus("Light and body", Times("Light part", light, isLight), Times("Body part", Tone("Body", burns, [210, 197, 178], [94, 80, 86], [54, 46, 53]), Less("Only body", isBody, isLight)));
        colour = Plus("And dark", colour, Times("Dark part", Tone("Dark", burns, [176, 161, 146], [70, 58, 66], [32, 27, 34]), Less("Only dark", isDark, isBody)));
        colour = Plus("And deep", colour, Times("Deep part", Tone("Deep", burns, [142, 127, 117], [44, 36, 46], [18, 15, 21]), steps.Add(25, "Only deep", [isDark])));

        steps.Block("The light of the fire", "Yellow on the side towards the fire: the hotter, the more of it.\n火に向いた側の黄色です。熱いほど広がります。");
        var heat = Of("Heat", fire, 3);
        var warm = Line("Warm", toFire, .5f, .5f);
        var glows = Times("Glows", Edge("Warm enough", Plus("Warm and hot", warm, Line("By the heat", heat, .75f, 0)), 1.02f), steps.Add(26, "Hot enough", [heat], [.10f, .14f]));
        var bright = Times("Glows bright", Edge("Warm enough for it", Plus("Warm and very hot", warm, Line("By more heat", heat, .95f, 0)), 1.40f), steps.Add(26, "Very hot", [heat], [.49f, .51f]));
        var much = steps.Add(24, "How yellow", [Line("Yellow by the heat", heat, 2.4f, 0)]);
        var yellow = Plus("Orange over the light tone", Times("Light tone left", light, steps.Add(25, "Not yellow", [much])), Times("Orange part", steps.Add(1, "Orange", [], [.965f, .491f, .069f, 1]), much));
        yellow = Plus("With the bright spot", Times("Outside the bright spot", yellow, steps.Add(25, "Not bright", [bright])), Times("Bright spot", steps.Add(1, "Pale yellow", [], [1, .807f, .352f, 1]), bright));
        colour = Plus("Tones and fire", Times("Not in the fire's light", colour, steps.Add(25, "Does not glow", [glows])), Times("In the fire's light", yellow, glows));

        steps.Block("The holes", "Cells become holes as the lump is eaten. The side towards the fire is ahead of the other one.\n塊が食べられると、細胞の形の穴が開きます。火に向いた側が先です。");
        var eaten = Of("Eaten", lump, 2);
        var place = steps.Add(16, "Another place for each lump", [0, steps.Add(36, "Particle Seed", [])], [9, .5f]);
        var cells = Of("Cells", steps.Noise("Holes", "worleyF1", place, 3, 2, 7), 0);
        var ahead = Times("Ahead by", Times("Ahead on the side of the fire", toFire, steps.Add(24, "Not before it begins", [Line("Begins", eaten, 4, 0)])), Line("Even at the end", eaten, -.24f, .40f));
        var left = Less("What is left", Less("Not eaten yet", cells, steps.Curve("Eaten so far", eaten, (0, 0), (.15, .20), (.4, .31), (.7, .41), (.88, .54), (1, 1))), ahead);
        // Uneaten smoke has no hole at all: 1 on top until it begins.
        var whole = steps.Add(25, "Still whole", [steps.Add(24, "Has begun", [Line("Just begun", eaten, 400, -.4f)])]);
        var solid = steps.Add(24, "Solid", [Plus("Solid or eaten", Line("Cutoff at a half", left, 1, .5f), whole)]);
        var output = steps.Add(29, "Colour and holes", [colour, solid]);
        return (steps.Material(output, "masked") with { Cutoff = .5f, DoubleSided = false }, steps);
    }
}
