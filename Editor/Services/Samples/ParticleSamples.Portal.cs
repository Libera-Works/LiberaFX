using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;

namespace LiberaFx.Services.Samples;

// #557 ReferencePortal: a ring of sparks that opens, burns and closes in a loop. A few curves over the second of the loop (root graph) drive every
// layer: the ring's radius, how many sparks are born and how hard they are thrown. A spark is held on the circle for a moment and then let go, so it
// flies off along the tangent. The other place inside is one Procedural Material that is drawn as seen from the camera through a window.
public static partial class ParticleSamples
{
    private const double PortalHeight = 1.75, PortalRadius = 1.4, PortalLoop = 7.6, PortalCatches = .85;

    /// <summary>The output of a node, or a number.</summary>
    private readonly record struct Val(Guid Node, string? Port, double Number = 0)
    {
        public static implicit operator Val(double number) => new(Guid.Empty, null, number);
    }

    private sealed record PortalSparks(string Name, int Capacity, double Rate)
    {
        public (double Min, double Max) Life { get; init; }
        public (double Min, double Max) Held { get; init; }          // seconds on the circle before it flies off
        public (double Min, double Max) Speed { get; init; }         // around the circle, m/s
        public (double Min, double Max) Outward { get; init; }       // m/s
        public double Tuft { get; init; }                            // more outward speed in a tuft, m/s
        public double Scatter { get; init; } = .035;                 // place across the rim, as a part of the radius
        public double Width { get; init; } = .012;
        public double Stretch { get; init; } = 1;                    // length by speed
        public double Drag { get; init; } = .8;
        public double Gravity { get; init; } = -9.81;
        public double Noise { get; init; }
        public double Bounce { get; init; } = .35;
        public double Light { get; init; } = 1;
        public (double, double)[] Heat { get; init; } = [(0, 1), (1, 0)];
    }

    private static GraphSnapshot SparkPortal()
    {
        var root = new Builder();
        root.Block("The course of the loop", "One loop: a point of fire draws a small circle, the ring catches and widens, burns, and closes with a last throw of sparks. All layers read these curves.\n" +
            "1 周の流れです。火の点が小さな円を描き、輪に火がつき、広がって燃え、最後に火花を飛ばして閉じます。すべての層がこのカーブを読みます。");
        var second = Do(root, "Multiply", "Second of the loop", ("a", Do(root, "Fraction", "Part of the loop", ("a", Do(root, "Divide", "Loops so far", ("a", Do(root, "InstanceAge", "Seconds since the start")), ("b", PortalLoop))))), ("b", PortalLoop));
        Val Course(string name, params (double, double)[] keys) => PortalCurve(root, second, name, keys);
        var radius = Course("Radius", (0, .4), (PortalCatches, .4), (1, .5), (1.3, 1.2), (1.5, 1.5), (1.8, 1.38), (2.1, PortalRadius), (5.9, PortalRadius), (6.12, 1.47), (6.45, 1.02), (6.7, .38), (6.82, .03), (PortalLoop, .03));
        var rim = Course("Rim sparks", (0, .5), (.8, .55), (1, 1), (6.6, 1), (6.76, .5), (6.82, 0), (PortalLoop, 0));
        var thrown = Course("Thrown sparks", (0, .22), (.8, .25), (.95, 1.3), (1.3, 1.6), (1.7, 1.1), (2, 1), (5.9, 1), (6.25, 1.5), (6.65, 2.3), (6.77, 2.1), (6.83, 0), (PortalLoop, 0));
        var strength = Course("Throw", (0, .75), (.8, .8), (1, 1.25), (1.5, 1.25), (1.9, 1), (6, 1), (6.5, 1.2), (6.78, 1.6), (PortalLoop, 1));
        var glow = Course("Glow of the rim", (0, 0), (.8, 0), (1.1, 1), (1.5, 1.35), (2, 1), (6.1, 1), (6.6, 1.5), (6.84, 0), (PortalLoop, 0));
        var fire = Course("Light of the fire", (0, .12), (.8, .25), (1.1, 1), (1.5, 1.4), (2, 1), (6.1, 1), (6.7, 1.3), (6.9, .25), (7.4, 0), (PortalLoop, 0));

        var opening = Course("Growth of the ring", (0, 0), (.9, 0), (1.1, 1.6), (1.35, 1.6), (1.55, 0), (PortalLoop, 0));
        var follows = Course("The rim follows the ring", (0, 0), (.9, 0), (1.1, 1.6), (1.35, 1.6), (1.55, 0), (6.1, 0), (6.4, -2), (6.6, -2.7), (6.8, -1.5), (6.9, 0), (PortalLoop, 0));
        var open = Course("Radius of the window", (0, .001), (.92, .001), (1.05, .5), (1.3, 1.17), (1.5, 1.47), (1.8, 1.36), (2.1, PortalRadius), (5.9, PortalRadius), (6.12, 1.45), (6.45, 1.04), (6.7, .42), (6.82, .001), (PortalLoop, .001));
        PortalWindow(root, open);
        PortalRim(root, radius, glow);

        root.Block("Sparks", "Rim: a dense band that runs round the circle. Thrown: let go after a moment, so they fly off along the tangent, fall and bounce. Heavy: few, bright, long-lived.\n" +
            "Rim は円に沿って走る密な帯です。Thrown は少し回ってから放され、接線の向きに飛び、落ちて跳ねます。Heavy は数が少なく、明るく、長く残ります。");
        var spark = root.AddProcedural("ProceduralMaterial", "Spark material", GlowingLineMaterial.Create([1, .5f, .13f], sprite: true, cooling: true));
        void Layer(PortalSparks sparks, Val rate, Val grows)
        {
            var node = PortalSystem(root, sparks, spark, out var pins);
            Feed(root, node, pins.Second, second); Feed(root, node, pins.Radius, radius); Feed(root, node, pins.Throw, strength); Feed(root, node, pins.Growth, grows); Feed(root, node, pins.Rate, rate);
        }
        Layer(new("Rim", 4096, 9000)
        {
            Life = (.12, .36), Held = (.3, .6), Speed = (6.5, 10.5), Outward = (-.6, .5), Tuft = .8, Scatter = .045, Width = .009, Stretch = 3.4, Drag = 0, Gravity = -2, Light = .45,
            Heat = [(0, .95), (.5, .68), (1, .3)]
        }, rim, follows);
        Layer(new("Tufts", 12288, 15500)
        {
            Life = (.14, .52), Held = (0, .06), Speed = (3.6, 7.5), Outward = (-.4, 2.8), Tuft = 3.6, Scatter = .06, Width = .0085, Stretch = 4, Drag = 2.2, Noise = 16, Light = .5,
            Heat = [(0, .78), (.2, .5), (.6, .3), (1, 0)]
        }, thrown, opening);
        Layer(new("Thrown", 4096, 1100)
        {
            Life = (.5, 1.3), Held = (0, .2), Speed = (5, 10), Outward = (-.7, 1.6), Tuft = 3.6, Width = .010, Stretch = 2.4, Drag = 1.1, Noise = 9, Light = .6,
            Heat = [(0, .9), (.25, .6), (.6, .36), (.85, .16), (1, 0)]
        }, thrown, opening);
        Layer(new("Heavy", 1024, 170)
        {
            Life = (1.2, 2.2), Held = (0, .25), Speed = (4, 9), Outward = (-.5, 1.5), Tuft = 3, Width = .011, Stretch = 2.2, Drag = .5, Noise = 3, Bounce = .45, Light = .9,
            Heat = [(0, 1), (.4, .7), (.75, .42), (1, 0)]
        }, thrown, opening);
        PortalLights(root, radius, fire);
        root.Comment("Reference · Portal (looping)\nA ring of sparks.\n火花の輪のポータル。");
        return root.Graph;
    }

