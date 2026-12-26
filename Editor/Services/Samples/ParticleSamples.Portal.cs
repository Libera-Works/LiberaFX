using System.Text.Json;
using LiberaFx.Converter.Cpu;
using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Gpu;

namespace LiberaFx.Services.Samples;

// #557 SparkPortal: a ring of sparks that opens, burns and closes in a loop. A few curves over the second of the loop (root graph) drive every
// layer: the ring's radius, how many sparks are born and how hard they are thrown. A spark is held on the circle for a moment and then let go, so it
// flies off along the tangent. The other place inside is one Procedural Material that is drawn as seen from the camera through a window.
public static partial class ParticleSamples
{
    public const string SparkPortalName = "SparkPortal";
    private const double PortalHeight = 1.75, PortalRadius = 1.4, PortalLoop = 7.6, PortalCatches = .85;

    /// <summary>The output of a node, or a number.</summary>
    private readonly record struct Val(Guid Node, string? Port, double Number = 0)
    {
        public static implicit operator Val(double number) => new(Guid.Empty, null, number);
    }

    private sealed record PortalSparks(string Name, int Capacity, double Rate)
    {
        public (double Min, double Max) Life { get; init; }
        public (double Min, double Max) Held { get; init; }          // seconds on the ring before it flies off
        public (double Min, double Max) Speed { get; init; }         // along the ring, m/s
        public (double Min, double Max) Outward { get; init; }       // m/s
        public double Tuft { get; init; }                            // more outward speed in a tuft, m/s
        public double Clump { get; init; } = 1;                      // how much the clumps take from the gaps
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

    /// <summary>The bent ring as the root graph computes it once a frame: r(φ) = Radius · (1 + First · (cos φ, sin φ, cos 2φ, sin 2φ) + Second · (cos 3φ, sin 3φ, cos 4φ, sin 4φ)),
    /// and out of its plane x · Lean.x + y · Lean.y + Radius · Lean.z · cos 2φ.</summary>
    private readonly record struct PortalShape(Val Radius, Val First, Val Second, Val LeanX, Val LeanY, Val Saddle);

