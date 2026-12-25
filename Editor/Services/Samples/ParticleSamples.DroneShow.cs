using System.Text.Json;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;

namespace LiberaFx.Services.Samples;

// CpuDroneShowBreak: particles that stay until the effect ends (#465) and fly from shape to shape, like the lights of a drone show. Every shape is a
// Point Set (a closed Procedural Spline). In Update a chain of Lerps, one for each shape, decides where the drone's Goal is
// now, and a Spring flies it there. The last shape is the landing pad again, so the show loops without a jump.
// A visitor flies through it: the drones make way, and one that it hits breaks, blinks and falls.
public static partial class ParticleSamples
{
    public const string DroneShowBreakName = "CpuDroneShowBreak";
    private const string VisitorField = "Visitor", VisitorTag = "Libera.Visitor", PlayerField = "Player";
    public const int Drones = 420, DroneRows = 3;
    private const double DroneTurnSeconds = 6.5;

    private sealed record Formation(string Name, double[] Colour, (double X, double Y, double Z)[] Knots);

    private static Formation[] DroneFormations() =>
    [
        new("Globe", [.5, 2.4, 6, 1], [.. Enumerable.Range(0, 81).Select(i => // up in eight turns
        {
            var (height, turn) = (-1 + i / 40d, i / 10d * Math.Tau);
            var radius = Math.Sqrt(Math.Max(0, 1 - height * height));
            return (radius * Math.Cos(turn), height, radius * Math.Sin(turn));
        })]),
        new("Heart", [6.5, .7, 1.5, 1], [.. Enumerable.Range(0, 48).Select(i =>
        {
            var t = i / 48d * Math.Tau;
            return (Math.Pow(Math.Sin(t), 3), (13 * Math.Cos(t) - 5 * Math.Cos(2 * t) - 2 * Math.Cos(3 * t) - Math.Cos(4 * t) + 2.5) / 16, 0d);
        })]),
        new("Helix", [1.2, 5.5, 2.2, 1], [.. Enumerable.Range(0, 64).Select(i => // up one strand, down the other
        {
            var (part, second) = (i % 32 / 31d, i >= 32);
            var height = second ? 1 - 2 * part : -1 + 2 * part;
            var turn = height * 1.25 * Math.Tau / 2 + (second ? Math.PI : 0);
            return (.5 * Math.Cos(turn), 1.1 * height, .5 * Math.Sin(turn));
        })]),
        new("Butterfly", [6, 3, .6, 1], [.. Enumerable.Range(0, 90).Select(i =>
        {
            var t = i / 90d * Math.Tau;
            var r = Math.Exp(Math.Sin(t)) - 2 * Math.Cos(4 * t) + Math.Pow(Math.Sin((2 * t - Math.PI) / 24), 5);
            return (.29 * r * Math.Cos(t), .29 * r * Math.Sin(t) - .1, 0d);
        })]),
    ];