    // ---- small helpers -------------------------------------------------------------------------------------------------
    // Adds a node; numbers become its values and outputs its wires.
    private static Val Do(Builder graph, string kind, string name, params (string Pin, Val In)[] inputs)
    {
        var node = graph.Add(kind, name, [.. inputs.Where(input => input.In.Node == Guid.Empty).Select(input => (input.Pin, "float", (object)input.In.Number))]);
        foreach (var (pin, value) in inputs.Where(input => input.In.Node != Guid.Empty)) graph.Wire(value.Node, node, pin, value.Port);
        var plain = kind is "FloatFCurve" or "GroupInputFloat" or "CpuParticleInputFloat" or "Float" or "Time" || kind.StartsWith("ScalarTo", StringComparison.Ordinal) ||
            new[] { "Add", "Subtract", "Multiply", "Divide" }.Any(start => kind == start || kind.StartsWith(start + "Vector", StringComparison.Ordinal));
        return new(node, plain ? null : "value");
    }

    private static Val PortalCurve(Builder graph, Val time, string name, params (double Time, double Value)[] keys)
    {
        // Rounded by the slope between the neighbours, flat at a peak.
        double Slope(int at)
        {
            if (at == 0 || at == keys.Length - 1) return 0;
            var (before, after) = ((keys[at].Value - keys[at - 1].Value) / (keys[at].Time - keys[at - 1].Time), (keys[at + 1].Value - keys[at].Value) / (keys[at + 1].Time - keys[at].Time));
            return before * after <= 0 ? 0 : 2 * before * after / (before + after);
        }
        var curve = graph.AddCurve(name, new FCurveSnapshot([.. keys.Select((key, at) => new FCurveKey(Guid.NewGuid(), key.Time, key.Value, Math.Round(Slope(at), 4), Math.Round(Slope(at), 4), CurveInterpolation.Cubic))]));
        graph.Wire(time.Node, curve, "time", time.Port);
        return new(curve, null);
    }

    private static void Feed(Builder root, Guid node, string pin, Val value) => root.Wire(value.Node, node, pin, value.Port);

    // A number of particles per second, times what the container's pin says.
    private static (GraphSnapshot Graph, string Pin) PortalEmission(double rate)
    {
        var emission = new Builder();
        var share = Do(emission, "GroupInputFloat", "Share of the rate", ("value", 1));
        var total = Do(emission, "EmitterRate", "New sparks", ("rate", Do(emission, "Multiply", "Per second", ("a", share), ("b", rate))));
        emission.Wire(total.Node, emission.Add("GroupOutputFloat", "Spawn requests"), null, "value");
        return (emission.Graph, ParticleEmission.PortId(share.Node));
    }

