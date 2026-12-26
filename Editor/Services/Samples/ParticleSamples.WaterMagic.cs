using LiberaFx.Models.Graph;

namespace LiberaFx.Services.Samples;

// #489: a spell of water out of metaballs. Two bands draw a ring and melt into one ball; it trembles, draws in and bursts into threads,
// which tear into drops. Every ball finds its place by its number and the time, so the same formulas hold in every engine.
public static partial class ParticleSamples
{
    public const string WaterMagicName = "CpuWaterMagic", WaterBurstSignal = "WaterBurst";
    private const int WaterPerBand = 106, WaterLobes = 7, WaterThreads = 26, WaterPerThread = 14, WaterArms = 9;
    private const double WaterBurst = 3.95, WaterHigh = 1.55; // seconds, metres

    private sealed class WaterStage(int count) : NumberStage(count)
    {
        private Pin Abs(string name, object a) => Make("Abs", name, ("a", a));
        private Pin Sin(string name, object a) => Make("Sin", name, ("a", a));
        private Pin Cos(string name, object a) => Make("Cos", name, ("a", a));
        private Pin Min(string name, object a, object b) => Make("Min", name, ("a", a), ("b", b));
        private Pin Over(string name, object a, object b) => Make("Divide", name, ("a", a), ("b", b));
        private Pin From(string name, object a, object b) => Make("Step", name, ("a", a), ("b", b));
        private Pin Whole(string name, object a) => Make("Floor", name, ("a", a));
        // A value of its own for each number: always the same, and even over all of them.
        private Pin Own(string name, Pin number, int row) => Make("Fraction", name, ("a", Mad(name + ", so far", number, .754877666, Math.Round((row * .569840291 + .13) % 1, 6))));
        private Pin By(string name, Pin number, int many, Func<int, double> value)
        {
            var node = G.AddCurve(name, new([.. Enumerable.Range(0, many).Select(at => new FCurveKey(Guid.NewGuid(), at - .5, Math.Round(value(at), 5), 0, 0, CurveInterpolation.Constant))]));
            Home(node); Connect(number, node, "time");
            return new(node, null);
        }
        private Pin Emitter(string port) => (_emitter ??= Make("CpuParticleEmitterInput", "Emitter input")) with { Port = port };
        private Pin? _emitter;
        /// <summary>One angle for all balls of a play, given from outside: a Random node in here would give each ball its own.</summary>
        public Pin Turn => _turn ??= Make("CpuParticleInputFloat", "Turn");
        private Pin? _turn;
        private void Place(Pin x, Pin y, Pin z, Pin reach, Pin weight, Pin torn, Pin? life = null)
        {
            if (life is { } stays) Set("life", stays);
            Set("position", Make("TransformPoint", "In the world", ("matrix", Emitter("matrix")), ("point", Make("ComposeVector3", "Place", ("x", x), ("y", y), ("z", z)))));
            // The place comes through the matrix; the reach of a ball has to be told how large the owner is.
            var owner = Make("LengthVector3", "Size of the owner", ("a", Make("MatrixAxes", "Its axes", ("matrix", Emitter("matrix"))) with { Port = "xAxis" }));
            Set("size", Make("ComposeVector2", "Reach and weight", ("x", Times("Reach by the owner's size", reach, owner)), ("y", weight)));
            // Red: torn off. Green: how large, whatever the size of the owner; the material asks for it.
            Set("color", Make("Vector4ToColor", "Torn off and how large", ("a", Make("ComposeVector4", "Torn off and how large, as a colour", ("r", torn), ("g", reach), ("b", 1.0), ("a", 1.0)))));
        }