    private static GraphSnapshot DroneShow()
    {
        var root = new Builder();
        var sets = new Builder();
        var formations = DroneFormations();
        double[] padColour = [2.2, 2.4, 3, 1];
        var period = DroneTurnSeconds * (formations.Length + 1) + 2;

        var spawn = new FireStage(false);
        spawn.AtEmitter(PadPlace(spawn.G), null);
        spawn.Set("life", spawn.G.Add("Float", "Lights up, then stays", ("value", "float", 1d)), null);
        spawn.Set("size", spawn.G.Add("FloatX2", "Light", ("value", "vector2", new[] { .55, .55 })), null);
        spawn.Set("color", spawn.G.Add("Color", "On the pad", ("value", "color", padColour)), null);

        var update = new FireStage(true);
        var g = update.G;
        // The blocks of a column stand in this order: first the pad, where the show starts and ends, then the rest as it is used.
        g.Block("Place on the pad", "30 columns on the ground, the start and the end of the show.\n地面に 30 列。ショーの始まりと終わりの場所です。");
        g.Block("Time", "The show starts again after a while. Each drone is a little late.\nショーは繰り返します。粒ごとに少し遅れて動きます。");
        var clock = g.Add("Modulo", "Time in the show", ("b", "float", period));
        var time = g.Add("Time", "Time of the effect"); // the Age stops, the show does not
        g.Wire(time, clock, "a");
        var own = g.Add("Subtract", "Own time");
        g.Wire(clock, own, "a", "value"); g.Wire(update.Random("Own delay", 31, 0, 1.1), own, "b", "value");
        g.Block("Which drone", "Its number gives its place on the line of every shape, and its row.\n番号から、形の線の上の場所と、何列目かが決まります。");
        var number = g.Add("Subtract", "Drone number", ("b", "float", 1d));
        g.Wire(g.Add("CpuParticleId", "Particle ID"), number, "a", "value");
        var row = g.Add("Modulo", "Row", ("b", "float", (double)DroneRows));
        g.Wire(number, row, "a");
        var place = g.Add("Divide", "Place along the line", ("b", "float", (double)Drones));
        g.Wire(number, place, "a");
        var inner = g.Add("Multiply", "Rows lie inside each other", ("b", "float", -.13));
        g.Wire(row, inner, "a", "value");
        var scale = g.Add("Add", "Size of the row", ("b", "float", 1d));
        g.Wire(inner, scale, "a");
        var size3 = g.Add("ScalarToVector3", "Row size");
        g.Wire(scale, size3, "a");
        g.Block("Turn the figure", "Every shape stands in the sky and turns to and fro.\nどの形も空に置き、左右にゆっくり回します。");
        var swing = g.Add("Multiply", "Swing speed", ("b", "float", .55));
        g.Wire(time, swing, "a");
        var sine = g.Add("Sin", "To and fro");
        g.Wire(swing, sine, "a");
        var angle = g.Add("Multiply", "Up to 32 degrees", ("b", "float", 32d));
        g.Wire(sine, angle, "a", "value");
        var turned = g.Add("ComposeVector3", "Turn");
        g.Wire(angle, turned, "y");
        var figure = g.Add("Transform", "The figure in the sky", ("position", "vector3", new[] { 0, 8.2, 0 }), ("scale", "vector3", new[] { 4.6, 4.6, 4.6 }));
        g.Wire(turned, figure, "rotation", "value");

        g.Block("Place on the pad");
        g.Picture(SampleSketch.Dots([.. Enumerable.Range(0, Drones).Select(i => (i % 30 - 14.5, i / 30 * 1.6 - 10.4, 0d))], padColour));
        var (goal, goalPort) = (PadPlace(g), (string?)"value");
        g.Block("Colour now", "The same steps as the Goal, for the colour.\nGoal と同じ順番で、色を変えます。");
        var pad = goal;
        var (colour, colourPort) = (g.Add("FloatX4", "Pad colour", ("value", "vector4", padColour)), (string?)null);
        var padTint = colour;
        for (var i = 0; i <= formations.Length; i++)
        {
            var begins = 1.5 + i * DroneTurnSeconds;
            var last = i == formations.Length;
            var name = last ? "Landing" : formations[i].Name;
            GoalNow();
            var arrives = g.Add("Smoothstep", $"{name}: from {begins} s", ("b", "float", begins), ("c", "float", begins + 1.6));
            g.Wire(own, arrives, "a");
            var next = g.Add("LerpVector3", $"Goal → {name}");
            g.Wire(goal, next, "a", goalPort); g.Wire(arrives, next, "c", "value");
            g.Block("Colour now");
            var tint = g.Add("LerpVector4", $"Colour → {name}");
            g.Wire(colour, tint, "a", colourPort); g.Wire(arrives, tint, "c", "value");
            if (last) { g.Wire(pad, next, "b", "value"); g.Wire(padTint, tint, "b"); }
            else
            {
                g.Block(name, name == "Butterfly" ? "The wings beat: farther from the body, farther to and fro.\n羽ばたきます。体から遠いほど大きく動きます。"
                    : "The place of this drone on the line of the shape.\nこの粒の、形の線の上での場所です。");
                g.Picture(SampleSketch.Line(formations[i].Knots, name != "Globe", formations[i].Colour));
                var line = g.Add("PointSetCurveSample", name, ("pointSet", "string", name));
                g.Wire(place, line, "u");
                var inRow = g.Add("MultiplyVector3", name + " by row");
                g.Wire(line, inRow, "a", "position"); g.Wire(size3, inRow, "b");
                var inSky = g.Add("TransformPoint", name + " in the sky");
                g.Wire(name == "Butterfly" ? Flap(inRow) : inRow, inSky, "point", name == "Butterfly" ? "value" : null); g.Wire(figure, inSky, "matrix", "value");
                g.Wire(inSky, next, "b", "value");
                g.Block("Colour now");
                g.Wire(g.Add("FloatX4", name + " colour", ("value", "vector4", formations[i].Colour)), tint, "b");
                var knots = sets.Add("PointSetProceduralSpline", name + " line", ("closed", "bool", name != "Globe"), ("knots", "string", Knots(formations[i].Knots)));
                sets.Wire(knots, sets.Add(PointSetTable.OutputKind, name, ("name", "string", name)), "model", "points");
            }
            (goal, goalPort, colour, colourPort) = (next, "value", tint, "value");
        }
        g.Block("Fly to the Goal", "A Spring pulls the drone to its Goal; it never jumps there.\nSpring が粒を Goal へ引っぱります。瞬間移動はしません。");
        var emitter = g.Add("CpuParticleEmitterInput", "Emitter Input");
        var world = g.Add("TransformPoint", "Goal in the world");
        g.Wire(goal, world, "point", goalPort); g.Wire(emitter, world, "matrix", "matrix");
        MakeWay(root, update, world, colour, clock, period);

        var drones = FireSystem(root, "Drones", 512, ParticleEmission.Create(Guid.NewGuid(), 0, Drones).ChildGraph!, spawn, update,
            FireMaterial(root, "Light material", GlintMaterial));
        Stay(root, drones);
        root.Change(drones, node => ParticleAttributeSchema.Synchronize(node, [new(BrokenFor, "Float")]));
        root.AddChild(GraphLayers.AttributeLayerKind, "Attribute Graph", sets.Graph);
        return WithVisitor(root);

        void GoalNow() => g.Block("Goal now", "From shape to shape: each step takes over at its time.\n決まった時刻に、次の形の場所へ切り替わります。");

        // Wings: the farther from the body, the farther to and fro.
        Guid Flap(Guid point)
        {
            var parts = g.Add("BreakVector3", "Wing point");
            g.Wire(point, parts, "a");
            var away = g.Add("Abs", "Distance from the body");
            g.Wire(parts, away, "a", "x");
            var beat = g.Add("Multiply", "Beats", ("b", "float", 5d));
            g.Wire(time, beat, "a");
            var wave = g.Add("Sin", "Up and down");
            g.Wire(beat, wave, "a");
            var fold = g.Add("Multiply", "Wing fold");
            g.Wire(away, fold, "a", "value"); g.Wire(wave, fold, "b", "value");
            var wing = g.Add("ComposeVector3", "Beating wing");
            g.Wire(parts, wing, "x", "x"); g.Wire(parts, wing, "y", "y"); g.Wire(fold, wing, "z");
            return wing;
        }

        // The pad: 30 columns, 14 lines, on the ground.
        static Guid PadPlace(Builder graph)
        {
            var number = graph.Add("Subtract", "Number on the pad", ("b", "float", 1d));
            graph.Wire(graph.Add("CpuParticleId", "Particle ID"), number, "a", "value");
            var column = graph.Add("Modulo", "Column", ("b", "float", 30d));
            graph.Wire(number, column, "a");
            var lines = graph.Add("Divide", "÷ 30", ("b", "float", 30d));
            graph.Wire(number, lines, "a");
            var line = graph.Add("Floor", "Line");
            graph.Wire(lines, line, "a");
            var x = graph.Add("Mad", "Across", ("b", "float", .42), ("c", "float", -.42 * 14.5));
            graph.Wire(column, x, "a", "value");
            var z = graph.Add("Mad", "Away", ("b", "float", .42), ("c", "float", -.42 * 6.5));
            graph.Wire(line, z, "a", "value");
            var at = graph.Add("ComposeVector3", "Place on the pad", ("y", "float", .15));
            graph.Wire(x, at, "x", "value"); graph.Wire(z, at, "z", "value");
            return at;
        }

        static string Knots((double X, double Y, double Z)[] points) => JsonSerializer.Serialize(points.Select(p =>
            new { position = new[] { Math.Round(p.X, 3), Math.Round(p.Y, 3), Math.Round(p.Z, 3) } }));
    }