    // ---- sparks --------------------------------------------------------------------------------------------------------
    private static Guid PortalSystem(Builder root, PortalSparks sparks, Guid material, out (string Second, string Radius, string Throw, string Growth, string Rate) pins)
    {
        var spawn = new FireStage(update: false);
        var g = spawn.G;
        Val Rand(string name, double sample, double min, double max) => new(spawn.Random(name, sample, min, max), "value");
        g.Block("Where on the ring", "At first only behind the point that draws the circle, later everywhere. Two waves that run along push the sparks into clumps and leave gaps.\n" +
            "はじめは円を描く点の後ろだけ、火がついたら全体です。回る 2 つの波が、火花を固まりとすき間に分けます。");
        var second = Do(g, "CpuParticleInputFloat", "Second of the loop");
        var radius = Do(g, "CpuParticleInputFloat", "Radius");
        var hard = Do(g, "CpuParticleInputFloat", "Throw");
        var grows = Do(g, "CpuParticleInputFloat", "Growth of the ring");
        var head = Do(g, "Multiply", "Turns drawn", ("a", second), ("b", 1.45));
        var reach = Do(g, "Min", "Part of the circle", ("a", head), ("b", 1));
        var even = Do(g, "Smoothstep", "The ring has caught", ("a", second), ("b", PortalCatches - .15), ("c", PortalCatches + .15));
        var near = Do(g, "Pow", "Most near the point", ("a", Rand("Anywhere", 1, 0, 1)), ("b", Do(g, "Lerp", "How near", ("a", 3.5), ("b", 1), ("c", even))));
        var back = Do(g, "Multiply", "Turns behind the point", ("a", near), ("b", reach));
        var turn = Do(g, "Mad", "Angle", ("a", Do(g, "Subtract", "Turns", ("a", head), ("b", back))), ("b", Math.Tau), ("c", Math.PI / 2));
        Val Wave(string name, int count, double run, double much) => Do(g, "Multiply", name, ("a", Do(g, "Sin", name + ": wave", ("a",
            Do(g, "Add", name + ": place", ("a", Do(g, "Multiply", name + ": around", ("a", turn), ("b", count))), ("b", Do(g, "Multiply", name + ": runs", ("a", second), ("b", run))))))), ("b", much));
        var angle = Do(g, "Add", "Angle in clumps", ("a", Do(g, "Add", "With large clumps", ("a", turn), ("b", Wave("Large clumps", 2, -5, .3)))), ("b", Wave("Small clumps", 7, -20, .09)));
        var (cos, sin) = (Do(g, "Cos", "Cos", ("a", angle)), Do(g, "Sin", "Sin", ("a", angle)));

        g.Block("Tufts", "A noise that turns with the ring: above 0 the sparks live longer and are thrown further out, below 0 they are short.\n輪といっしょに回るノイズです。0 より大きい所では火花が長く生き、遠くへ飛びます。");
        var turned = Do(g, "Add", "Turns with the ring", ("a", angle), ("b", Do(g, "Multiply", "Own turn", ("a", second), ("b", -2.2))));
        var place = Do(g, "ComposeVector3", "Place in the noise", ("x", Do(g, "Multiply", "Noise x", ("a", Do(g, "Cos", "Turned cos", ("a", turned))), ("b", 1.9))),
            ("y", Do(g, "Multiply", "Noise y", ("a", Do(g, "Sin", "Turned sin", ("a", turned))), ("b", 1.9))), ("z", Do(g, "Multiply", "Noise over time", ("a", second), ("b", 1.7))));
        var tuft = Do(g, "Multiply", "Tuft", ("a", Do(g, "Fbm", "Tuft noise", ("position", place), ("octaves", 2))), ("b", 1.8));

        g.Block("Place and speed", "On the circle, moving along the tangent. Smaller ring, slower sparks.\n円の上から、接線の向きに動きます。輪が小さいほど遅くなります。");
        var across = Do(g, "Mad", "Across the rim", ("a", tuft), ("b", .06), ("c", Do(g, "Add", "1 + own", ("a", Do(g, "Multiply", "Two random numbers", ("a", Rand("Off the line", 2, -1, 1)), ("b", Rand("How far off", 3, 0, sparks.Scatter * 2)))), ("b", 1))));
        var distance = Do(g, "Multiply", "Distance from the middle", ("a", radius), ("b", across));
        var point = Do(g, "ComposeVector3", "On the ring", ("x", Do(g, "Multiply", "x", ("a", cos), ("b", distance))),
            ("y", Do(g, "Mad", "y", ("a", sin), ("b", distance), ("c", PortalHeight))), ("z", Rand("In depth", 4, -.05, .05)));
        var speed = Do(g, "Multiply", "Speed around", ("a", Rand("Own speed", 5, sparks.Speed.Min, sparks.Speed.Max)),
            ("b", Do(g, "Multiply", "Throw by size", ("a", hard), ("b", Do(g, "Mad", "Slower when small", ("a", radius), ("b", .55 / PortalRadius), ("c", .45))))));
        var outward = Do(g, "Mad", "Speed outward", ("a", Do(g, "Max", "Only the tufts", ("a", tuft), ("b", 0))), ("b", sparks.Tuft), ("c", Rand("Own outward speed", 6, sparks.Outward.Min, sparks.Outward.Max)));
        var out2 = Do(g, "Mad", "Thrown outward", ("a", outward), ("b", hard), ("c", grows)); // with the ring while it widens
        Val Part(string name, Val along, Val away) => Do(g, "Add", name, ("a", along), ("b", away));
        var velocity = Do(g, "ComposeVector3", "Start velocity",
            ("x", Part("Velocity x", Do(g, "Multiply", "Tangent x", ("a", Do(g, "Multiply", "−Sin", ("a", sin), ("b", -1))), ("b", speed)), Do(g, "Multiply", "Outward x", ("a", cos), ("b", out2)))),
            ("y", Part("Velocity y", Do(g, "Multiply", "Tangent y", ("a", cos), ("b", speed)), Do(g, "Multiply", "Outward y", ("a", sin), ("b", out2)))), ("z", Rand("Velocity z", 7, -.7, .7)));
        spawn.AtEmitter(point.Node, velocity.Node);
        spawn.Set("life", Do(g, "Multiply", "Life", ("a", Rand("Own life", 8, sparks.Life.Min, sparks.Life.Max)), ("b", Do(g, "Mad", "Longer in a tuft", ("a", tuft), ("b", .6), ("c", 1)))).Node, null);
        spawn.Set("size", g.Add("FloatX2", "Width and length at rest", ("value", "vector2", new[] { sparks.Width, sparks.Width })), null);
        spawn.Set("color", g.Add("Color", "Color", ("value", "color", new[] { sparks.Light, sparks.Light, sparks.Light, 1 })), null);

        var update = new FireStage(update: true);
        var u = update.G;
        Val In(string port) => new(update.In, port);
        Val Times(string name, Val vector, Val number) => Do(u, "MultiplyVector3", name, ("a", vector), ("b", Do(u, "ScalarToVector3", name + " ×3", ("a", number))));
        u.Block("Held on the circle", "A pull to the middle, just strong enough for a circle (speed² ÷ distance). It ends after a moment, another one for each spark. Then the spark goes straight on.\n" +
            "円を回るのにちょうど足りる強さで中心へ引きます（速さ² ÷ 距離）。火花ごとに違う短い時間で終わり、そのあとは真っすぐ飛びます。");
        var emitter = u.Add("CpuParticleEmitterInput", "Emitter input");
        var middle = u.Add("TransformPoint", "Middle of the ring", ("point", "vector3", new[] { 0, PortalHeight, 0 })); u.Wire(emitter, middle, "matrix", "matrix");
        var toMiddle = Do(u, "SubtractVector3", "To the middle", ("a", new(middle, "value")), ("b", In("position")));
        var square = Do(u, "Max", "Distance²", ("a", Do(u, "DotVector3", "Distance × itself", ("a", toMiddle), ("b", toMiddle))), ("b", .002));
        var held = new Val(update.Random("Seconds held", 11, sparks.Held.Min, sparks.Held.Max), "value");
        var free = Do(u, "Smoothstep", "Let go", ("a", In("age")), ("b", held), ("c", Do(u, "Add", "Let go, end", ("a", held), ("b", .05))));
        var hold = Do(u, "Subtract", "Held", ("a", 1), ("b", free));
        var pull = Do(u, "Multiply", "Pull now", ("a", Do(u, "Divide", "Speed² ÷ distance²", ("a", Do(u, "DotVector3", "Speed²", ("a", In("velocity")), ("b", In("velocity")))), ("b", square))), ("b", hold));
        u.Block("Weight", "Gravity and drag, and a little noise so that no two fly alike. Gravity counts only when the spark is free.\n重力と空気の抵抗、それに少しのノイズです。重力は放されてから効きます。");
        var forces = Times("Pull to the middle", toMiddle, pull);
        var falls = Do(u, "ComposeVector3", "Falls", ("x", 0), ("y", Do(u, "Multiply", "Gravity", ("a", free), ("b", sparks.Gravity))), ("z", 0));
        forces = Do(u, "AddVector3", "Pull and gravity", ("a", forces), ("b", falls));
        if (sparks.Noise > 0)
        {
            var eddy = u.Add("MultiplyVector3", "Place in the eddies", ("b", "vector3", new[] { 1.4, 1.4, 1.4 })); u.Wire(update.In, eddy, "a", "position");
            var curl = Do(u, "CurlNoise", "Eddies", ("position", new(eddy, null)), ("octaves", 1));
            forces = Do(u, "AddVector3", "All forces", ("a", forces), ("b", Times("Push of the eddies", curl, Do(u, "Multiply", "Only when free", ("a", free), ("b", sparks.Noise)))));
        }
        var slower = Do(u, "Subtract", "What drag leaves", ("a", 1), ("b", Do(u, "Multiply", "Drag in this step", ("a", In("stepDelta")), ("b", sparks.Drag))));
        var step = u.Add("CpuParticleIntegrateMotion", "Move");
        u.Wire(update.In, step, "position", "position"); u.Wire(Times("Slower by drag", In("velocity"), slower).Node, step, "velocity");
        u.Wire(forces.Node, step, "acceleration"); u.Wire(update.In, step, "delta", "stepDelta");
        u.Block("Floor", "The floor is at the height of the effect.\n床はエフェクトの高さにあります。");
        var foot = u.Add("TransformPoint", "On the floor", ("point", "vector3", new[] { 0d, 0, 0 })); u.Wire(emitter, foot, "matrix", "matrix");
        var floor = u.Add("CollidePlane", "Floor", ("normal", "vector3", new[] { 0, 1d, 0 }), ("radius", "float", .012), ("bounce", "float", sparks.Bounce), ("friction", "float", .35));
        u.Wire(step, floor, "position", "position"); u.Wire(step, floor, "velocity", "velocity"); u.Wire(foot, floor, "point", "value");
        update.Set("position", floor, "value"); update.Set("velocity", floor, "velocity");
        u.Block("Cools down", "The heat is in the alpha: white and yellow, then orange, then dark red. The material makes the color from it.\n熱はアルファに入ります。白と黄色からオレンジ、暗い赤へ。色はマテリアルが作ります。");
        var heat = PortalCurve(u, Do(u, "Divide", "Age ÷ life", ("a", In("age")), ("b", In("life"))), "Heat", sparks.Heat);
        var warm = Do(u, "ComposeVector4", "Light, heat in the alpha", ("r", sparks.Light), ("g", sparks.Light), ("b", sparks.Light), ("a", heat));
        var color = u.Add("Vector4ToColor", "Color"); u.Wire(warm.Node, color, "a", "value");
        update.Set("color", color, null);
        var (emission, rate) = PortalEmission(sparks.Rate);
        var node = FireSystem(root, sparks.Name, sparks.Capacity, emission, spawn, update, material, sparks.Stretch);
        pins = (CpuParticleSchema.PortId(second.Node), CpuParticleSchema.PortId(radius.Node), CpuParticleSchema.PortId(hard.Node), CpuParticleSchema.PortId(grows.Node), rate);
        return node;
    }