        public void Bands()
        {
            Begin("Which ball", "106 balls for each band, closer together where it is thin. The last seven are the ball in the middle.\n帯ごとに 106 個。細いところほど詰めて並べます。最後の 7 個は中央の玉です。");
            var number = Less("Number from 0", new Pin(Input, "id"), 1.0);
            var second = From("Second band", number, (double)WaterPerBand);
            var at = Mad("Number in the band", second, -(double)WaterPerBand, number);
            var along = WaterAlong();
            Pin u = By("How far along", at, WaterPerBand, k => along[k].U), gap = By("Way to the next", at, WaterPerBand, k => along[k].Step), body = By("Thickness along the band", at, WaterPerBand, k => along[k].Body);
            var heart = From("In the middle ball", number, 2.0 * WaterPerBand);
            var lobe = Mad("Number of the lobe", heart, -2.0 * WaterPerBand, number);

            Begin("Time", "0 s: the bands run in a ring. 1.9 s: they wind up. 3.05 s: they fall together. 3.95 s: the burst.\n0 秒: 帯が輪を描きます。1.9 秒: 巻き込みます。3.05 秒: ひとつに集まります。3.95 秒: 弾けます。");
            var t = new Pin(Input, "age");
            Pin gather = Ease("Winds up", t, 1.9, 2.8), fall = Ease("Falls together", t, 3.05, 3.55), gone = Ease("Gone into the ball", t, 3.4, 3.65);
            Pin come = Ease("The ball comes", t, 3.05, 3.5), wild = Ease("Trembles", t, 3.2, 3.8), draw = Ease("Draws in", t, 3.74, 3.93);

            Begin("Place on the band", "Around the middle on a circle that waves and tilts, then on a spiral.\n中央のまわりを、波打ち傾いた円で回り、やがて渦になります。");
            var turn = Mad("Turn of the head", second, Math.Round(Math.PI, 5), Add("Starts anywhere", Turn, Add("Turned so far", Times("Steady", t, 3.3), Times("Faster and faster", Times("Square of the time", t, t), Times("Not at first", Ease("Speeds up", t, 0, 3), .55)))));
            var length = Mad("Length of the band, as an angle", gather, 1.6, Times("Grows out", Ease("Growing", Mad("From a drop on", t, 1 / 1.7, .06), 0, 1), 4.6));
            var angle = Less("Angle", turn, Times("Behind the head", length, u));
            var flat = Less("Not yet wound", 1.0, gather);
            var orbit = Times("Distance from the middle", Mix("Ring or spiral", Mad("Ring", Sin("Uneven ring", Mad("Twice around", angle, 2.0, second)), .12, 1.22), Mad("Spiral", u, .66, .10), gather), Mad("Together", fall, -.93, 1.0));
            var tilt = Times("Tilt now", Mix("Tilt", .62, -.55, second), flat);
            var wave = Times("Wave", Sin("Three waves", Add("Waves run", Mad("Three around", angle, 3.0, second), Times("With the time", t, -2.0))), Times("Wave height", Mad("Calmer when wound", gather, -.75, 1.0), .17));
            Pin x = Times("X", orbit, Cos("Cosine", angle)), high = Mad("Up from the ring", Times("Tilted", tilt, orbit), Cos("Where it tilts", Add("Tilt angle", angle, second)), wave), deep = Times("Depth", Times("Orbit, a little flat", orbit, .95), Sin("Sine", angle));
            // The ring leans towards the viewer: 58 degrees.
            Pin y = Mad("Leaning, Y", high, .53, Times("Y from the depth", deep, -.848)), z = Mad("Leaning, Z", high, -.848, Times("Z from the depth", deep, -.53));

            Begin("Size on the band", "Bulges run along the band. The weight keeps the thickness when the balls stand closer than they need to.\nふくらみが帯を流れます。玉が詰まっても太さが変わらないよう、重みで調整します。");
            var bulge = Mad("Bulge", Sin("Bulges run", Add("Along and in time", Times("Along the band", Times("Nine", u, 9 / 4.6), length), Mad("Each band its own", second, 2.0, Times("Runs back", t, -5.0)))), .050, .135);
            var radius = Times("Radius", Add("At least 12 mm", Times("Falling", Times("Wound", Times("Bulge by the body", bulge, body), Mad("Thicker", gather, .15, 1.0)), Mad("Thinner", fall, -.15, 1.0)), .012), Less("Not yet gone", 1.0, gone));
            var reach = Times("Reach of the band", radius, Math.Round(1 / .574, 5));
            var weight = Min("At most 1.3", Over("Gap by what a full row has", Times("Gap in metres", Times("Gap as an angle", length, gap), Times("Round and wavy", orbit, 1.08)), Max("Not zero", Times("Full row", reach, .45), .01)), 1.3);

            Begin("The ball in the middle", "One ball with six lobes. They swing more and more, then all draw in just before the burst.\n六つのこぶが付いたひとつの玉。揺れが大きくなり、弾ける直前に縮みます。");
            (double X, double Y, double Z) Lobe(int h) { if (h == 0) return default; var (up, a) = (1 - 2 * (h - .5) / 6, (h - 1) * 2.39996); var f = Math.Sqrt(1 - up * up); return (f * Math.Cos(a), up, -f * Math.Sin(a)); }
            double Uneven(int h, int row) => (h * .754877666 + row * .569840291 + .13) % 1;
            var swing = Sin("Swings", Mad("Its own speed", t, By("Speed of the lobe", lobe, WaterLobes, h => 19 + 5 * Uneven(h, 1)), By("Start of the lobe", lobe, WaterLobes, h => 6.283 * Uneven(h, 2))));
            var far = Times("Lobe from the middle", Mad("Out and in", Times("Trembling now", swing, wild), .10, .205), Mad("Drawn in", draw, -.6, 1.0));
            var heartReach = Times("Reach of the ball", Times("Its size", By("One large, six small", lobe, WaterLobes, h => (h == 0 ? .30 : .115) / .4542), come), Mad("Smaller at last", draw, -.3, 1.0));

            Begin("Band or ball", "The first 212 are the bands, the rest the ball.\n最初の 212 個は帯、残りは玉です。");
            Pin Either(string name, Pin band, Func<int, double> way) => Mix(name, band, Times(name + " of the lobe", By(name + ": way of the lobe", lobe, WaterLobes, way), far), heart);
            Place(Either("X of the ball", x, h => Lobe(h).X), Either("Y of the ball", y, h => Lobe(h).Y), Either("Z of the ball", z, h => Lobe(h).Z),
                Mix("Reach", reach, heartReach, heart), Mix("Weight", weight, By("Weight of the lobe", lobe, WaterLobes, h => h == 0 ? 1 : .75), heart), Times("Never torn", heart, 0.0));
        }