    // The custom attribute of a drone: the seconds since it broke; 0 = it works.
    private const string BrokenFor = "Broken for";

    private static void MakeWay(Builder root, FireStage update, Guid goal, Guid colour, Guid clock, double period)
    {
        var g = update.G;
        g.Block("Somebody is near", "Two World Fields tell how near something is, and push the drone away.\n2 つの World Field が、近くに何かいることを教え、粒を押します。");
        var near = g.Add("Max", "How near the nearest one is (1 = there)");
        Guid? push = null;
        foreach (var (field, input) in new[] { (VisitorField, "a"), (PlayerField, "b") })
        {
            var read = g.Add("CpuParticleWorldField", field, ("field", "string", field));
            g.Wire(read, near, input, "influence");
            var strength = g.Add("Multiply", $"Away from the {field}", ("b", "float", -60d));
            g.Wire(read, strength, "a", "influence");
            var away = g.AddMath("Multiply", $"Push of the {field}");
            g.Wire(read, away, "a", "direction"); g.Wire(strength, away, "b");
            push = push is { } first ? update.Sum(first, null, away, null) : away;
        }

        g.Block("Broken, and since when", "Starts with a hit, counts on, and is 0 again when the show starts over.\n当たると数え始め、ショーが最初に戻ると 0 になります。");
        var since = g.Add(ParticleAttributeSchema.ReadKind, "Seconds since it broke", (ParticleAttributeSchema.Attribute, "string", BrokenFor));
        var hit = g.Add("Step", "Hit: nearer than 1.4 m", ("b", "float", 1 - 1.4 / 3));
        g.Wire(near, hit, "a", "value");
        var either = g.Add("Max", "Broken before, or now");
        g.Wire(since, either, "a", "value"); g.Wire(hit, either, "b", "value");
        var broken = g.Add("Step", "Broken (1) or not (0)", ("b", "float", 1e-6));
        g.Wire(either, broken, "a", "value");
        var tick = g.Add("Mad", "One step more");
        g.Wire(broken, tick, "a", "value"); g.Wire(update.In, tick, "b", "stepDelta"); g.Wire(since, tick, "c", "value");
        var again = g.Add("Step", "The show starts over", ("b", "float", period - .1));
        g.Wire(clock, again, "a", "value");
        var keep = g.Add("Subtract", "Repaired then", ("a", "float", 1d));
        g.Wire(again, keep, "b", "value");
        var next = g.Add("Multiply", "Seconds, kept for the next step");
        g.Wire(tick, next, "a", "value"); g.Wire(keep, next, "b");
        g.Block("Colour, or the blinks of a broken one", "White blinks that get dark after some seconds.\n白く点滅し、数秒で暗くなります。");
        g.Block("Fly, or fall", "A working drone: Spring and push. A broken one: gravity alone.\n動く粒は Spring と押す力、壊れた粒は重力だけで動きます。");
        var write = g.Add(ParticleAttributeSchema.SetKind, "Remember it", (ParticleAttributeSchema.Attribute, "string", BrokenFor));
        g.Wire(update.Out, write, "signal", "then"); g.Wire(next, write, "value");

        g.Block("Fly, or fall");
        var spring = g.Add("CpuParticleSpring", "Spring to the goal", ("goal", "enum:d39718f6-2089-493a-90b6-b9cab4dafad2", 0),
            ("stiffness", "float", 5d), ("dampingRatio", "float", 1d));
        g.Wire(goal, spring, "target", "value");
        var flies = update.Sum(spring, "acceleration", push!.Value, null);
        var force = g.Add("LerpVector3", "Flies, or falls", ("b", "vector3", new[] { 0, -9.8, 0 }));
        g.Wire(flies, force, "a"); g.Wire(broken, force, "c", "value");
        var motion = g.Add("CpuParticleIntegrateMotion", "Move");
        g.Wire(update.In, motion, "position", "position"); g.Wire(update.In, motion, "velocity", "velocity");
        g.Wire(update.In, motion, "delta", "stepDelta"); g.Wire(force, motion, "acceleration", "value");
        var ground = g.Add("CollidePlane", "Ground", ("normal", "vector3", new double[] { 0, 1, 0 }), ("radius", "float", .1),
            ("bounce", "float", .45), ("friction", "float", .25));
        g.Wire(motion, ground, "position", "position"); g.Wire(motion, ground, "velocity", "velocity");
        update.Set("position", ground, "value"); update.Set("velocity", ground, "velocity");

        g.Block("Colour, or the blinks of a broken one");
        var turns = g.Add("Multiply", "Blinks: 7 a second", ("b", "float", 7d));
        g.Wire(since, turns, "a", "value");
        var part = g.Add("Fraction", "Part of a blink");
        g.Wire(turns, part, "a");
        var dark = g.Add("Step", "Second half is dark", ("b", "float", .5));
        g.Wire(part, dark, "a", "value");
        var blink = g.Add("LerpVector4", "White or nearly out", ("a", "vector4", new double[] { 9, 9, 9, 1 }), ("b", "vector4", new[] { .25, .25, .25, 1 }));
        g.Wire(dark, blink, "c", "value");
        var tired = g.Add("Smoothstep", "Runs out of power", ("b", "float", 3d), ("c", "float", 4.5));
        g.Wire(since, tired, "a", "value");
        var dying = g.Add("LerpVector4", "Goes out", ("b", "vector4", new[] { .12, .13, .16, 1 }));
        g.Wire(blink, dying, "a", "value"); g.Wire(tired, dying, "c", "value");
        var tint = g.Add("LerpVector4", "Colour of the show, or broken");
        g.Wire(colour, tint, "a", "value"); g.Wire(dying, tint, "b", "value"); g.Wire(broken, tint, "c", "value");
        var light = g.Add("Vector4ToColor", "Light colour");
        g.Wire(tint, light, "a", "value");
        update.Set("color", light, null);
    }