    // ---- light ---------------------------------------------------------------------------------------------------------
    // Six points on the ring that nobody sees: each is a light and flickers by itself.
    private static void PortalLights(Builder root, Val radius, Val fire)
    {
        const int count = 6;
        root.Block("Light on the floor and the walls", "Six lights go round with the ring and flicker. Where an engine does not draw lights yet, only they are missing.\n" +
            "6 つの光が輪といっしょに回り、ゆらぎます。光をまだ描けないエンジンでは、これだけが出ません。");
        var spawn = new FireStage(update: false);
        spawn.AtEmitter(null, null);
        spawn.Init((1e6, 1e6), [.1, .1], 0, [1, 1, 1, 1]);
        spawn.Set("rotation", spawn.G.Add("CpuParticleSpawnIndex", "Which light"), "value"); // nothing is drawn at a light, so its rotation can carry the number
        var update = new FireStage(update: true);
        var u = update.G;
        var r = Do(u, "CpuParticleInputFloat", "Radius"); var strong = Do(u, "CpuParticleInputFloat", "Light");
        var age = new Val(update.In, "age");
        var number = new Val(update.In, "rotation");
        var turn = Do(u, "Mad", "Angle", ("a", number), ("b", Math.Tau / count), ("c", Do(u, "Multiply", "Goes round", ("a", age), ("b", 2.2))));
        var emitter = u.Add("CpuParticleEmitterInput", "Emitter input");
        var place = Do(u, "ComposeVector3", "On the ring", ("x", Do(u, "Multiply", "x", ("a", Do(u, "Cos", "Cos", ("a", turn))), ("b", r))),
            ("y", Do(u, "Mad", "y", ("a", Do(u, "Sin", "Sin", ("a", turn))), ("b", r), ("c", PortalHeight))), ("z", 0));
        var placed = u.Add("TransformPoint", "Place with the emitter"); u.Wire(place.Node, placed, "point", "value"); u.Wire(emitter, placed, "matrix", "matrix");
        update.Set("position", placed, "value");
        var noise = Do(u, "Fbm", "Flicker", ("position", Do(u, "ComposeVector3", "Own flicker", ("x", Do(u, "Multiply", "Quick", ("a", age), ("b", 7))), ("y", Do(u, "Multiply", "Far from the others", ("a", number), ("b", 3.7))), ("z", 0))), ("octaves", 2));
        var now = Do(u, "Multiply", "Light now", ("a", strong), ("b", Do(u, "Mad", "Between dark and bright", ("a", noise), ("b", .9), ("c", 1))));
        var warm = Do(u, "ComposeVector4", "Color of the fire", ("r", 1), ("g", .34), ("b", .06), ("a", now));
        var color = u.Add("Vector4ToColor", "Color"); u.Wire(warm.Node, color, "a", "value");
        update.Set("color", color, null);
        var particle = new Builder();
        particle.AddChild("ParticleEmission", "Emission", ParticleEmission.Create(Guid.NewGuid(), 0, count).ChildGraph!);
        particle.AddChild("CpuParticleSpawn", "Spawn", spawn.G.Graph);
        particle.AddChild("CpuParticleUpdate", "Update", u.Graph);
        particle.AddChild(LightRenderer.TypeName, "Light of the ring", PortalLightRender(brightness: 1.15, reach: 4.6));
        var node = root.AddChild("CpuParticle", "Fire light", particle.Graph, ("capacity", "int", count));
        Feed(root, node, CpuParticleSchema.PortId(r.Node), radius); Feed(root, node, CpuParticleSchema.PortId(strong.Node), fire);
    }