        public void Splash()
        {
            Begin("Which thread", "26 threads of 14 balls. Balls that go to the same bead become one drop. The last ball is what is left in the middle.\n26 本の糸に 14 個ずつ。同じ粒へ向かう玉がひとつのしずくになります。最後の玉は中央の残りです。");
            var number = Less("Number from 0", new Pin(Input, "id"), 1.0);
            var core = From("Left in the middle", number, (double)(WaterThreads * WaterPerThread));
            var thread = Whole("Thread", Times("Thread so far", number, 1.0 / WaterPerThread + 1e-7));
            var along = Times("Part of the thread", Mad("Ball in the thread", thread, -(double)WaterPerThread, number), 1.0 / (WaterPerThread - 1));
            double Uneven(int i, int row) => (i * .754877666 + row * .569840291 + .13) % 1;
            var beads = By("Beads of the thread", thread, WaterThreads + 1, i => 2 + Math.Floor(3 * Uneven(i, 4)));
            var bead = Whole("Bead", Mad("Nearest bead", along, beads, .5));
            var at = Over("Place of the bead", bead, beads);
            var drop = Mad("Number of the drop", thread, 5.0, bead);
            // The balls of a drop are one ball in the end: the first of them stays, the others go.
            var first = Max("First of its drop", From("Another bead than the last ball", bead, Add("Bead of the last ball", Whole("Its bead", Mad("Nearest bead of it", along, beads, Mad("One ball back", beads, -1.0 / (WaterPerThread - 1), .5))), .5)), From("First of the thread", 1e-3, along));
            var end = From("First or last bead", Abs("From the middle bead", Mad("Twice", at, 2.0, -1.0)), .99);

            Begin("Time", "Seconds since the burst. Each thread starts a little later than the last, and tears at its own time.\n弾けてからの秒数。糸ごとに少しずつ遅れて出て、ちぎれる時間も違います。");
            var s = new Pin(Input, "age");
            var own = Max("Its own time", Less("Starts later", s, By("Later by", thread, WaterThreads + 1, i => .10 * Uneven(i, 7))), 0.0);
            var torn = Ease("Torn", Less("Tears later", s, By("Tears after", thread, WaterThreads + 1, i => .12 + .16 * Uneven(i, 3))), 0, .42);
            var opens = Ease("Arms open", s, .10, .75);
            var late = Ease("Drifts", s, 1.2, 3.4);
            var apart = Brake("Apart", 1.1, Less("After the tearing", s, .5));
            var over = Ease("Over", Less("Goes at its own time", s, Mad("When it goes", Own("Chance of the end", drop, 14), .9, 2.4)), 0, .5);

            Begin("Way of the thread", "The tip runs ahead, the root follows. The balls draw together into beads.\n先端が先に進み、根元が追います。玉は粒へ寄り集まります。");
            double Far(int i) => i % 5 == 0 ? 1.75 : .75 + .75 * Uneven(i, 2);
            double Thick(int i) => i % 5 == 0 ? .095 : .05 + .025 * Uneven(i, 5);
            var reaches = By("How far it flies", thread, WaterThreads + 1, Far);
            Pin tip = Mad("Tip", reaches, Brake("Tip flies", 3.6, own), .20), root = Mad("Root", Times("Root of the way", reaches, .56), Brake("Root follows", 1.9, own), .02);
            var place = Mix("Drawn to its bead", along, at, torn);
            // Once torn off, the inner drops go on outward and all of them spread, so that the middle becomes empty.
            var outward = Add("Outward", Mix("Between root and tip", root, tip, place), Times("Flies on", apart, Mad("Inner ones further", Less("From the tip", 1.0, at), .75, Times("By chance", Own("Chance outward", drop, 12), .25))));
            var bend = Times("Bent", Sin("Bends", Mad("Along the thread", place, 4.0, thread)), Times("Bends by", Min("Bends soon", Times("Twice the time", s, 2.0), 1.0), .13));
            var falls = Times("Falls", Mad("Weight of the drop", Own("Chance of the fall", drop, 13), .12, .14), Over("Falls slower later", Times("Square of the time", s, s), Mad("Air", s, .55, 1.0)));

            Begin("Place", "Out along its thread, a little to the side, down, and spread.\n糸に沿って外へ、少し横へ、下へ、そして散らばります。");
            (double X, double Y, double Z, double SideX, double SideZ) Way(int i)
            {
                var up = Math.Clamp(1 - 2 * (i + .5) / WaterThreads + .22 * (Uneven(i, 8) - .5), -.97, .97); var (f, a) = (Math.Sqrt(1 - up * up), i * 2.39996 + 1.1 * Uneven(i, 1));
                var (dx, dy, dz) = (f * Math.Cos(a), up * .75 + .12, f * Math.Sin(a)); var l = Math.Sqrt(dx * dx + dy * dy + dz * dz); (dx, dy, dz) = (dx / l, dy / l, dz / l);
                var (sx, sz) = (-dz + .01, dx); var w = Math.Sqrt(sx * sx + sz * sz); return (dx, dy, -dz, sx / w, -sz / w);
            }
            // At first the threads fly together in nine thick arms; then each goes its own way.
            (double X, double Y, double Z) Arm(int i)
            {
                var way = Way(i);
                return Enumerable.Range(0, WaterArms).Select(arm =>
                {
                    var up = 1 - 1.75 * (arm + .5) / WaterArms; var (f, a) = (Math.Sqrt(1 - up * up), arm * 2.39996 + .6); var (ax, ay, az) = (f * Math.Cos(a), up * .9 + .1, -f * Math.Sin(a)); var l = Math.Sqrt(ax * ax + ay * ay + az * az);
                    return (X: ax / l, Y: ay / l, Z: az / l);
                }).MaxBy(arm => arm.X * way.X + arm.Y * way.Y + arm.Z * way.Z);
            }
            Pin There(string name, Func<int, double> value) => By(name, thread, WaterThreads + 1, value);
            Pin Goes(string axis, Func<int, double> arm, Func<int, double> own) => Mix("Direction, " + axis, There("Of its arm, " + axis, arm), There("Of its own, " + axis, own), opens);
            Pin Spread(string name, int row, double sign) => Times(name, Mad(name + ": from the middle", Own(name + ": chance", drop, row), sign, -.5 * sign), apart);
            var outside = Less("Not the middle", 1.0, core);
            var x = Mad("X", outward, Goes("X", i => Arm(i).X, i => Way(i).X), Add("X aside", Mad("X bent", bend, There("Side, X", i => Way(i).SideX), Spread("Spread, X", 9, 1)), Times("Sways, X", Sin("Sway, X", Mad("Slow sway, X", s, 1.7, thread)), Times("Sways by, X", late, .03))));
            var y = Mad("Y", outward, Goes("Y", i => Arm(i).Y, i => Way(i).Y), Add("Y aside", Less("Y down", Spread("Spread, Y", 10, 1), falls), Times("Sways, Y", Sin("Sway, Y", Mad("Slow sway, Y", s, 1.3, Times("Each its own", thread, 2.0))), Times("Sways by, Y", late, .05))));
            var z = Mad("Z", outward, Goes("Z", i => Arm(i).Z, i => Way(i).Z), Mad("Z bent", bend, There("Side, Z", i => Way(i).SideZ), Spread("Spread, Z", 11, -1)));

            Begin("Size", "A thread at first, a drop at last. All balls of one drop share its weight.\n初めは糸、終わりはしずく。同じしずくの玉は重みを分け合います。");
            var thick = There("Thickness", Thick);
            var asDrop = Times("Drop now", Mix("Drop", Times("Bead", thick, Mad("Larger at the tip", From("At the tip", at, .99), .3, 1.35)), Times("Its own size", thick, Mad("Size by chance", Own("Chance of the size", drop, 6), .9, .6)), Ease("Settles", s, .7, 1.8)), Times("Drop left", Mad("Dries", late, -.4, 1.0), Less("Not over", 1.0, over)));
            var slim = Along("Thin at the tip", place, (0, 1), (.45, 1.12), (.8, .74), (1, .34));
            var asThread = Times("Thread", thick, Times("Thread by its place", slim, Mad("Thinner when open", opens, -.75, 1.9)));
            var reach = Over("Reach", Mix("Radius", asThread, asDrop, torn), Mix("What one sees of the reach", .574, .4542, torn));
            var row = Min("At most 1.5", Over("Gap by what a full row has", Times("Gap", Times("Gap in the thread", Less("Length", tip, root), 1.0 / (WaterPerThread - 1)), Less("Not torn", 1.0, torn)), Mad("Full row", reach, .45, .001)), 1.5);
            var share = Over("Share of the drop", Times("Torn, square", torn, torn), Times("Balls in it", Mad("Ends have half", end, -.5, 1.0), Over("Balls to a bead", WaterPerThread - 1.0, beads)));
            // The burst as a whole, turned about the upright axis.
            Pin cosine = Cos("Cosine of the turn", Turn), sine = Sin("Sine of the turn", Turn);
            (x, z) = (Mad("X turned", x, cosine, Times("X from Z", z, sine)), Less("Z turned", Times("Z from Z", z, cosine), Times("Z from X", x, sine)));
            Place(Times("X of the ball", x, outside), Times("Y of the ball", y, outside), Times("Z of the ball", z, outside),
                Mix("Reach of the ball", reach, Mad("Middle shrinks", Ease("Middle", s, 0, .5), -.21 / .4542, .21 / .4542), core), Mix("Weight", Add("Weight of the ball", row, share), 1.0, core), From("Is it torn?", torn, .999), Times("One ball for each drop", Less("Not in the way", 1.0, Times("Torn, but not the first", From("Torn off", torn, .999), Less("Not the first", 1.0, first))), 3.9));
        }
    }