    // #465: its particles stay until the effect ends; their Age stops at their Lifetime.
    private static void Stay(Builder root, Guid system) => root.Replace(system, root.Node(system) with
    {
        Parameters = [.. root.Node(system).Parameters ?? [], new(ParticleStaySetting.ParameterId, ParticleStaySetting.ParameterType,
            JsonSerializer.SerializeToElement(ParticleStaySetting.Stay))]
    });

    private static GraphSnapshot WithVisitor(Builder root)
    {
        double[] warm = [8, 7, 5, 1];
        var spawn = new FireStage(false);
        // It flies where the drones are, whose Goals the emitter places.
        spawn.Set("position", spawn.G.AtEmitter(spawn.G.Add("FloatX3", "Start", ("value", "vector3", new double[] { 0, 8.2, 14 }))), "value");
        spawn.Set("life", spawn.G.Add("Float", "Lights up, then stays", ("value", "float", 1d)), null);
        spawn.Set("size", spawn.G.Add("FloatX2", "Size", ("value", "vector2", new[] { 2.4, 2.4 })), null);
        spawn.Set("color", spawn.G.Add("Color", "Warm white", ("value", "color", warm)), null);
        var update = new FireStage(true);
        var g = update.G;
        var at = g.Add("ComposeVector3", "Flies through the show");
        var time = g.Add("Time", "Time of the effect");
        foreach (var (axis, speed, reach, middle) in new[] { ("x", .8, 9d, 0d), ("y", 1.27, 2.6, 8.2), ("z", .55, 1.6, 0d) })
        {
            var turn = g.Add("Multiply", $"{axis}: speed", ("b", "float", speed));
            g.Wire(time, turn, "a");
            var wave = g.Add("Sin", $"{axis}: to and fro");
            g.Wire(turn, wave, "a");
            var place = g.Add("Mad", $"{axis}: reach and middle", ("b", "float", reach), ("c", "float", middle));
            g.Wire(wave, place, "a", "value");
            g.Wire(place, at, axis, "value");
        }
        update.Set("position", g.AtEmitter(at, "value"), "value");
        Stay(root, FireSystem(root, "Visitor", 4, ParticleEmission.Create(Guid.NewGuid(), 0, 1).ChildGraph!, spawn, update,
            FireMaterial(root, "Visitor material", GlintMaterial)));
        root.Comment("CpuDroneShowBreak · endless particles that fly from Goal to Goal, make way, and break when they are hit\n" +
            $"The show: {Drones} drones are born once on a pad and stay until the effect ends (When life ends, on the CPU Particle). Their Age stops with their life, so the show runs on Time. The Attribute Graph holds the shapes, one Point Set each. In Update, drone n reads its place on every shape's line (Sample Curve). A chain of Lerps, one per shape, moves its Goal to the next shape when that shape's time comes, " +
            "and a Spring flies the drone there. The last step is the pad again, so the show loops. To change a shape, move its knots. To add one: a Point Set, and one more row (Sample Curve → by row → in the sky → Lerp) in Update.\n" +
            "The Visitor, a bright light tagged Libera.Visitor, flies through it. Two World Fields tell each drone how near something is: Visitor collects that light, Player every Libera Field Source tagged Libera.Player in the game. " +
            "Their push is added to the Spring, so the drones make way and come back. A drone nearer than 1.4 m is hit: Broken for keeps the seconds since then, and it has no Spring any more, only gravity and the ground (Collide Plane), and blinks white, until the show starts over. " +
            "In a game, remove the Visitor and put a Field Source on the player or on a projectile.\n" +
            $"ショー：{Drones} 個の粒が一度だけ離着陸の場所に生まれ、エフェクトの終わりまで残ります（CPU Particle の「寿命が来たら」）。年齢は寿命で止まるので、ショーは Time で動きます。Attribute Graph に、形ごとに 1 つの Point Set があります。Update では、n 番目の粒がすべての形の線の上で自分の場所を読みます（Sample Curve）。形ごとに 1 つある Lerp の列が、時間が来ると Goal を次の形へ移し、" +
            "Spring が粒をそこへ飛ばします。最後は元の場所に戻るので、つなぎ目なく繰り返します。形を変えるには、点を動かします。形を足すには、Point Set を 1 つ、Update に 1 行（Sample Curve → by row → in the sky → Lerp）を足します。\n" +
            "明るい光 Visitor（タグ Libera.Visitor）が、その中を飛びます。2 つの World Field が、近くに何かがいることを粒ごとに教えます。Visitor はその光を、Player はゲームの中の Libera.Player タグの Libera Field Source を集めます。" +
            "その押す力を Spring に足すので、粒は避けて、また戻ります。1.4 m より近づかれた粒は壊れ、それからの秒数を Broken for が覚えます。もう Spring は効かず、重力と地面（Collide Plane）だけになり、ショーが最初に戻るまで白く点滅します。" +
            "ゲームでは Visitor を消し、プレイヤーや弾に Field Source を付けてください。");
        var graph = root.Graph with { AutoDestroyWhenIdle = false };
        graph = graph with
        {
            Nodes = graph.Nodes.Select(node => node.Name == "Visitor"
                ? node with { Parameters = WritingToWorldField(node.Parameters, [VisitorTag]) } : node).ToArray()
        };
        graph = GraphLayers.Ensure(graph, GraphLayer.Field, out var layer);
        var fields = new Builder();
        fields.Add("WorldFieldCollectParticles", VisitorField, ("fieldName", "string", VisitorField), ("radius", "float", 3d), ("excludeSelf", "bool", false));
        fields.Add("WorldFieldCollectExternal", PlayerField, ("fieldName", "string", PlayerField), ("radius", "float", 3d));
        return WithChild(graph, layer.Id, Tagged(fields.Graph, node => [node.Name == VisitorField ? VisitorTag : ActorSwarmTag]));
    }
}