    private static GraphSnapshot PortalLightRender(double brightness, double reach)
    {
        var definition = GraphNodeDefinition.All.Single(item => item.TypeName == LightRenderer.TypeName);
        var card = RenderGraphSchema.WithDefault(new GraphNodeSnapshot(Guid.NewGuid(), definition.Kind, "Light", 0, 0, definition.PortType, definition.PortCategory));
        var edit = new RenderEdit(card.ChildGraph!);
        edit.Feed(edit.Add("Float", "Brightness", ("value", "float", brightness)), "brightness");
        edit.Feed(edit.Add("Float", "Radius (m)", ("value", "float", reach)), "radius");
        return edit.Graph;
    }

    // ---- the glowing band under the sparks -------------------------------------------------------------------------------
    private static void PortalRim(Builder root, Val radius, Val glow)
    {
        const double reach = 1.5; // half the side of the square, in radii
        root.Block("Glow of the rim", "A soft band of fire under the sparks. A noise that runs round makes it uneven.\n火花の下のやわらかい火の帯です。回るノイズで、むらを付けます。");
        var noise = root.AddProcedural("ProceduralTexture", "Fire noise", PortalNoise());
        var steps = new PictureSteps(0x81);
        var from = steps.Add(5, "From the middle", [0], [.5f, .5f, 2]);
        var polar = steps.Add(ProceduralResourceSchema.PolarUvKind, "Around and outward", [0], [.5f, .5f, 2]);
        uint Fire(string name, float around, float outward, int turns, float seconds) =>
            steps.Add(28, name, [steps.Texture(name + ": noise", steps.Add(ProceduralResourceSchema.ScrollUvKind, name + ": runs round", [steps.Add(3, name + ": size", [polar], [around, outward])], [turns, 0, seconds]))], [0]);
        var torn = steps.Add(17, "Two noises", [Fire("Large patches", 1, .5f, 4, 3.8f), Fire("Small patches", 3, 1.2f, 13, 3.8f)]);
        var band = steps.Lines("Across the band", from, false, (0, 0), (.54, 0), (.62, .05), (.65, .4), (.667, .75), (.695, .42), (.75, .16), (.84, .03), (.92, 0), (1, 0));
        var wide = steps.Add(18, "Uneven band", [band, steps.Lines("How uneven", steps.Add(18, "Half", [torn, steps.Add(1, "Half of both", [], [.5f, .5f, .5f, .5f])]), false, (0, .05), (.3, .12), (.5, .5), (.7, 1.1), (1, 1.5))]);
        var strong = steps.Add(1, "Strength", [], [1, 1, 1, 1]);
        var light = steps.Add(18, "Light", [wide, steps.Add(28, "Strength now", [strong], [0])]);
        var color = steps.Ramp("Color of the fire", steps.Add(18, "Into the ramp", [light, steps.Add(1, "÷ 2", [], [.5f, .5f, .5f, .5f])]), [(0, 0, 0, 0, 1), (.12f, .07f, .010f, .001f, 1), (.35f, .42f, .10f, .012f, 1), (.7f, 1.1f, .42f, .07f, 1), (1, 1.7f, .95f, .28f, 1)], "linear");
        var recipe = steps.Material(color, "additive");
        var pin = Expose(recipe, strong, 0);
        var material = root.AddProcedural("ProceduralMaterial", "Rim glow material", recipe);
        root.Wire(noise, material, "texture0", "value");
        Feed(root, material, MaterialPin(material, pin, 0), glow);
        PortalSquare(root, "Rim glow", radius, reach, material, 0);
    }