    // Where the balls stand along a band: closer where it is thin. Way, step to the next, and how thick the band is there.
    private static (double U, double Step, double Body)[] WaterAlong()
    {
        const int fine = 4000;
        static double Body(double u) { var body = Math.Pow(Math.Max(0, Math.Sin(Math.PI * Math.Pow(u, .55))), .75); return u < .02 ? Math.Max(body, .25) : body; }
        var sum = new double[fine + 1];
        for (var at = 1; at <= fine; at++) sum[at] = sum[at - 1] + 1 / (.135 * Body((at - .5) / fine) + .024);
        var places = new double[WaterPerBand];
        for (int k = 0, at = 0; k < WaterPerBand; k++) { while (at < fine && sum[at] < sum[fine] * k / (WaterPerBand - 1)) at++; places[k] = at / (double)fine; }
        return [.. places.Select((u, k) => (u, (places[Math.Min(WaterPerBand - 1, k + 1)] - places[Math.Max(0, k - 1)]) / 2, Body(u)))];
    }

    private static Guid WaterSystem(Builder root, string name, int count, double starts, double life, Action<WaterStage> move, Guid turn, (Guid Bends, Guid Water) materials)
    {
        var stage = new WaterStage(count);
        move(stage);
        var spawn = new FireStage(false);
        spawn.Set("life", spawn.G.Add("Float", "Lifetime", ("value", "float", life)), null);
        spawn.Set("size", spawn.G.Add("FloatX2", "Size", ("value", "vector2", new[] { 0d, 0 })), null);
        var particle = new Builder();
        var emission = ParticleEmission.Create(Guid.NewGuid(), 0, count).ChildGraph!;
        if (starts > 0)
        {
            var wait = ParticleEmission.Node("Delay", Guid.NewGuid(), 280, 320, ("seconds", starts)) with { Name = "Wait for the burst" };
            emission = emission with { Nodes = [.. emission.Nodes, wait], Connections = [.. emission.Connections.Select(edge => edge.TargetPortId == "signal" ? edge with { SourceNodeId = wait.Id, SourcePortId = "then" } : edge),
                new(emission.Nodes.Single(node => node.Kind.Value == "EmissionStart").Id, wait.Id, "signal", "then")] };
        }
        particle.AddChild("ParticleEmission", "Emission", emission);
        particle.AddChild("CpuParticleSpawn", "Spawn", spawn.G.Graph);
        particle.AddChild("CpuParticleUpdate", "Update", stage.Finish());
        var kind = GraphNodeDefinition.All.Single(item => item.TypeName == "CpuParticleMetaballRenderer").Kind;
        var pins = new List<Guid>(); var models = new List<Guid>();
        var ball = starts > 0 ? particle.Add("CpuParticleInputModel", "Ball") : default;
        if (starts > 0) foreach (var (what, slot, order) in new[] { ("Drops bending", DistortionSlot, 0), ("Drops", (string?)null, 1) })
        {
            var draw = particle.Add("CpuParticleModelDraw", what);
            particle.Replace(draw, AsDrops(particle.Node(draw)));
            particle.Replace(draw, slot is null ? OrderOnly(particle.Node(draw), order) : SlotRenderer(particle.Node(draw), slot, null, order));
            var pin = particle.Add("CpuParticleInputMaterial", what); particle.Wire(pin, draw, "material", "value"); particle.Wire(ball, draw, "model", "value"); models.Add(pin);
        }
        foreach (var (what, slot, order) in new[] { ("Bending", DistortionSlot, 0), ("Water", (string?)null, 1) })
        {
            var edit = new RenderEdit(RenderGraphSchema.CreateDefault(kind));
            var split = edit.Add("BreakVector2", "Reach and weight"); edit.Wire(edit.Particle, split, "a", "size");
            edit.Feed(split, "radius", "x");
            edit.Feed(split, "weight", "y");
            WaterColour(edit);
            var pin = particle.Add("CpuParticleInputMaterial", what);
            var draw = particle.AddChild(kind.Value, what, edit.Graph, ("voxelSize", "float", .012), ("maxGridResolution", "int", 64));
            particle.Replace(draw, slot is null ? OrderOnly(particle.Node(draw), order) : SlotRenderer(particle.Node(draw), slot, null, order));
            particle.Wire(pin, draw, "material", "value"); pins.Add(pin);
        }
        var system = root.AddChild("CpuParticle", name, particle.Graph, ("capacity", "int", count));
        root.Wire(turn, system, CpuParticleSchema.PortId(stage.Turn.Node), "value");
        if (starts > 0)
        {
            var graph = new Builder();
            graph.Wire(graph.Add("GeometryShape", "Ball", ("shape", "string", "Sphere"), ("segmentsU", "int", 12), ("segmentsV", "int", 7), ("size", "vector3", new[] { 2d, 2, 2 }), ("pivotMode", "string", "Origin")), graph.Add(ProceduralGeometryGraph.ResultKind, "Geometry Result"), "geometry", "value");
            root.Wire(root.AddChild("ProceduralModel", "Ball", graph.Graph), system, CpuParticleSchema.PortId(ball), "value");
            root.Wire(materials.Bends, system, CpuParticleSchema.PortId(models[0]), "value"); root.Wire(materials.Water, system, CpuParticleSchema.PortId(models[1]), "value");
        }
        for (var at = 0; at < pins.Count; at++) root.Wire(at % 2 == 0 ? materials.Bends : materials.Water, system, CpuParticleSchema.PortId(pins[at]), "value");
        return system;
    }