    private static GraphSnapshot SparkPortal()
    {
        var root = new Builder();
        root.Block("The course of the loop", "One loop: a point of fire draws a small circle, the ring catches and widens, burns, and closes with a last throw of sparks. All layers read these curves.\n" +
            "1 周の流れです。火の点が小さな円を描き、輪に火がつき、広がって燃え、最後に火花を飛ばして閉じます。すべての層がこのカーブを読みます。");
        var age = Do(root, "InstanceAge", "Seconds since the start");
        var second = Do(root, "Multiply", "Second of the loop", ("a", Do(root, "Fraction", "Part of the loop", ("a", Do(root, "Divide", "Loops so far", ("a", age), ("b", PortalLoop))))), ("b", PortalLoop));
        Val Course(string name, params (double, double)[] keys) => PortalCurve(root, second, name, keys);
        var radius = Course("Radius", (0, .4), (PortalCatches, .4), (1, .5), (1.3, 1.2), (1.5, 1.5), (1.8, 1.38), (2.1, PortalRadius), (5.9, PortalRadius), (6.12, 1.47), (6.45, 1.02), (6.7, .38), (6.82, .03), (PortalLoop, .03));
        var rim = Course("Rim sparks", (0, .5), (.8, .55), (1, 1), (6.6, 1), (6.76, .5), (6.82, 0), (PortalLoop, 0));
        var thrown = Course("Thrown sparks", (0, .22), (.8, .25), (.95, 1.3), (1.3, 1.6), (1.7, 1.1), (2, 1), (5.9, 1), (6.25, 1.5), (6.65, 2.3), (6.77, 2.1), (6.83, 0), (PortalLoop, 0));
        var strength = Course("Throw", (0, .75), (.8, .8), (1, 1.25), (1.5, 1.25), (1.9, 1), (6, 1), (6.5, 1.2), (6.78, 1.6), (PortalLoop, 1));
        var glow = Course("Glow of the rim", (0, 0), (.8, 0), (1.1, 1), (1.5, 1.35), (2, 1), (6.1, 1), (6.6, 1.5), (6.84, 0), (PortalLoop, 0));
        var fire = Course("Light of the fire", (0, .12), (.8, .25), (1.1, 1), (1.5, 1.4), (2, 1), (6.1, 1), (6.7, 1.3), (6.9, .25), (7.4, 0), (PortalLoop, 0));
        var opening = Course("Growth of the ring", (0, 0), (.9, 0), (1.1, 1.6), (1.35, 1.6), (1.55, 0), (PortalLoop, 0));
        var shown = Course("Hole in the window", (0, 2), (1.1, 2), (1.18, 1.05), (1.75, -.5), (6.66, -.5), (6.76, 2), (PortalLoop, 2));
        var bright = Course("The other place gets bright", (0, .3), (1.2, .3), (1.9, 1), (6.4, 1), (6.75, .3), (PortalLoop, .3));

        root.Block("Bends of the ring", "Slow waves run round the ring and bend it, and it sags and leans a little. Wobble is how much: 0 is a circle, 1 is very soft. After it opens it springs back.\n" +
            "ゆっくりした波が輪を回って曲げ、輪は少したるみ、傾きます。Wobble がその強さです。0 は円、1 はとてもやわらかい輪です。開いたあとは、ばねのように揺れて落ち着きます。");
        var wobble = Do(root, "Multiply", "Wobble now", ("a", new(root.Add("InputProperty", "Wobble", ("name", "string", "Wobble"), ("initialValue", "float", .6)), "value")),
            ("b", Course("How soft the ring is", (0, .5), (.95, .8), (1.3, 1.5), (1.9, 1.35), (2.8, 1), (5.7, 1), (6.2, 1.5), (6.7, 1.8), (PortalLoop, .5))));
        var spring = Do(root, "Multiply", "Springs back", ("a", wobble), ("b", Course("Spring", (0, 0), (1.05, 0), (1.35, .13), (1.62, -.10), (1.9, .07), (2.2, -.045), (2.5, .025), (2.85, 0), (6, 0), (6.35, .07), (6.6, -.09), (6.8, 0), (PortalLoop, 0))));
        Val Turning(string name, double run, double sway, double hurry, double from) => Do(root, "Mad", name, ("a", age), ("b", run), ("c", Do(root, "Mad", name + ": by itself",
            ("a", Do(root, "Sin", name + ": sways", ("a", Do(root, "Multiply", name + ": time", ("a", age), ("b", hurry))))), ("b", sway), ("c", from))));
        // One lobe number: the wave runs round, and grows and shrinks.
        (Val Cos, Val Sin) Lobes(string name, double much, double run, double sway, double hurry, double from, double breath)
        {
            var at = Turning(name, run, sway, hurry, from);
            var size = Do(root, "Multiply", name + ": size", ("a", wobble), ("b", Do(root, "Mad", name + ": breathes", ("a", Do(root, "Sin", name + ": breath",
                ("a", Do(root, "Mad", name + ": breath time", ("a", age), ("b", breath), ("c", from * 1.7))))), ("b", much * .4), ("c", much * .7))));
            return (Do(root, "Multiply", name + ": cos", ("a", Do(root, "Cos", name + ": c", ("a", at))), ("b", size)), Do(root, "Multiply", name + ": sin", ("a", Do(root, "Sin", name + ": s", ("a", at))), ("b", size)));
        }
        var one = Lobes("1 lobe", .05, .9, .8, 1.3, .4, 1.1);
        var two = Lobes("2 lobes", .13, 1.05, .9, .8, 1.2, .9);
        var three = Lobes("3 lobes", .105, -1.35, 1.1, 1.1, 2.6, 1.35);
        var four = Lobes("4 lobes", .06, 2.1, 1.2, .9, 4.4, 1.9);
        Val Four(string name, Val x, Val y, Val z, Val w) => Do(root, "ComposeVector4", name, ("r", x), ("g", y), ("b", z), ("a", w));
        var shape = new PortalShape(radius,
            Four("Bends, 1 and 2 lobes", one.Cos, Do(root, "Mad", "Sags", ("a", wobble), ("b", -.05), ("c", one.Sin)), Do(root, "Subtract", "Springs, wide or high", ("a", two.Cos), ("b", spring)), two.Sin),
            Four("Bends, 3 and 4 lobes", three.Cos, three.Sin, four.Cos, four.Sin),
            Do(root, "Multiply", "Leans, x", ("a", wobble), ("b", Do(root, "Multiply", "Leans, x: how far", ("a", Do(root, "Sin", "Leans, x: slowly", ("a", Turning("Lean x", 1.1, .9, .7, .5)))), ("b", .19)))),
            Do(root, "Multiply", "Leans, y", ("a", wobble), ("b", Do(root, "Multiply", "Leans, y: how far", ("a", Do(root, "Sin", "Leans, y: slowly", ("a", Turning("Lean y", -.85, 1, .9, 2.1)))), ("b", .16)))),
            Do(root, "Multiply", "Twist", ("a", wobble), ("b", Do(root, "Multiply", "Twist: how far", ("a", Do(root, "Sin", "Twist: slowly", ("a", Turning("Twist now", 1.5, .8, 1.2, 3)))), ("b", .07)))));
        PortalWindow(root, shape, shown, bright);
        PortalRim(root, shape, glow);
        PortalRing(root, shape, second, strength, opening);

        root.Block("Sparks", "Rim: a dense band that runs along the ring. Tufts and Thrown: they leave it along its line, fall and bounce. Heavy: few, bright, long-lived.\n" +
            "Rim は輪に沿って走る密な帯です。Tufts と Thrown は輪の線の向きに離れ、落ちて跳ねます。Heavy は数が少なく、明るく、長く残ります。");
        var spark = root.AddProcedural("ProceduralMaterial", "Spark material", GlowingLineMaterial.Create([1, .5f, .13f], sprite: true, cooling: true));
        var tier = new Val(root.Add("Scalability", "Part of the GPU sparks by quality", ("low", "float", .4), ("medium", "float", .7), ("high", "float", 1d), ("ultra", "float", 1d), ("cinematic", "float", 1d)), "value");
        void Mass(PortalSparks sparks, Val rate)
        {
            rate = Do(root, "Multiply", sparks.Name + ": sparks for this quality", ("a", rate), ("b", tier));
            root.Wire(rate.Node, PortalGpuSystem(root, sparks, spark, out var pin), pin, rate.Port);
        }
        void Few(PortalSparks sparks, Val rate) => root.Wire(rate.Node, PortalSystem(root, sparks, spark, out var share), share, rate.Port);
        var rimSparks = new PortalSparks("Rim", 10240, 25000)
        {
            Life = (.12, .36), Held = (9, 9), Speed = (6.5, 10.5), Outward = (-.25, .3), Tuft = .5, Clump = 1.5, Scatter = .06, Width = .0085, Stretch = 3.4, Gravity = -2, Light = .3,
            Heat = [(0, .95), (.5, .68), (1, .3)]
        };
        var tufts = new PortalSparks("Tufts", 53248, 66000)
        {
            Life = (.14, .52), Held = (0, .05), Speed = (3.6, 7.5), Outward = (-.4, 2.8), Tuft = 4.6, Clump = 1.3, Scatter = .06, Width = .008, Stretch = 4, Drag = 2.2, Noise = 16, Light = .34,
            Heat = [(0, .78), (.2, .5), (.6, .3), (1, 0)]
        };
        var flying = new PortalSparks("Thrown", 8192, 2600)
        {
            Life = (.5, 1.3), Held = (0, .12), Speed = (5, 10), Outward = (-.7, 1.6), Tuft = 4.4, Clump = 1.3, Width = .010, Stretch = 2.4, Drag = 1.1, Noise = 9, Light = .55,
            Heat = [(0, .9), (.25, .6), (.6, .36), (.85, .16), (1, 0)]
        };
        Mass(rimSparks, rim);
        Mass(tufts, thrown);
        Mass(flying, thrown);
        // Where GPU particles are left out, these two alone still make a ring of sparks.
        Few(rimSparks with { Name = "Thin rim", Capacity = 2048, Rate = 3000, Width = .010, Light = .5, Scatter = .035 }, rim);
        Few(new("Heavy", 1024, 170)
        {
            Life = (1.2, 2.2), Held = (0, .12), Speed = (4, 9), Outward = (-.5, 1.5), Tuft = 3.6, Width = .011, Stretch = 2.2, Drag = .5, Noise = 3, Bounce = .45, Light = .9,
            Heat = [(0, 1), (.4, .7), (.75, .42), (1, 0)]
        }, thrown);
        PortalLights(root, fire);
        root.Comment("SparkPortal · a portal made of sparks (looping)\n" +
            "A point of fire draws a circle, the ring catches and widens, stays open and closes with a last throw of sparks. Most sparks are GPU particles; two small CPU layers keep the ring where GPU particles are left out. " +
            "The other place is one Procedural Material, drawn as seen from the camera.\n" +
            "Wobble (Input Property) is how soft the ring is: 0 is a circle, 1 is very soft.\n" +
            "火の点が円を描き、輪に火がついて広がり、開いたあと、最後に火花を飛ばして閉じます。火花のほとんどは GPU パーティクルです。GPU パーティクルが出ない環境では、CPU の小さな 2 層が輪を残します。向こうの景色は 1 つの Procedural Material で、カメラから見た窓として描きます。\n" +
            "Wobble（Input Property）が輪のやわらかさです。0 は円、1 はとてもやわらかい輪です。");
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

    // ---- the ring ------------------------------------------------------------------------------------------------------
    // Points on the bent ring that nobody sees. All sparks, on the CPU and on the GPU, and the lights read them, so the shape is computed in one place.
    // Position: the ring. Normal: along it. Color: how far it bends out, throw, growth, second of the loop. UV1 x: the radius.
    private const int PortalPoints = 64;
    private const string PortalPointSet = "Ring";

    private static void PortalRing(Builder root, PortalShape shape, Val second, Val hard, Val grows)
    {
        root.Block("Points of the ring", "64 points on the bent ring, computed once. Every spark and every light reads its place from them (Attribute Graph, Point Set \"Ring\").\n" +
            "Why particles that nobody sees: the graph of a GPU particle cannot take a value of the Effect Graph yet, but it can read a Point Set.\n" +
            "曲がった輪の上の 64 個の点で、計算は 1 回だけです。火花と光は、すべてここから位置を読みます（Attribute Graph の Point Set「Ring」）。\n" +
            "見えない粒を使う理由：GPU パーティクルのグラフは、Effect Graph の値をまだ受け取れません。Point Set なら読めます。");
        var spawn = new FireStage(update: false);
        spawn.G.Block("Place", "They start at the emitter; Update puts them on the ring.\nエミッターの位置で生まれ、Update が輪の上に置きます。");
        spawn.AtEmitter(null, null);
        spawn.Init((1e6, 1e6), [.1, .1], 0, [1, 1, 1, 1]);
        spawn.Set("rotation", spawn.G.Add("CpuParticleSpawnIndex", "Which point"), "value"); // nothing is drawn here, so the rotation can carry the number
        var update = new FireStage(update: true);
        var u = update.G;
        // Four pins of four numbers each.
        Val Pin(string name) => Do(u, "CpuParticleInputVector4", name) with { Port = null };
        var (course, first, more, leans) = (Pin("Radius, second, throw, growth"), Pin("Bends, 1 and 2 lobes"), Pin("Bends, 3 and 4 lobes"), Pin("Leans and twist"));
        Guid Parts(string name, Val four) { var parts = u.Add("BreakVector4", name); u.Wire(four.Node, parts, "a"); return parts; }

        u.Block("The bent curve", "How far each point bends out, and how steep the curve is there: waves with 1 to 4 lobes.\n点ごとに、輪がどれだけ外へ曲がっているかと、その傾きです。1〜4 個の山を持つ波を足します。");
        var turn = Do(u, "Multiply", "Angle", ("a", new(update.In, "rotation")), ("b", Math.Tau / PortalPoints));
        Val Wave(string kind, int count) => Do(u, kind, $"{kind} {count}", ("a", count == 1 ? turn : Do(u, "Multiply", $"{kind} {count}: angle", ("a", turn), ("b", count))));
        Val Times(string name, Val a, Val b) => Do(u, "Multiply", name, ("a", a), ("b", b));
        Val Four(string name, Val x, Val y, Val z, Val w) => Do(u, "ComposeVector4", name, ("r", x), ("g", y), ("b", z), ("a", w));
        Val Bent(string name, Val a, Val b) => Do(u, "Add", name, ("a", Do(u, "DotVector4", name + ": 1 and 2", ("a", first), ("b", a))), ("b", Do(u, "DotVector4", name + ": 3 and 4", ("a", more), ("b", b))));
        var (c, s, c2, s2, c3, s3, c4, s4) = (Wave("Cos", 1), Wave("Sin", 1), Wave("Cos", 2), Wave("Sin", 2), Wave("Cos", 3), Wave("Sin", 3), Wave("Cos", 4), Wave("Sin", 4));
        var bulge = Bent("Bends out", Four("Waves 1 and 2", c, s, c2, s2), Four("Waves 3 and 4", c3, s3, c4, s4));
        var slope = Bent("Slope", Four("Slopes 1 and 2", Times("−sin", s, -1), c, Times("−2 sin 2", s2, -2), Times("2 cos 2", c2, 2)),
            Four("Slopes 3 and 4", Times("−3 sin 3", s3, -3), Times("3 cos 3", c3, 3), Times("−4 sin 4", s4, -4), Times("4 cos 4", c4, 4)));
        u.Block("Place and direction", "The place on the ring, out of its plane too, and the direction along the ring.\n輪の上の位置（平面からのずれも含む）と、輪に沿った向きです。");
        var (numbers, lean) = (Parts("Course", course), Parts("Lean x, lean y, twist", leans));
        var (radius, leanX, leanY, twist) = (new Val(numbers, "x"), new Val(lean, "x"), new Val(lean, "y"), new Val(lean, "z"));
        var wide = Do(u, "Add", "1 + bend", ("a", bulge), ("b", 1));
        var far = Times("Distance from the middle", radius, wide);
        var (x, y) = (Times("x", c, far), Times("y", s, far));
        var depth = Do(u, "Mad", "Out of the plane", ("a", x), ("b", leanX), ("c", Do(u, "Mad", "Out of the plane, y", ("a", y), ("b", leanY), ("c", Times("Twisted", Times("Twist now", twist, radius), c2)))));
        var emitter = u.Add("CpuParticleEmitterInput", "Emitter input");
        var placed = u.Add("TransformPoint", "Place with the emitter"); u.Wire(emitter, placed, "matrix", "matrix");
        u.Wire(Do(u, "ComposeVector3", "On the ring", ("x", x), ("y", Do(u, "Add", "Height", ("a", y), ("b", PortalHeight))), ("z", depth)).Node, placed, "point", "value");
        update.Set("position", placed, "value");
        var along = u.Add("TransformDirection", "Turn with the emitter"); u.Wire(emitter, along, "matrix", "matrix");
        u.Wire(Do(u, "ComposeVector3", "Along the ring", ("x", Do(u, "Subtract", "Along x", ("a", Times("slope · cos", slope, c)), ("b", Times("bend · sin", wide, s)))),
            ("y", Do(u, "Mad", "Along y", ("a", slope), ("b", s), ("c", Times("bend · cos", wide, c)))), ("z", 0)).Node, along, "direction", "value");
        update.Set("velocity", along, "value");
        u.Block("Numbers for the sparks", "What the sparks read with the place: in the color and the size, because nobody sees these points.\n火花が位置といっしょに読む数です。点は見えないので、色とサイズに入れます。");
        var told = Parts("Course, for the sparks", course);
        var color = u.Add("Vector4ToColor", "Four numbers for the sparks"); u.Wire(Four("Bend, throw, growth, second", bulge, new(told, "z"), new(told, "w"), new(told, "y")).Node, color, "a", "value");
        update.Set("color", color, null);
        update.Set("size", Do(u, "ComposeVector2", "Radius for the sparks", ("x", new(told, "x")), ("y", new(told, "x"))).Node, "value");
        var particle = new Builder();
        particle.AddChild("ParticleEmission", "Emission", ParticleEmission.Create(Guid.NewGuid(), 0, PortalPoints).ChildGraph!);
        particle.AddChild("CpuParticleSpawn", "Spawn", spawn.G.StageInGroups);
        particle.AddChild("CpuParticleUpdate", "Update", u.StageInGroups);
        var node = root.AddChild("CpuParticle", "Points of the ring", particle.Graph, ("capacity", "int", PortalPoints));
        Val Together(string name, Val x, Val y, Val z, Val w) => Do(root, "ComposeVector4", name, ("r", x), ("g", y), ("b", z), ("a", w));
        foreach (var (pin, value) in new[] { (course, Together("Radius, second, throw, growth", shape.Radius, second, hard, grows)), (first, shape.First), (more, shape.Second),
            (leans, Together("Leans and twist", shape.LeanX, shape.LeanY, shape.Saddle, 0)) })
            Feed(root, node, CpuParticleSchema.PortId(pin.Node), value);
        var sets = new Builder();
        var points = sets.Add("PointSetParticles", "Points of the ring", ("system", "string", "Points of the ring"));
        sets.Wire(points, sets.Add(PointSetTable.OutputKind, "Ring", ("name", "string", PortalPointSet)), "model", "points");
        root.AddChild(GraphLayers.AttributeLayerKind, "Attribute Graph", sets.Graph);
    }

    // The ring at `turn` (1 = once round) in a stage of a CPU particle, between its two nearest points.
    private static (Val Position, Val Along, Val Numbers, Val Radius) OnRing(Builder g, string name, Val turn)
    {
        var at = Do(g, "Multiply", name + ": in points", ("a", Do(g, "Fraction", name + ": part of a turn", ("a", turn))), ("b", PortalPoints));
        var low = Do(g, "Floor", name + ": point before", ("a", at));
        Guid Read(string which, Val index)
        {
            var sample = g.Add("PointSetSample", name + ": " + which, ("pointSet", "string", PortalPointSet), ("domain", "string", "vertex"), ("indexMode", "string", "wrap"));
            g.Wire(index.Node, sample, "index", index.Port);
            var read = g.Add("PointSetRead", name + ": read " + which); g.Wire(sample, read, "location", "location");
            return read;
        }
        var (a, b) = (Read("before", low), Read("after", Do(g, "Add", name + ": point after", ("a", low), ("b", 1))));
        var part = Do(g, "Subtract", name + ": between", ("a", at), ("b", low));
        var numbers = g.Add("ColorToVector4", name + ": numbers"); g.Wire(a, numbers, "a", "Color");
        var four = g.Add("BreakVector4", name + ": bend, throw, growth, second"); g.Wire(numbers, four, "a");
        var size = g.Add("BreakVector2", name + ": radius"); g.Wire(a, size, "a", "UV1");
        return (Do(g, "LerpVector3", name + ": place", ("a", new(a, "Position")), ("b", new(b, "Position")), ("c", part)), Do(g, "LerpVector3", name + ": along", ("a", new(a, "Normal")), ("b", new(b, "Normal")), ("c", part)),
            new(four, "x"), new(size, "x"));
    }

    // How far along the ring (1 = once round), its line inside or outside of it, its two speeds, and its own brightness.
    private static readonly ParticleAttribute[] PortalKept = [new("Turn", "Float"), new("Line", "Float"), new("Along", "Float"), new("Out", "Float"), new("Bright", "Float")];

    // ---- sparks --------------------------------------------------------------------------------------------------------
    // While a spark is held it runs along the ring, on its own line a little inside or outside of it. Then it goes straight on, and falls.
    private static Guid PortalSystem(Builder root, PortalSparks sparks, Guid material, out string ratePin)
    {
        var spawn = new FireStage(update: false);
        var g = spawn.G;
        Val Rand(FireStage stage, string name, double sample, double min, double max) => new(stage.Random(name, sample, min, max), "value");
        Val Vector(Builder b, string kind, string name, Val a, Val c) => Do(b, kind, name, ("a", a), ("b", c));
        Val Times(Builder b, string name, Val vector, Val number) => Do(b, "MultiplyVector3", name, ("a", vector), ("b", Do(b, "ScalarToVector3", name + " ×3", ("a", number))));
        Val Middle(Builder b)
        {
            var middle = b.Add("TransformPoint", "Middle of the ring", ("point", "vector3", new[] { 0, PortalHeight, 0 })); b.Wire(b.Add("CpuParticleEmitterInput", "Emitter"), middle, "matrix", "matrix");
            return new(middle, "value");
        }
        // What a spark remembers of its place on the ring: custom attributes, which are pins of both stage cards.
        void Remembers(FireStage stage)
        {
            foreach (var card in new[] { stage.In, stage.Out }.Where(card => card != Guid.Empty))
                stage.G.Replace(card, stage.G.Node(card) with { Parameters = ParticleAttributeSchema.WithList(stage.G.Node(card).Parameters, PortalKept) });
        }
        static string Pin(string name) => ParticleAttributeSchema.PinId(name);
        void Keep(FireStage stage, string name, Val value) => stage.Set(Pin(name), value.Node, value.Port);
        Remembers(spawn);

        g.Block("Where on the ring", "At first only behind the point that draws the circle, later everywhere. Two waves that run along push the sparks into clumps and leave gaps.\n" +
            "はじめは円を描く点の後ろだけ、火がついたら全体です。回る 2 つの波が、火花を固まりとすき間に分けます。");
        var second = new Val(OnRing(g, "Any point", 0).Numbers.Node, "w");
        var head = Do(g, "Multiply", "Turns drawn", ("a", second), ("b", 1.45));
        var reach = Do(g, "Min", "Part of the circle", ("a", head), ("b", 1));
        var even = Do(g, "Smoothstep", "The ring has caught", ("a", second), ("b", PortalCatches - .15), ("c", PortalCatches + .15));
        var near = Do(g, "Pow", "Most near the point", ("a", Rand(spawn, "Anywhere", 1, 0, 1)), ("b", Do(g, "Lerp", "How near", ("a", 3.5), ("b", 1), ("c", even))));
        var turn = Do(g, "Mad", "Turn", ("a", near), ("b", Do(g, "Multiply", "Behind the point", ("a", reach), ("b", -1))), ("c", Do(g, "Add", "From the top", ("a", head), ("b", 1.25))));
        Val Wave(string name, int count, double run, double much) => Do(g, "Multiply", name, ("a", Do(g, "Sin", name + ": wave", ("a",
            Do(g, "Add", name + ": place", ("a", Do(g, "Multiply", name + ": around", ("a", turn), ("b", count * Math.Tau))), ("b", Do(g, "Multiply", name + ": runs", ("a", second), ("b", run))))))), ("b", much * sparks.Clump / Math.Tau));
        var clumped = Do(g, "Add", "Turn in clumps", ("a", Do(g, "Add", "With large clumps", ("a", turn), ("b", Wave("Large clumps", 2, -5, .3)))), ("b", Wave("Small clumps", 7, -20, .09)));
        var ring = OnRing(g, "Ring", clumped);
        Val Number(string port) => new(ring.Numbers.Node, port);

        g.Block("Tufts", "A noise that turns with the ring, and the places where the ring bends out: there the sparks live longer and are thrown further out. The tufts come and go.\n" +
            "輪といっしょに回るノイズと、輪が外へ曲がった所です。そこでは火花が長く生き、遠くへ飛びます。房は大きくなったり消えたりします。");
        var turned = Do(g, "Mad", "Turns with the ring", ("a", clumped), ("b", Math.Tau), ("c", Do(g, "Multiply", "Own turn", ("a", second), ("b", -2.2))));
        var place = Do(g, "ComposeVector3", "Place in the noise", ("x", Do(g, "Multiply", "Noise x", ("a", Do(g, "Cos", "Turned cos", ("a", turned))), ("b", 1.9))),
            ("y", Do(g, "Multiply", "Noise y", ("a", Do(g, "Sin", "Turned sin", ("a", turned))), ("b", 1.9))), ("z", Do(g, "Multiply", "Noise over time", ("a", second), ("b", 1.7))));
        var breath = Do(g, "Mad", "Breath", ("a", Do(g, "Sin", "Breathes", ("a", Do(g, "Multiply", "Breath time", ("a", second), ("b", 3.1))))), ("b", .7), ("c", 2.1));
        var tuft = Do(g, "Mad", "Tuft", ("a", Do(g, "Fbm", "Tuft noise", ("position", place), ("octaves", 2))), ("b", breath), ("c", Do(g, "Multiply", "Where it bends out", ("a", Number("x")), ("b", 3.5))));

        g.Block("Place and speed", "On the ring, moving along it. Smaller ring, slower sparks.\n輪の上から、輪の線に沿って動きます。輪が小さいほど遅くなります。");
        var across = Do(g, "Mad", "Across the rim", ("a", tuft), ("b", .03), ("c", Do(g, "Mad", "1 + own", ("a", Rand(spawn, "Off the line", 2, -1, 1)), ("b", Rand(spawn, "How far off", 3, 0, sparks.Scatter * 2)), ("c", 1))));
        var middle = Middle(g);
        var way = Vector(g, "SubtractVector3", "From the middle to the ring", ring.Position, middle);
        var outside = Do(g, "NormalizeVector3", "Outward", ("a", way));
        var speed = Do(g, "Multiply", "Speed along the ring", ("a", Rand(spawn, "Own speed", 5, sparks.Speed.Min, sparks.Speed.Max)),
            ("b", Do(g, "Multiply", "Throw by size", ("a", Number("y")), ("b", Do(g, "Mad", "Slower when small", ("a", ring.Radius), ("b", .55 / PortalRadius), ("c", .45))))));
        var outward = Do(g, "Multiply", "Speed outward", ("a", Do(g, "Mad", "Tufts fly further", ("a", Do(g, "Max", "Only the tufts", ("a", tuft), ("b", 0))), ("b", sparks.Tuft), ("c", Rand(spawn, "Own outward speed", 6, sparks.Outward.Min, sparks.Outward.Max)))), ("b", Number("y")));
        spawn.Set("position", Vector(g, "AddVector3", "Start", middle, Times(g, "Own line", way, across)).Node, null);
        var leaves = Do(g, "Add", "With the ring while it widens", ("a", outward), ("b", Number("z")));
        spawn.Set("velocity", Vector(g, "AddVector3", "Start velocity", Times(g, "Along", ring.Along, speed), Vector(g, "AddVector3", "Away", Times(g, "Out", outside, leaves),
            Do(g, "ComposeVector3", "In depth", ("x", 0), ("y", 0), ("z", Rand(spawn, "Speed in depth", 7, -.7, .7))))).Node, null);
        Keep(spawn, "Turn", clumped); Keep(spawn, "Line", across); Keep(spawn, "Along", speed); Keep(spawn, "Out", outward);
        var bright = Do(g, "Multiply", "Own light", ("a", Do(g, "Clamp", "Weak in the gaps", ("a", Do(g, "Mad", "Bright in a tuft", ("a", tuft), ("b", .75), ("c", .8))), ("b", .16), ("c", 1.5))), ("b", sparks.Light));
        Keep(spawn, "Bright", bright);
        var start = g.Module(CpuParticleModuleLibrary.InitializeParticleId, null, ("Life Min", sparks.Life.Min), ("Life Max", sparks.Life.Max), ("Size", new[] { sparks.Width, sparks.Width }),
            ("Size Random", 0d), ("Color", new[] { sparks.Light, sparks.Light, sparks.Light, 1 }));
        spawn.Set("life", Do(g, "Multiply", "Life", ("a", new(start.Node.Id, start.Out("Life"))), ("b", Do(g, "Max", "Not too short", ("a", Do(g, "Mad", "Longer in a tuft", ("a", tuft), ("b", .6), ("c", 1))), ("b", .3)))).Node, null);
        spawn.Set("size", start.Node.Id, start.Out("Size")); spawn.Set("color", start.Node.Id, start.Out("Color"));

        var update = new FireStage(update: true);
        var u = update.G;
        Val In(string port) => new(update.In, port);
        Val Kept(string name) => In(Pin(name));
        Remembers(update);
        var runs = sparks.Held.Min > sparks.Life.Max; // it never leaves the ring
        u.Block("Held on the ring", "For a moment the spark runs along the ring, however it bends. The time is another one for each spark. Then it goes straight on.\n" +
            "少しのあいだ、火花は曲がった輪に沿って走ります。時間は火花ごとに違い、そのあとは真っすぐ飛びます。");
        var (along, away) = (Kept("Along"), Kept("Out"));
        var ownRadius = Do(u, "Max", "Not 0", ("a", OnRing(u, "Here", Kept("Turn")).Radius), ("b", .05));
        var next = Do(u, "Mad", "Next turn", ("a", Do(u, "Divide", "Turns per second", ("a", along), ("b", Do(u, "Multiply", "Once round", ("a", ownRadius), ("b", Math.Tau))))), ("b", In("stepDelta")), ("c", Kept("Turn")));
        var there = OnRing(u, "Next", next);
        var line = Do(u, "Mad", "Its line", ("a", Do(u, "Divide", "Outward in radii", ("a", away), ("b", ownRadius))), ("b", In("stepDelta")), ("c", Kept("Line")));
        Keep(update, "Turn", next); Keep(update, "Line", line);
        var center = Middle(u);
        var toRing = Vector(u, "SubtractVector3", "From the middle to the ring", there.Position, center);
        var held = Vector(u, "AddVector3", "Place on the ring", center, Times(u, "Own line", toRing, line));
        var heldSpeed = Vector(u, "AddVector3", "Speed on the ring", Times(u, "Along the ring", there.Along, along), Times(u, "Away from it", Do(u, "NormalizeVector3", "Outward", ("a", toRing)), Do(u, "Add", "With the ring", ("a", away), ("b", new(there.Numbers.Node, "z")))));
        if (runs) { update.Set("position", held.Node, null); update.Set("velocity", heldSpeed.Node, null); }
        else
        {
            u.Block("Weight", "Gravity and drag, and a little noise so that no two fly alike.\n重力と空気の抵抗、それに少しのノイズです。");
            var falls = Do(u, "ComposeVector3", "Falls", ("x", 0), ("y", sparks.Gravity), ("z", 0));
            var eddy = u.Add("MultiplyVector3", "Place in the eddies", ("b", "vector3", new[] { 1.4, 1.4, 1.4 })); u.Wire(update.In, eddy, "a", "position");
            var forces = Vector(u, "AddVector3", "All forces", falls, Times(u, "Push of the eddies", Do(u, "CurlNoise", "Eddies", ("position", new(eddy, null)), ("octaves", 1)), new(u.Add("Float", "Strength of the eddies", ("value", "float", sparks.Noise)), null)));
            var slower = Do(u, "Subtract", "What drag leaves", ("a", 1), ("b", Do(u, "Multiply", "Drag in this step", ("a", In("stepDelta")), ("b", sparks.Drag))));
            var step = u.Add("CpuParticleIntegrateMotion", "Move");
            u.Wire(update.In, step, "position", "position"); u.Wire(Times(u, "Slower by drag", In("velocity"), slower).Node, step, "velocity");
            u.Wire(forces.Node, step, "acceleration"); u.Wire(update.In, step, "delta", "stepDelta");
            u.Block("Floor", "The floor is at the height of the effect.\n床はエフェクトの高さにあります。");
            var foot = u.Add("TransformPoint", "On the floor", ("point", "vector3", new[] { 0d, 0, 0 })); u.Wire(u.Add("CpuParticleEmitterInput", "Emitter of the floor"), foot, "matrix", "matrix");
            var floor = u.Add("CollidePlane", "Floor", ("normal", "vector3", new[] { 0, 1d, 0 }), ("radius", "float", .012), ("bounce", "float", sparks.Bounce), ("friction", "float", .35));
            u.Wire(step, floor, "position", "position"); u.Wire(step, floor, "velocity", "velocity"); u.Wire(foot, floor, "point", "value");
            var free = Do(u, "Step", "Let go", ("a", In("age")), ("b", Rand(update, "Seconds held", 11, sparks.Held.Min, sparks.Held.Max)));
            update.Set("position", Do(u, "LerpVector3", "On the ring, then free", ("a", held), ("b", new(floor, "value")), ("c", free)).Node, "value");
            update.Set("velocity", Do(u, "LerpVector3", "Speed on the ring, then free", ("a", heldSpeed), ("b", new(floor, "velocity")), ("c", free)).Node, "value");
        }
        u.Block("Cools down", "The heat is in the alpha: white and yellow, then orange, then dark red. The material makes the color from it.\n熱はアルファに入ります。白と黄色からオレンジ、暗い赤へ。色はマテリアルが作ります。");
        var heat = PortalCurve(u, Do(u, "Divide", "Age ÷ life", ("a", In("age")), ("b", In("life"))), "Heat", sparks.Heat);
        var warm = Do(u, "ComposeVector4", "Light, heat in the alpha", ("r", Kept("Bright")), ("g", Kept("Bright")), ("b", Kept("Bright")), ("a", heat));
        var color = u.Add("Vector4ToColor", "Color"); u.Wire(warm.Node, color, "a", "value");
        update.Set("color", color, null);
        var (emission, rate) = PortalEmission(sparks.Rate);
        ratePin = rate;
        var system = FireSystem(root, sparks.Name, sparks.Capacity, emission, spawn, update, material, sparks.Stretch, groups: true);
        root.Replace(system, ParticleAttributeSchema.Synchronize(root.Node(system), PortalKept));
        return system;
    }

    // The same sparks on the GPU, for the great numbers: each line does what the cards of PortalSystem do.
    private static Guid PortalGpuSystem(Builder root, PortalSparks sparks, Guid material, out string ratePin)
    {
        static string N(double value) => value.ToString("0.0#######", System.Globalization.CultureInfo.InvariantCulture);
        static string Between(string random, (double Min, double Max) range) => $"lerp({N(range.Min)}, {N(range.Max)}, {random})";
        var runs = sparks.Held.Min > sparks.Life.Max;
        // A place on the ring between its two nearest points; $ is the name.
        static string Ring(string name, string turn) => $$"""
            let {{name}}At = frac({{turn}}) * {{PortalPoints}};
            let {{name}}Low = floor({{name}}At);
            let {{name}}A = pointSetSample("{{PortalPointSet}}:vertex", {{name}}Low);
            let {{name}}B = pointSetSample("{{PortalPointSet}}:vertex", mod({{name}}Low + 1, {{PortalPoints}}));
            let {{name}} = lerp(pointSetRead("Position", {{name}}A), pointSetRead("Position", {{name}}B), {{name}}At - {{name}}Low);
            let {{name}}Along = lerp(pointSetRead("Normal", {{name}}A), pointSetRead("Normal", {{name}}B), {{name}}At - {{name}}Low);
            let {{name}}Numbers = pointSetRead("Color", {{name}}A);

            """;
        var heat = N(sparks.Heat[0].Item2);
        for (var key = 1; key < sparks.Heat.Length; ++key)
            heat = $"lerp({heat}, {N(sparks.Heat[key].Item2)}, saturate((n - {N(sparks.Heat[key - 1].Item1)}) / {N(sparks.Heat[key].Item1 - sparks.Heat[key - 1].Item1)}))";
        var spawn = $$"""
            // Where on the ring: behind the point that draws the circle, later everywhere, in clumps.
            let second = pointSetRead("Color", pointSetSample("{{PortalPointSet}}:vertex", 0)).w;
            let head = second * 1.45;
            let near = pow(random(@Seed, 1u), lerp(3.5, 1, smoothstep({{N(PortalCatches - .15)}}, {{N(PortalCatches + .15)}}, second)));
            let even = head + 1.25 - near * min(head, 1);
            let turn = even + {{N(.3 * sparks.Clump / Math.Tau)}} * sin(even * {{N(2 * Math.Tau)}} - second * 5) + {{N(.09 * sparks.Clump / Math.Tau)}} * sin(even * {{N(7 * Math.Tau)}} - second * 20);
            {{Ring("ring", "turn")}}
            // Tufts: a noise that turns with the ring, and the places where it bends out.
            let turned = turn * {{N(Math.Tau)}} - second * 2.2;
            let tuft = fbm(float3(cos(turned) * 1.9, sin(turned) * 1.9, second * 1.7), 3u, 2i, 0.5) * (2.1 + 0.7 * sin(second * 3.1)) + ringNumbers.x * 3.5;
            let middle = transformPoint(emitterMatrix, float3(0, {{N(PortalHeight)}}, 0));
            let radius = pointSetRead("UV1", ringA).x;
            @Turn = turn;
            @Line = 1 + (random(@Seed, 2u) * 2 - 1) * random(@Seed, 3u) * {{N(sparks.Scatter * 2)}} + tuft * 0.03;
            @Along = {{Between("random(@Seed, 5u)", sparks.Speed)}} * ringNumbers.y * (0.45 + radius * {{N(.55 / PortalRadius)}});
            @Out = ({{Between("random(@Seed, 6u)", sparks.Outward)}} + max(tuft, 0) * {{N(sparks.Tuft)}}) * ringNumbers.y;
            @Bright = clamp(0.8 + tuft * 0.75, 0.16, 1.5) * {{N(sparks.Light)}};
            @Position = middle + (ring - middle) * @Line;
            @Velocity = ringAlong * @Along + normalize(ring - middle) * (@Out + ringNumbers.z) + float3(0, 0, random(@Seed, 7u) * 1.4 - 0.7);
            @Lifetime = {{Between("random(@Seed, 8u)", sparks.Life)}} * max(1 + tuft * 0.6, 0.3);
            @Size = float2({{N(sparks.Width)}}, {{N(sparks.Width)}});
            @Color = float4(@Bright, @Bright, @Bright, {{N(sparks.Heat[0].Item2)}});
            """;
        var update = $$"""
            // Held: along the ring, however it bends.
            let radius = max(pointSetRead("UV1", pointSetSample("{{PortalPointSet}}:vertex", 0)).x, 0.05);
            let turn = @Turn + @Along * dt / (radius * {{N(Math.Tau)}});
            let line = @Line + @Out * dt / radius;
            {{Ring("ring", "turn")}}
            let middle = transformPoint(emitterMatrix, float3(0, {{N(PortalHeight)}}, 0));
            let held = middle + (ring - middle) * line;
            let heldSpeed = ringAlong * @Along + normalize(ring - middle) * (@Out + ringNumbers.z);
            @Turn = turn;
            @Line = line;

            """ + (runs ? """
            @Position = held;
            @Velocity = heldSpeed;

            """ : $$"""
            // Free: weight, drag, eddies and the floor.
            let push = curlnoise(@Position * 1.4, 7u, 1i, 0.5) * {{N(sparks.Noise)}} + float3(0, {{N(sparks.Gravity)}}, 0);
            let speed = @Velocity * (1 - {{N(sparks.Drag)}} * dt) + push * dt;
            let moved = @Position + speed * dt;
            let foot = transformPoint(emitterMatrix, float3(0, 0, 0));
            let floorSettings = float3(0.012, {{N(sparks.Bounce)}}, 0.35);
            let free = select(lessthan(@Age, {{Between("random(@Seed, 11u)", sparks.Held)}}), 0.0, 1.0);
            @Position = lerp(held, collideShape("plane:position", moved, speed, floorSettings, foot, float3(0, 1, 0)), free);
            @Velocity = lerp(heldSpeed, collideShape("plane:velocity", moved, speed, floorSettings, foot, float3(0, 1, 0)), free);

            """) + $$"""
            // Cools down: the heat is in the alpha.
            let n = @Age / max(@Lifetime, 0.0001);
            @Color = float4(@Bright, @Bright, @Bright, {{heat}});
            """;
        var attributes = ParticleAbi.Attributes.Concat(PortalKept.Select(item => new AttributeDeclaration(item.Name, GpuType.Float))).ToList();
        var options = new DslLoweringOptions { AttributeDeclarations = attributes };
        var program = GpuSamples.CreateEmitter((uint)sparks.Capacity) with
        {
            Id = "portal" + sparks.Name, Attributes = attributes,
            Kernels = [GpuDsl.Compile(spawn, "spawn", KernelStage.Spawn, options: options), GpuDsl.Compile(update, "update", KernelStage.Update, options: options)]
        };
        var state = new GpuEditorState { Program = program, RendererSettings = new() { ["renderStep"] = new(SizeScale: 1) } };
        var (emission, rate) = PortalEmission(sparks.Rate);
        ratePin = rate;
        var particle = new Builder();
        particle.AddChild("ParticleEmission", "Emission", emission);
        var system = root.AddChild("GpuParticle", sparks.Name, particle.Graph, (GpuParticleEditorService.ParameterId, "gpuState", JsonSerializer.SerializeToElement(state, GpuParticleEditorService.Json)));
        root.WireGpu(material, system);
        GpuBounds(root, system, RendererBounds.Fixed, [0, 2.5, 0], [6, 3.5, 4]);
        var made = root.Node(system);
        root.Replace(system, made with { ChildGraph = made.ChildGraph! with { Nodes = [.. made.ChildGraph!.Nodes.Select(node => GpuRenderGraph.IsRenderer(node.Kind)
            ? node with { ChildGraph = WithStretch(RenderGraphPresets.Apply(node.Kind, null, RenderGraphPresets.StretchBySpeed), sparks.Stretch) } : node)] } });
        return system;
    }

    // ---- light ---------------------------------------------------------------------------------------------------------
    // Six points on the ring that nobody sees: each is a light and flickers by itself.
    private static void PortalLights(Builder root, Val fire)
    {
        const int count = 6;
        root.Block("Light on the floor and the walls", "Six lights go round with the ring and flicker. Where an engine does not draw lights yet, only they are missing.\n" +
            "6 つの光が輪といっしょに回り、ゆらぎます。光をまだ描けないエンジンでは、これだけが出ません。");
        var spawn = new FireStage(update: false);
        spawn.G.Block("Place", "They start at the emitter; Update puts them on the ring.\nエミッターの位置で生まれ、Update が輪の上に置きます。");
        spawn.AtEmitter(null, null);
        spawn.Init((1e6, 1e6), [.1, .1], 0, [1, 1, 1, 1]);
        spawn.Set("rotation", spawn.G.Add("CpuParticleSpawnIndex", "Which light"), "value"); // nothing is drawn at a light, so its rotation can carry the number
        var update = new FireStage(update: true);
        var u = update.G;
        var strong = Do(u, "CpuParticleInputFloat", "Light");
        var age = new Val(update.In, "age");
        var number = new Val(update.In, "rotation");
        u.Block("On the ring", "The lights stand at equal distances and go round with the sparks.\n光は等間隔に並び、火花といっしょに回ります。");
        var ring = OnRing(u, "Ring", Do(u, "Mad", "Turn", ("a", number), ("b", 1d / count), ("c", Do(u, "Multiply", "Goes round", ("a", age), ("b", .35)))));
        update.Set("position", ring.Position.Node, "value");
        u.Block("Flicker", "Each light has a noise of its own.\n光ごとに別のノイズで明るさがゆれます。");
        var noise = Do(u, "Fbm", "Flicker", ("position", Do(u, "ComposeVector3", "Own flicker", ("x", Do(u, "Multiply", "Quick", ("a", age), ("b", 7))), ("y", Do(u, "Multiply", "Far from the others", ("a", number), ("b", 3.7))), ("z", 0))), ("octaves", 2));
        var now = Do(u, "Multiply", "Light now", ("a", strong), ("b", Do(u, "Mad", "Between dark and bright", ("a", noise), ("b", .9), ("c", 1))));
        var warm = Do(u, "ComposeVector4", "Color of the fire", ("r", 1), ("g", .34), ("b", .06), ("a", now));
        var color = u.Add("Vector4ToColor", "Color"); u.Wire(warm.Node, color, "a", "value");
        update.Set("color", color, null);
        var particle = new Builder();
        particle.AddChild("ParticleEmission", "Emission", ParticleEmission.Create(Guid.NewGuid(), 0, count).ChildGraph!);
        particle.AddChild("CpuParticleSpawn", "Spawn", spawn.G.StageInGroups);
        particle.AddChild("CpuParticleUpdate", "Update", u.StageInGroups);
        particle.AddChild(LightRenderer.TypeName, "Light of the ring", PortalLightRender(brightness: 1.15, reach: 4.6));
        var node = root.AddChild("CpuParticle", "Fire light", particle.Graph, ("capacity", "int", count));
        Feed(root, node, CpuParticleSchema.PortId(strong.Node), fire);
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
    // The bent ring made round again: a place whose distance from the middle counts in parts of the ring. `reach` radii lie between the middle and the
    // border of the square, and the result is as if they were `like`.
    private static uint PortalStraight(PictureSteps s, double reach, double like, out uint first, out uint second)
    {
        uint Channel(string name, uint of, int which) => s.Add(28, name, [of], [which]);
        uint Times(string name, uint a, uint b) => s.Add(18, name, [a, b]);
        uint Number(string name, double x, double y, double z = 0, double w = 0) => s.Add(1, name, [], [(float)x, (float)y, (float)z, (float)w]);
        first = s.Add(1, "Bends, 1 and 2 lobes", [], [0, 0, 0, 0]);
        second = s.Add(1, "Bends, 3 and 4 lobes", [], [0, 0, 0, 0]);
        var place = s.Add(19, "From the middle", [0, Number("Middle", .5, .5)]);
        var way = s.Add(71, "Which way", [place], mode: "2");
        // (cos 2, sin 2) = cos · (cos, sin) + sin · (−sin, cos), and so on: `before` turned by the angle of `by`. 4 lobes come from 2, so that the first way need not be kept.
        uint Next(string name, uint before, uint by)
        {
            var across = s.Add(40, name + ": across", [Times(name + ": −sin", Channel(name + ": s", before, 1), Number(name + ": sign", -1, -1, -1, -1)), Channel(name + ": c", before, 0)]);
            return s.Add(17, name, [Times(name + ": one", before, Channel(name + ": cos", by, 0)), Times(name + ": other", across, Channel(name + ": sin", by, 1))]);
        }
        var two = Next("2 lobes", way, way); var three = Next("3 lobes", two, way); var four = Next("4 lobes", two, two);
        uint Both(string name, uint a, uint b) => s.Add(41, name, [Channel(name + " x", a, 0), Channel(name + " y", a, 1), Channel(name + " z", b, 0)]);
        // 1 + the bends; the fourth number of each comes by itself.
        var bend = s.Add(17, "All bends", [s.Add(17, "Bends 1 and 2", [s.Add(68, "Three of them", [Both("Waves 1 and 2", way, two), first], mode: "3"), Times("The fourth", Channel("sin 2", two, 1), Channel("Fourth bend", first, 3))]),
            s.Add(17, "Bends 3 and 4", [s.Add(68, "Three more", [Both("Waves 3 and 4", three, four), second], mode: "3"), Times("The eighth", Channel("sin 4", four, 1), Channel("Eighth bend", second, 3))])]);
        var straight = s.Add(60, "Made round", [Times("In the size of before", place, Number("Size", reach / like, reach / like, reach / like, reach / like)), s.Add(17, "1 + bends", [bend, Number("One", 1, 1, 1, 1)])]);
        return s.Add(17, "Round ring", [straight, Number("Back to the middle", .5, .5)]);
    }

    private static void FeedShape(Builder root, Guid material, ProceduralRecipe recipe, uint first, uint second, PortalShape shape)
    {
        foreach (var (step, value) in new[] { (first, shape.First), (second, shape.Second) })
        {
            recipe.Operations[step - 1] = recipe.Operations[step - 1] with { Exposed = 15 };
            var four = root.Add("BreakVector4", "Bends for the picture"); root.Wire(value.Node, four, "a", value.Port);
            foreach (var (lane, at) in new[] { ("x", 0), ("y", 1), ("z", 2), ("w", 3) }) Feed(root, material, MaterialPin(material, recipe.Operations[step - 1].Id, at), new(four, lane));
        }
    }

    private static void PortalRim(Builder root, PortalShape shape, Val glow)
    {
        const double reach = 2.1; // half the side of the square, in radii; the pictures are made for 1.5
        root.Block("Glow of the rim", "A soft band of fire under the sparks. A noise that runs round makes it uneven.\n火花の下のやわらかい火の帯です。回るノイズで、むらを付けます。");
        var noise = root.AddProcedural("ProceduralTexture", "Fire noise", PortalNoise());
        var steps = new PictureSteps(0x81);
        var round = PortalStraight(steps, reach, 1.5, out var first, out var second);
        var from = steps.Add(5, "Distance from the middle", [round], [.5f, .5f, 2]);
        var polar = steps.Add(ProceduralResourceSchema.PolarUvKind, "Around and outward", [round], [.5f, .5f, 2]);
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
        foreach (var step in new[] { first, second }) recipe.Operations[step - 1] = recipe.Operations[step - 1] with { Exposed = 15 };
        var material = root.AddProcedural("ProceduralMaterial", "Rim glow material", recipe);
        root.Wire(noise, material, "texture0", "value");
        Feed(root, material, MaterialPin(material, pin, 0), glow);
        FeedShape(root, material, recipe, first, second, shape);
        PortalSquare(root, "Rim glow", shape, reach, material, 0);
    }

    private static ProceduralRecipe PortalNoise()
    {
        var steps = new PictureSteps(0x80);
        return steps.Result(steps.Lines("More contrast", steps.Noise("Fire", "fbm", 0, 4, 4, 5, 4, .55f), false, (0, 0), (.25, 0), (.75, 1), (1, 1)), 256);
    }

    private const double PortalLeanX = 180 / Math.PI, PortalLeanY = -180 / Math.PI;

    // A square standing in the ring, `reach` radii to each side.
    private static void PortalSquare(Builder root, string name, PortalShape shape, double reach, Guid material, double depth)
    {
        var side = Do(root, "Multiply", name + ": half side", ("a", shape.Radius), ("b", reach));
        var size = Do(root, "ComposeVector3", name + ": size", ("x", side), ("y", side), ("z", 1));
        var place = root.Add("Transform", name + ": place", ("position", "vector3", new[] { 0, PortalHeight, depth }));
        root.Wire(size.Node, place, "scale", "value");
        // It leans with the ring.
        var lean = Do(root, "ComposeVector3", name + ": leans", ("x", Do(root, "Multiply", name + ": lean y", ("a", shape.LeanY), ("b", PortalLeanY))), ("y", Do(root, "Multiply", name + ": lean x", ("a", shape.LeanX), ("b", PortalLeanX))), ("z", 0));
        root.Wire(lean.Node, place, "rotation", "value");
        root.Wire(root.Add(OwnerMatrixLowering.KindName, "Owner Matrix"), place, "parent", "value");
        var draw = root.AddChild(DirectDrawSchema.KindName, name, DirectDrawSchema.CreateModelChild(out var modelPin, out var materialPin));
        root.Wire(root.AddProcedural("ProceduralModel", name + " square", new ProceduralRecipe { Shape = 14, SegmentsU = 1, SegmentsV = 1, Size = [2, 2, 1] }), draw, modelPin, "value");
        root.Wire(material, draw, materialPin, "value");
        root.Wire(place, draw, "drawMatrix", "value");
    }

    // ---- the other place -------------------------------------------------------------------------------------------------
    // The square is a window: the picture behind it is far away, so what a pixel shows depends on the way from the camera through it. For a camera at
    // (x, y) and `d` metres in front of the ring, a place p of the window looks along (p − (x, y)) ÷ d.
    private static void PortalWindow(Builder root, PortalShape shape, Val shown, Val bright)
    {
        const double reach = 1.6; // the picture is made for 1.06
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
        var wide = Do(root, "Multiply", "Width of the window", ("a", shape.Radius), ("b", 2 * reach));
        var far = Do(root, "Divide", "Far view", ("a", wide), ("b", away));
        var near = Do(root, "Add", "Nearer things, how much wider", ("a", Do(root, "Divide", "Metres in front ÷ 14", ("a", away), ("b", 14))), ("b", 1));
        var noise = root.AddProcedural("ProceduralTexture", "Clouds, stars and ridges", PortalPlaceNoise());
        var full = Do(root, "Divide", "Part of the full size", ("a", shape.Radius), ("b", PortalRadius));
        var recipe = PortalPlace(reach, out var window, out var look, out var first, out var second);
        var material = root.AddProcedural("ProceduralMaterial", "The other place", recipe);
        root.Wire(noise, material, "texture0", "value");
        foreach (var (value, at) in new[] { (far, 0), (near, 1), (aside, 2), (down, 3) }) Feed(root, material, MaterialPin(material, window, at), value);
        Feed(root, material, MaterialPin(material, look, 0), bright); Feed(root, material, MaterialPin(material, look, 1), shown); Feed(root, material, MaterialPin(material, look, 2), full);
        FeedShape(root, material, recipe, first, second, shape);
        PortalSquare(root, "Other place", shape, reach, material, .01);
    }

    // Red: soft clouds. Green: stars. Blue: a ragged noise for ridges.
    private static ProceduralRecipe PortalPlaceNoise()
    {
        var steps = new PictureSteps(0x82);
        var clouds = steps.Noise("Clouds", "fbm", 0, 5, 5, 3, 5, .5f);
        var stars = steps.Lines("Only the middle of a cell", steps.Noise("Stars", "worleyF1", 0, 26, 26, 8), false, (0, 1), (.03, .6), (.075, 0), (1, 0));
        var ridges = steps.Noise("Ridges", "ridged", 0, 4, 4, 12, 5, .5f);
        return steps.Result(steps.Add(42, "One in each color", [clouds, stars, ridges, steps.Add(1, "Opaque", [], [1, 1, 1, 1])]), 512);
    }

    private static ProceduralRecipe PortalPlace(double reach, out Guid window, out Guid look, out uint first, out uint second)
    {
        var s = new PictureSteps(0x83);
        uint Number(double x, double y = 0, double z = 0, double w = 0, string name = "Number") => s.Add(1, name, [], [(float)x, (float)y, (float)z, (float)w]);
        uint Same(double value) => Number(value, value, value, value);
        uint Plus(string name, uint a, uint b) => s.Add(17, name, [a, b]);
        uint Times(string name, uint a, uint b) => s.Add(18, name, [a, b]);
        uint Less(string name, uint a, uint b) => s.Add(19, name, [a, b]);
        uint Channel(string name, uint of, int which) => s.Add(28, name, [of], [which]);
        uint Mix(string name, uint a, uint b, uint by) => Plus(name, Times(name + ": one", a, s.Add(25, name + ": rest", [by])), Times(name + ": other", b, by));

        // The window, bent a little at its edge: where the edge of the full ring is, in metres. A small ring is a small hole before the same place, which stays as it is.
        var round = PortalStraight(s, reach, 1.06, out first, out second);
        var from = s.Add(5, "Distance from the middle", [round], [.5f, .5f, 2]);
        var plain = s.Add(5, "Distance, of the picture", [0], [.5f, .5f, (float)(2 * reach / 1.06)]);
        var opens = s.Add(1, "Brightness, hole and size", [], [1, -.5f, 1, 0]);
        plain = Times("Distance, of the full ring", plain, Channel("Part of the full size", opens, 2));
        var place = Times("Bent at the edge", Times("Upright", Less("Place in the window", 0, Number(.5, .5)), Number(1, -1)), s.Curve("Bend", plain, (0, 1), (.6, 1), (.8, .96), (1, .85)));
        var view = s.Add(1, "View", [], [.5f, 1.2f, 0, 0]);
        var aside = s.Add(40, "Look aside and down", [Channel("Aside", view, 2), Channel("Down", view, 3)]);
        var far = Plus("Far", Times("Far, wide", place, Channel("Far view", view, 0)), aside);
        var near = Plus("Near", Times("Near, wide", Less("Far, from the middle", far, aside), Channel("Near things, wider", view, 1)), aside); // from "Far", so that the place need not be kept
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

        // What the edge does to the picture, in one value, so that distance and clouds need not be kept or computed again: the opacity, and the light of the fire.
        // The hole spreads from the burning rim to the middle, with a torn edge.
        var around = Less("Clouds around 0", clouds, Same(.5));
        var edge = s.Lines("Edge of the window", Plus("Uneven edge", from, Times("How uneven", around, Same(.12))), false, (0, 1), (.9, 1), (.97, 0), (1, 0));
        var spreads = s.Add(26, "Spreads from the rim", [Less("Outside of the hole", Plus("Torn", from, Times("How torn", around, Same(.55))), Channel("Hole", opens, 1))], [0, .3f]);
        var rim = s.Add(40, "Opacity and fire", [Times("Opens", edge, spreads), s.Curve("Near the ring", from, (.55, 0), (.8, .07), (.95, .45))]);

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
        scene = Plus("Fire at the edge", scene, Times("Fire light", Number(.9, .24, .035, 0, "Color of the fire"), Channel("Fire here", rim, 1)));
        var recipe = s.Material(s.Add(29, "Only inside", [Times("Gets bright", scene, Channel("Brightness", opens, 0)), Channel("Opacity", rim, 0)]), "alpha");
        look = recipe.Operations[opens - 1].Id;
        recipe.Operations[opens - 1] = recipe.Operations[opens - 1] with { Exposed = 7 };
        foreach (var step in new[] { first, second }) recipe.Operations[step - 1] = recipe.Operations[step - 1] with { Exposed = 15 };
        window = recipe.Operations[view - 1].Id;
        recipe.Operations[view - 1] = recipe.Operations[view - 1] with { Exposed = 15 };
        return recipe;
    }
}