    private static ProceduralRecipe PortalNoise()
    {
        var steps = new PictureSteps(0x80);
        return steps.Result(steps.Lines("More contrast", steps.Noise("Fire", "fbm", 0, 4, 4, 5, 4, .55f), false, (0, 0), (.25, 0), (.75, 1), (1, 1)), 256);
    }

    // A square standing in the ring, `reach` radii to each side.
    private static void PortalSquare(Builder root, string name, Val radius, double reach, Guid material, double depth)
    {
        var side = Do(root, "Multiply", name + ": half side", ("a", radius), ("b", reach));
        var size = Do(root, "ComposeVector3", name + ": size", ("x", side), ("y", side), ("z", 1));
        var place = root.Add("Transform", name + ": place", ("position", "vector3", new[] { 0, PortalHeight, depth }));
        root.Wire(size.Node, place, "scale", "value");
        root.Wire(root.Add(OwnerMatrixLowering.KindName, "Owner Matrix"), place, "parent", "value");
        var draw = root.AddChild(DirectDrawSchema.KindName, name, DirectDrawSchema.CreateModelChild(out var modelPin, out var materialPin));
        root.Wire(root.AddProcedural("ProceduralModel", name + " square", new ProceduralRecipe { Shape = 14, SegmentsU = 1, SegmentsV = 1, Size = [2, 2, 1] }), draw, modelPin, "value");
        root.Wire(material, draw, materialPin, "value");
        root.Wire(place, draw, "drawMatrix", "value");
    }