    // How large a ball is without the size of the owner, 1 for 40 cm: large and small water look different.
    private static Guid WaterLarge(RenderEdit edit)
    {
        Guid asVector = edit.Add("ColorToVector4", "Colour of the ball"), parts = edit.Add("BreakVector4", "Green: how large"), large = edit.Add("Multiply", "How large, for the material", ("b", "float", 2.5));
        edit.Wire(edit.Particle, asVector, "a", "color"); edit.Wire(asVector, parts, "a"); edit.Wire(parts, large, "a", "y");
        return large;
    }

    // The colour tells the material how large the water is there, in alpha: the water fades with it.
    private static void WaterColour(RenderEdit edit)
    {
        // At most 1: a metaball keeps an alpha above 1, and the water would take light away from what is behind (#567).
        var large = edit.Add("Saturate", "At most all of it"); edit.Wire(WaterLarge(edit), large, "a");
        var colour = edit.Add("ComposeVector4", "Alpha: how large", ("r", "float", 1d), ("g", "float", 1d), ("b", "float", 1d)); edit.Wire(large, colour, "a", "value");
        var asColour = edit.Add("Vector4ToColor", "As a colour"); edit.Wire(colour, asColour, "a", "value"); edit.Feed(asColour, "color");
    }

    // The reach of a ball, or 0: threads are metaballs, and a drop that has come loose is a ball of its own.
    private static Guid WhenTorn(RenderEdit edit, Guid split, bool torn)
    {
        Guid asVector = edit.Add("ColorToVector4", "Colour"), parts = edit.Add("BreakVector4", "Red: torn off"), reach = edit.Add("Lerp", torn ? "Only when torn" : "Until it tears", (torn ? "a" : "b", "float", 0d));
        edit.Wire(edit.Particle, asVector, "a", "color"); edit.Wire(asVector, parts, "a"); edit.Wire(split, reach, torn ? "b" : "a", "x"); edit.Wire(parts, reach, "c", "x");
        var held = edit.Add("Multiply", "Reach here", ("b", "float", torn ? .4542 : 1d)); edit.Wire(reach, held, "a", "value");
        return held;
    }
    private static GraphNodeSnapshot AsDrops(GraphNodeSnapshot renderer)
    {
        var edit = new RenderEdit(renderer.ChildGraph!);
        var split = edit.Add("BreakVector2", "Reach and weight"); edit.Wire(edit.Particle, split, "a", "size");
        var scale = edit.Add("ScalarToVector3", "As large as the metaball was"); edit.Wire(WhenTorn(edit, split, true), scale, "a"); edit.Feed(scale, "scale");
        WaterColour(edit);
        return renderer with { ChildGraph = edit.Graph };
    }

