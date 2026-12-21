using System.Text.Json;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;

namespace LiberaFx.Services.Samples;

// CpuDroneShow: particles that never die and fly from shape to shape, like the lights of a drone show. Every shape is a
// Point Set (a closed Procedural Spline). In Update a chain of Lerps, one for each shape, decides where the drone's Goal is
// now, and a Spring flies it there. The last shape is the landing pad again, so the show loops without a jump.
public static partial class ParticleSamples
{
    public const string DroneShowName = "CpuDroneShow";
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
        spawn.Set("life", spawn.G.Add("Float", "Never dies", ("value", "float", 1e9)), null);
        spawn.Set("size", spawn.G.Add("FloatX2", "Light", ("value", "vector2", new[] { .55, .55 })), null);
        spawn.Set("color", spawn.G.Add("Color", "On the pad", ("value", "color", padColour)), null);

        var update = new FireStage(true);
        var g = update.G;
        var clock = g.Add("Modulo", "Time in the show", ("b", "float", period));
        g.Wire(update.In, clock, "a", "age");
        var own = g.Add("Subtract", "Own time (they do not all leave at once)");
        g.Wire(clock, own, "a", "value"); g.Wire(update.Random("Own delay", 31, 0, 1.1), own, "b", "value");
        // Number → its row and its place along the line of a shape.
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
        var size3 = g.Add("ScalarToVector3", "×3");
        g.Wire(scale, size3, "a");
        // The whole figure turns to and fro.
        var swing = g.Add("Multiply", "Swing speed", ("b", "float", .55));
        g.Wire(update.In, swing, "a", "age");
        var sine = g.Add("Sin", "To and fro");
        g.Wire(swing, sine, "a");
        var angle = g.Add("Multiply", "Up to 32 degrees", ("b", "float", 32d));
        g.Wire(sine, angle, "a", "value");
        var turned = g.Add("ComposeVector3", "Turn");
        g.Wire(angle, turned, "y");
        var figure = g.Add("Transform", "The figure in the sky", ("position", "vector3", new[] { 0, 8.2, 0 }), ("scale", "vector3", new[] { 4.6, 4.6, 4.6 }));
        g.Wire(turned, figure, "rotation", "value");

        var (goal, goalPort) = (PadPlace(g), (string?)"value");
        var pad = goal;
        var (colour, colourPort) = (g.Add("FloatX4", "Pad colour", ("value", "vector4", padColour)), (string?)null);
        var padTint = colour;
        for (var i = 0; i <= formations.Length; i++)
        {
            var begins = 1.5 + i * DroneTurnSeconds;
            var last = i == formations.Length;
            var name = last ? "Landing" : formations[i].Name;
            var arrives = g.Add("Smoothstep", $"{name}: from {begins} s", ("b", "float", begins), ("c", "float", begins + 1.6));
            g.Wire(own, arrives, "a");
            var next = g.Add("LerpVector3", $"Goal → {name}");
            g.Wire(goal, next, "a", goalPort); g.Wire(arrives, next, "c", "value");
            var tint = g.Add("LerpVector4", $"Colour → {name}");
            g.Wire(colour, tint, "a", colourPort); g.Wire(arrives, tint, "c", "value");
            if (last) { g.Wire(pad, next, "b", "value"); g.Wire(padTint, tint, "b"); }
            else
            {
                var line = g.Add("PointSetCurveSample", name, ("pointSet", "string", name));
                g.Wire(place, line, "u");
                var inRow = g.Add("MultiplyVector3", name + " by row");
                g.Wire(line, inRow, "a", "position"); g.Wire(size3, inRow, "b");
                var inSky = g.Add("TransformPoint", name + " in the sky");
                g.Wire(name == "Butterfly" ? Flap(inRow) : inRow, inSky, "point", name == "Butterfly" ? "value" : null); g.Wire(figure, inSky, "matrix", "value");
                g.Wire(inSky, next, "b", "value");
                g.Wire(g.Add("FloatX4", name + " colour", ("value", "vector4", formations[i].Colour)), tint, "b");
                var knots = sets.Add("PointSetProceduralSpline", name + " line", ("closed", "bool", name != "Globe"), ("knots", "string", Knots(formations[i].Knots)));
                sets.Wire(knots, sets.Add(PointSetTable.OutputKind, name, ("name", "string", name)), "model", "points");
            }
            (goal, goalPort, colour, colourPort) = (next, "value", tint, "value");
        }
        var emitter = g.Add("CpuParticleEmitterInput", "Emitter Input");
        var world = g.Add("TransformPoint", "Goal in the world");
        g.Wire(goal, world, "point", goalPort); g.Wire(emitter, world, "matrix", "matrix");
        update.ToGoal(stiffness: 5, damping: 1, target: world);
        var light = g.Add("Vector4ToColor", "Light colour");
        g.Wire(colour, light, "a", colourPort);
        update.Set("color", light, null);

        FireSystem(root, "Drones", 512, ParticleEmission.Create(Guid.NewGuid(), 0, Drones).ChildGraph!, spawn, update,
            FireMaterial(root, "Light material", GlintMaterial));
        root.AddChild(GraphLayers.AttributeLayerKind, "Attribute Graph", sets.Graph);
        root.Comment("CpuDroneShow · endless particles that fly from Goal to Goal\n" +
            $"{Drones} particles are born once on a pad and never die. The Attribute Graph holds the shapes, one Point Set each. In Update, drone n reads its place on every shape's line (Sample Curve). A chain of Lerps, one per shape, moves its Goal to the next shape when that shape's time comes, " +
            "and a Spring flies the drone to its Goal. The last step is the pad again, so the show loops.\n" +
            "To change a shape, move its knots. To add one: a Point Set in the Attribute Graph, and one more row (Sample Curve → by row → in the sky → Lerp) in Update.\n" +
            $"{Drones} 個の粒が一度だけ離着陸の場所に生まれ、消えません。アトリビュートグラフに、形ごとに 1 つの Point Set があります。Update では、n 番目の粒がすべての形の線の上で自分の場所を読みます（Sample Curve）。形ごとに 1 つある Lerp の列が、時間が来ると Goal を次の形へ移し、" +
            "Spring が粒を Goal へ飛ばします。最後は元の場所に戻るので、つなぎ目なく繰り返します。\n" +
            "形を変えるには、点を動かします。形を足すには、アトリビュートグラフに Point Set を 1 つ、Update に 1 行（Sample Curve → by row → in the sky → Lerp）を足します。");
        return root.Graph with { AutoDestroyWhenIdle = false };

        // Wings: the farther from the body, the farther to and fro.
        Guid Flap(Guid point)
        {
            var parts = g.Add("BreakVector3", "Wing point");
            g.Wire(point, parts, "a");
            var away = g.Add("Abs", "Distance from the body");
            g.Wire(parts, away, "a", "x");
            var beat = g.Add("Multiply", "Beats", ("b", "float", 5d));
            g.Wire(update.In, beat, "a", "age");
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
}