    // ---- the other place -------------------------------------------------------------------------------------------------
    // The square is a window: the picture behind it is far away, so what a pixel shows depends on the way from the camera through it. For a camera at
    // (x, y) and `d` metres in front of the ring, a place p of the window looks along (p − (x, y)) ÷ d.
    private static void PortalWindow(Builder root, Val radius)
    {
        const double reach = 1.06;
        root.Block("Window to the other place", "Where the camera stands, seen from the ring. The material needs it to draw what lies behind the window, not a picture on it.\n" +
            "輪から見たカメラの位置です。窓に貼った絵ではなく、窓の向こうの景色を描くために、マテリアルが使います。");
        var camera = root.Add("CurrentCamera", "Current Camera");
        var eye = root.Add("DecomposeTransform", "Where the camera is"); root.Wire(camera, eye, "matrix", "matrix");
        var back = root.Add("MatrixInverse", "Into the space of the effect"); root.Wire(root.Add(OwnerMatrixLowering.KindName, "Owner Matrix"), back, "matrix", "value");
        var local = root.Add("TransformPoint", "Camera seen from the effect"); root.Wire(back, local, "matrix", "value"); root.Wire(eye, local, "point", "position");
        var parts = root.Add("BreakVector3", "Its three numbers"); root.Wire(local, parts, "a", "value");
        var away = Do(root, "Max", "Metres in front", ("a", Do(root, "Abs", "In front or behind", ("a", new(parts, "z")))), ("b", .3));
        var aside = Do(root, "Divide", "Look aside", ("a", Do(root, "Multiply", "−x", ("a", new(parts, "x")), ("b", -1))), ("b", away));
        var down = Do(root, "Divide", "Look down", ("a", Do(root, "Subtract", "Above the middle", ("a", new(parts, "y")), ("b", PortalHeight))), ("b", away));
        var wide = Do(root, "Multiply", "Width of the window", ("a", radius), ("b", 2 * reach));
        var far = Do(root, "Divide", "Far view", ("a", wide), ("b", away));
        var near = Do(root, "Add", "Near view", ("a", far), ("b", Do(root, "Divide", "Nearer things", ("a", wide), ("b", 14))));
        var noise = root.AddProcedural("ProceduralTexture", "Clouds, stars and ridges", PortalPlaceNoise());
        var recipe = PortalPlace(out var window);
        var material = root.AddProcedural("ProceduralMaterial", "The other place", recipe);
        root.Wire(noise, material, "texture0", "value");
        foreach (var (value, at) in new[] { (far, 0), (near, 1), (aside, 2), (down, 3) }) Feed(root, material, MaterialPin(material, window, at), value);
        PortalSquare(root, "Other place", radius, reach, material, .01);
    }

    // Red: soft clouds. Green: stars. Blue: a ragged noise for ridges.
    private static ProceduralRecipe PortalPlaceNoise()
    {
        var steps = new PictureSteps(0x82);
        var clouds = steps.Noise("Clouds", "fbm", 0, 5, 5, 3, 5, .5f);
        var stars = steps.Lines("Only the middle of a cell", steps.Noise("Stars", "worleyF1", 0, 26, 26, 8), false, (0, 1), (.03, .6), (.075, 0), (1, 0));
        var ridges = steps.Noise("Ridges", "ridged", 0, 4, 4, 12, 5, .5f);
        return steps.Result(steps.Add(41, "One in each color", [clouds, stars, ridges]), 512);
    }