    private static GraphSnapshot WaterMagic()
    {
        var root = new Builder();
        var materials = (root.AddProcedural("ProceduralMaterial", "Bends the picture", WaterBends()), root.AddProcedural("ProceduralMaterial", "Water", WaterLooks()));
        var middle = root.Add("Transform", "Middle of the spell", ("position", "vector3", new[] { 0, WaterHigh, 0 }));
        root.Wire(root.Add(OwnerMatrixLowering.KindName, "Owner Matrix"), middle, "parent", "value");
        var turn = root.Add("RandomFloat", "Another turn at each play", ("min", "float", 0d), ("max", "float", 6.28319));
        foreach (var system in new[]
        {
            WaterSystem(root, "Bands", 2 * WaterPerBand + WaterLobes, 0, WaterBurst + .01, stage => stage.Bands(), turn, materials),
            WaterSystem(root, "Splash", WaterThreads * WaterPerThread + 1, WaterBurst, 3.9, stage => stage.Splash(), turn, materials)
        }) root.Wire(middle, system, "emitterMatrix", "value");
        // The game hears the moment of the burst, to shake or break what stands there.
        Guid wait = root.Add("Delay", "Until the burst", ("seconds", "float", WaterBurst)), burst = root.Add("OutputSignal", WaterBurstSignal, ("name", "string", WaterBurstSignal));
        root.Wire(root.Add("OnStart", "On Start"), wait, "signal", "then"); root.Wire(wait, burst, "signal", "then");
        root.Comment("CpuWaterMagic · water that gathers and bursts, out of metaballs (#489)\n" +
            "Two bands draw a ring and melt into one ball. It trembles, draws in and bursts at 3.95 s into arms that tear into drops. No force moves the water: in Update every ball finds its place by its number and the time, so it looks the same at every frame rate. Bands is the water before the burst, Splash the water after it. A drop that has come loose is a small model, because hundreds of loose metaballs would need a much larger grid.\n" +
            "The water is where the effect is and as large as the effect: move and scale the owner to hit something. Middle of the spell lifts it 1.55 m above the owner; set it to 0 to have the ball on the owner itself. When it bursts, the game hears the signal WaterBurst. Another turn at each play makes one angle from the seed, so every play looks different and the same seed looks the same.\n" +
            "Each part is drawn twice: Bends the picture shifts what is behind the water, Water paints its body, the sky on its rim and the highlights. The highlights are painted, so they do not follow the lights of the scene.\n" +
            "メタボールで作った水の魔法です。2 本の帯が輪を描いて 1 つの玉にまとまり、ふるえて縮み、3.95 秒ではじけて、腕がちぎれてしずくになります。力では動かしていません。Update で、玉ごとに番号と時間から場所を決めています。だからフレームレートが変わっても同じ形です。Bands がはじける前、Splash がはじけた後の水です。ちぎれたしずくは小さなモデルです。ばらばらのメタボールが何百個もあると、とても大きな格子が必要になるからです。\n" +
            "水は、エフェクトを置いた場所に、その大きさで出ます。何かに当てるときは、オーナーを動かして拡大縮小します。Middle of the spell がオーナーの 1.55 m 上に持ち上げています。0 にすると、玉がオーナーの位置に来ます。はじけるとき、ゲームにシグナル WaterBurst が届きます。Another turn at each play はシードから角度を 1 つ作ります。だから再生のたびに違って見え、同じシードなら同じに見えます。\n" +
            "どちらも 2 回描いています。Bends the picture は水の後ろの絵をずらし、Water は水の色、ふちに映る空、ハイライトを塗ります。ハイライトは絵なので、シーンのライトには合わせて動きません。");
        return root.Graph with { Seed = new(SeedSource.Shared) };
    }

    // The way the surface faces in the picture: X right, Y up, Z towards the viewer.
    private static uint WaterFaces(PictureSteps steps) => steps.Add(ProceduralResourceSchema.SurfaceNormalKind, "Surface Normal", [], mode: "camera");
    private static uint WaterFacing(PictureSteps steps, string name, uint faces, float x, float y, float z) =>
        steps.Add(24, name + ": in front", [steps.Add(ProceduralResourceSchema.DotKind, name + ": faces it", [faces, steps.Add(1, name + ": place", [], [x, y, z, 0])], mode: "3")]);
    // Red moves the picture sideways, green up and down. The rim and the glint stay where they are.
    private static ProceduralRecipe WaterBends()
    {
        var steps = new PictureSteps(94);
        var faces = WaterFaces(steps);
        var still = steps.Add(25, "Not on the glint", [steps.Add(26, "Glint", [WaterFacing(steps, "Glint", faces, -.262f, .437f, .860f)], [.975f, .995f])]);
        var held = steps.Add(18, "Held", [still, steps.Add(26, "Not on the rim", [steps.Add(ProceduralResourceSchema.FresnelKind, "Middle", [], [1], "middle")], [.10f, .55f])]);
        // A thin thread shifts the picture less than a thick band, or one would see its neighbours in it.
        // The slot adds the shift as it is, whatever its alpha.
        var large = steps.Add(28, "How large", [steps.Add(37, "Colour", [])], [3]);
        held = steps.Add(18, "Less where it is thin", [held, steps.Add(18, "How thick", [large, steps.Add(26, "Thick enough", [large], [.05f, .85f])])]);
        var shift = steps.Add(18, "Not there", [steps.Add(18, "Shift", [faces, steps.Add(1, "How far", [], [.085f, -.11f, 0, 0])]), held]);
        return Shift(steps, steps.Add(17, "All of it", [shift, steps.Add(1, "Alpha 1", [], [0, 0, 0, 1])]));
    }
    private static ProceduralRecipe WaterLooks()
    {
        var steps = new PictureSteps(95);
        var faces = WaterFaces(steps);
        uint rim = steps.Add(ProceduralResourceSchema.FresnelKind, "Rim", [], [2.3f], "rim"), middle = steps.Add(ProceduralResourceSchema.FresnelKind, "Middle", [], [1], "middle");
        var large = steps.Add(28, "How large", [steps.Add(37, "Colour", [])], [3]);
        // Darker just inside the rim, clearer in the middle: that gives the water its body.
        var body = steps.Ramp("Body", middle, [(0, .06f, .13f, .18f, .46f), (.30f, .010f, .040f, .065f, .80f), (.62f, .018f, .085f, .125f, .52f), (1, .03f, .12f, .17f, .36f)], "linear");
        // A small drop is full: darkest in the middle, and its rim is a thin line. An empty middle with a bright rim would be a soap bubble.
        var full = steps.Ramp("Small drop", middle, [(0, .05f, .11f, .15f, .30f), (.35f, .018f, .070f, .100f, .62f), (1, .006f, .038f, .060f, .84f)], "linear");
        var broad = steps.Add(26, "Not a small drop", [large], [.35f, .95f]);
        body = steps.Add(17, "Small or large", [steps.Add(18, "Of a small drop", [full, steps.Add(25, "A small drop", [broad])]), steps.Add(18, "Of large water", [body, broad])]);
        var sky = steps.Ramp("Painted sky", steps.Add(28, "Upwards", [faces], [1]), [(0, .05f, .09f, .14f, .4f), (.35f, .34f, .50f, .64f, .8f), (.8f, .84f, 1, 1.12f, 1)], "linear");
        uint Glint(string name, float x, float y, float z, float power, float r, float g, float b) =>
            steps.Add(18, name, [steps.Add(23, name + ": small", [WaterFacing(steps, name, faces, x, y, z)], [power]), steps.Add(1, name + ": colour", [], [r, g, b, .8f])]);
        // One highlight on a small drop, a second and weaker one on large water.
        var glints = steps.Add(17, "Glints", [Glint("Glint", -.262f, .437f, .860f, 170, .86f, .92f, .97f), steps.Add(18, "Second, on large water", [Glint("Second glint", .34f, .31f, .888f, 60, .20f, .20f, .19f), broad])]);
        return steps.Material(steps.Add(17, "All", [steps.Add(17, "Water", [body, steps.Add(18, "Sky on the rim", [steps.Add(18, "Rim, less on small drops", [rim, steps.Add(17, "How much rim", [steps.Add(18, "More when large", [broad, steps.Add(1, "Up to all", [], [.62f, .62f, .62f, .62f])]), steps.Add(1, "At least", [], [.38f, .38f, .38f, .38f])])]), sky])]), glints]), "alpha") with { DoubleSided = false };
    }

    // The place in the draw order, and a material that shifts the picture behind it instead of painting.
    private static GraphNodeSnapshot OrderOnly(GraphNodeSnapshot node, int order) => node with { Parameters = [.. (node.Parameters ?? []).Where(p => p.Id != DrawOrder.OrderParameterId), new(DrawOrder.OrderParameterId, "int", System.Text.Json.JsonSerializer.SerializeToElement(order))] };
    private static ProceduralRecipe Shift(PictureSteps steps, uint shift) => steps.Material(shift, "additive") with { DoubleSided = false, OutputChannels = [new() { Register = shift, Channel = 0 }, new() { Register = shift, Channel = 1 }, new() { Register = shift, Channel = 2 }, new() { Register = shift, Channel = 3 }] };
}