    private static ProceduralRecipe PortalPlace(out Guid window)
    {
        var s = new PictureSteps(0x83);
        uint Number(double x, double y = 0, double z = 0, double w = 0, string name = "Number") => s.Add(1, name, [], [(float)x, (float)y, (float)z, (float)w]);
        uint Same(double value) => Number(value, value, value, value);
        uint Plus(string name, uint a, uint b) => s.Add(17, name, [a, b]);
        uint Times(string name, uint a, uint b) => s.Add(18, name, [a, b]);
        uint Less(string name, uint a, uint b) => s.Add(19, name, [a, b]);
        uint Channel(string name, uint of, int which) => s.Add(28, name, [of], [which]);
        uint Mix(string name, uint a, uint b, uint by) => Plus(name, Times(name + ": one", a, s.Add(25, name + ": rest", [by])), Times(name + ": other", b, by));

        // The window, bent a little at its edge.
        var from = s.Add(5, "From the middle", [0], [.5f, .5f, 2]);
        var place = Times("Bent at the edge", Times("Upright", Less("Place in the window", 0, Number(.5, .5)), Number(1, -1)), s.Curve("Bend", from, (0, 1), (.6, 1), (.8, .96), (1, .85)));
        var view = s.Add(1, "View", [], [.5f, .6f, 0, 0]);
        var aside = s.Add(40, "Look aside and down", [Channel("Aside", view, 2), Channel("Down", view, 3)]);
        var far = Plus("Far", Times("Far, wide", place, Channel("Far view", view, 0)), aside);
        var near = Plus("Near", Times("Near, wide", place, Channel("Near view", view, 1)), aside);
        uint Noise(string name, uint at, double across, double up, double x, double y, int turns = 0, float seconds = 60)
        {
            var uv = Plus(name + ": place", Times(name + ": size", at, Number(across, up)), Number(x, y));
            return s.Texture(name, turns == 0 ? uv : s.Add(ProceduralResourceSchema.ScrollUvKind, name + ": drifts", [uv], [turns, 0, seconds]));
        }

        var up = s.Add(4, "Height in the sky", [far], [0, -1, .5f]);
        var sky = s.Ramp("Night sky", up, [(.46f, .075f, .16f, .22f, 1), (.52f, .055f, .125f, .20f, 1), (.6f, .016f, .046f, .105f, 1), (.7f, .004f, .013f, .042f, 1), (1, .002f, .005f, .02f, 1)], "smooth");
        var stars = Channel("Stars", Noise("Star field", far, 2.1, 2.1, .1, .3), 1);
        sky = Plus("Sky with stars", sky, Times("Stars above", Times("Some brighter", stars, s.Curve("Few bright ones", Channel("Star brightness", Noise("Star groups", far, 5, 5, .4, .1), 0), (.35, .05), (.55, .4), (.72, 1.6))), s.Curve("More stars above", up, (.54, 0), (.62, .35), (.72, 1.1))));
        var moonAt = s.Add(5, "From the moon", [far], [.085f, -.12f, 4]);
        sky = Plus("Sky with moon", sky, Times("Moonlight", Number(.75, .9, 1, 0, "Color of the moon"), s.Lines("Moon and its halo", moonAt, false, (0, 1.3), (.052, 1.2), (.062, .22), (.1, .13), (.25, .05), (.6, .01), (1, 0))));
        var clouds = Channel("Clouds", Noise("Cloud noise", far, .55, 1.9, 0, .2, 1, 90), 0);
        sky = Mix("Sky with clouds", sky, s.Ramp("Color of the clouds", up, [(.5f, .06f, .12f, .17f, 1), (.7f, .012f, .028f, .06f, 1)], "linear"), Times("Cover", s.Curve("Torn clouds", clouds, (.45, 0), (.62, .55), (.8, .85)), Same(.9)));

        uint Ridge(uint behind, string name, uint at, double size, double x, double high, double foot, double soft, uint color)
        {
            var height = Channel(name + ": height", Noise(name, s.Add(3, name + ": only across", [at], [1, 0]), size, 0, x, x * 1.7), 2);
            var above = Plus(name + ": how far below", Times(name + ": high", height, Same(high)), Plus(name + ": foot", Same(foot), s.Add(4, name + ": down", [at], [0, 1, 0])));
            return Mix(name + " in front", behind, color, s.Add(26, name + ": edge", [above], [0, (float)soft]));
        }
        uint Misty(string name, uint at, (float, float, float) low, (float, float, float) high, float from2, float to) =>
            s.Ramp(name, s.Add(4, name + ": down", [at], [0, 1, .5f]), [(from2, high.Item1, high.Item2, high.Item3, 1), (to, low.Item1, low.Item2, low.Item3, 1)], "smooth");
        var scene = Ridge(sky, "Far mountains", far, 1.5, .13, .10, -.01, .004, Misty("Far mountains, in mist", far, (.075f, .155f, .215f), (.016f, .038f, .075f), .41f, .515f));
        scene = Ridge(scene, "Middle mountains", far, 1.1, .57, .11, -.075, .004, Misty("Middle mountains, in mist", far, (.040f, .09f, .13f), (.0045f, .011f, .024f), .47f, .60f));
        var ground = Misty("Near rocks", near, (.0015f, .0025f, .004f), (.003f, .006f, .011f), .6f, .8f);
        scene = Ridge(scene, "Near rocks", near, .8, .31, .15, -.235, .006, ground);
        // The fire of the ring on what is close to the edge.
        scene = Plus("Fire at the edge", scene, Times("Fire light", Number(.9, .24, .035), s.Curve("Near the ring", from, (.55, 0), (.8, .07), (.95, .45))));
        var edge = s.Lines("Edge of the window", Plus("Uneven edge", from, Times("How uneven", Less("Around 0", clouds, Same(.5)), Same(.12))), false, (0, 1), (.9, 1), (.97, 0), (1, 0));
        var recipe = s.Material(s.Add(29, "Only inside", [scene, edge]), "alpha");
        window = recipe.Operations[view - 1].Id;
        recipe.Operations[view - 1] = recipe.Operations[view - 1] with { Exposed = 15 };
        return recipe;
    }
}
