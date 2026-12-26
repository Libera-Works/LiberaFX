using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Graph;

namespace LiberaFx.Services.Samples;

// The Spawn and Update of the GPU sparks of SparkPortal: a Graph Group for each thought, the same ones as the blocks of PortalSystem. Point Sets, noise and
// the floor have no node that a group in a kernel can hold; their cards stand between the groups.
public static partial class ParticleSamples
{
    private static Func<string, Pin> Lanes(KernelPart part, string name, Pin four)
    {
        var node = part.Make("BreakVector4", name, ("a", four)).Node;
        return lane => new(node, lane);
    }

    private static Pin PortalMiddle(KernelPart part) => part.Make("TransformPoint", "Middle of the ring",
        ("matrix", part.Emitter()), ("point", new[] { 0, PortalHeight, 0 }));

    // The two points of the ring beside a turn, and how far it is between them.
    private static void PortalBetween(KernelPart part, Pin turn)
    {
        var at = part.Times("In points", part.Make("Fraction", "Part of a turn", ("a", turn)), (double)PortalPoints);
        var low = part.Make("Floor", "Point before", ("a", at));
        part.Out("Before", low);
        part.Out("After", part.Times("The last is followed by the first", part.Make("Fraction", "Round again", ("a", part.Times("In turns", part.Add("Point after", low, 1d), 1d / PortalPoints))), (double)PortalPoints));
        part.Out("Between", part.Less("Between them", at, low));
    }

    // Behind the point that draws the circle, later everywhere, in clumps.
    private static GraphNodeSnapshot PortalWhere(PortalSparks sparks)
    {
        var part = new KernelPart("Where on the ring");
        part.Block("Turn", "At first only behind the point that draws the circle, later everywhere. Two waves that run along push the sparks into clumps and leave gaps.\n" +
            "はじめは円を描く点の後ろだけ、火がついたら全体です。回る 2 つの波が、火花を固まりとすき間に分けます。");
        var second = Lanes(part, "Bend, throw, growth, second", part.In("Ring numbers", "Vector4"))("w");
        var head = part.Times("Turns drawn", second, 1.45);
        var even = part.Make("Smoothstep", "The ring has caught", ("a", second), ("b", PortalCatches - .15), ("c", PortalCatches + .15));
        var near = part.Make("Pow", "Most near the point", ("a", part.Random("Anywhere", 1)), ("b", part.Make("Lerp", "How near", ("a", 3.5), ("b", 1d), ("c", even))));
        var turn = part.Less("Turn", part.Add("From the top", head, 1.25), part.Times("Behind the point", near, part.Make("Min", "Part of the circle", ("a", head), ("b", 1d))));
        Pin Wave(string name, int count, double run, double much) => part.Times(name, part.Make("Sin", name + ": wave", ("a",
            part.Less(name + ": place", part.Times(name + ": around", turn, count * Math.Tau), part.Times(name + ": runs", second, run)))), much * sparks.Clump / Math.Tau);
        var clumped = part.Add("Turn in clumps", part.Add("With large clumps", turn, Wave("Large clumps", 2, 5, .3)), Wave("Small clumps", 7, 20, .09));
        part.Out("Turn", clumped);
        part.Block("Points beside it, and the noise", "The ring is 64 points: the two beside the spark, and how far it is between them. The noise turns with the ring.\n" +
            "輪は 64 個の点です。火花の両どなりの点と、そのあいだのどこかを出します。ノイズは輪といっしょに回ります。");
        PortalBetween(part, clumped);
        var turned = part.Less("Turns with the ring", part.Times("Turn as an angle", clumped, Math.Tau), part.Times("Own turn", second, 2.2));
        part.Out("Place in the noise", part.Make("ComposeVector3", "Round, and on with time", ("x", part.Times("Noise x", part.Make("Cos", "Turned cos", ("a", turned)), 1.9)),
            ("y", part.Times("Noise y", part.Make("Sin", "Turned sin", ("a", turned)), 1.9)), ("z", part.Times("Noise over time", second, 1.7))), "Vector3");
        return part.Group;
    }

    // The noise, and the places where the ring bends out. The tufts come and go.
    private static GraphNodeSnapshot PortalTuft()
    {
        var part = new KernelPart("Tufts");
        var (noise, numbers) = (part.In("Noise"), Lanes(part, "Bend, throw, growth, second", part.In("Ring numbers", "Vector4")));
        var breath = part.Add("Breath", 2.1, part.Times("Up to 0.7", .7, part.Make("Sin", "Breathes", ("a", part.Times("Breath time", numbers("w"), 3.1)))));
        part.Out("Tuft", part.Add("Tuft", part.Times("Noise now", noise, breath), part.Times("Where it bends out", numbers("x"), 3.5)));
        return part.Group;
    }

    // On the ring, moving along it. Smaller ring, slower sparks.
    private static GraphNodeSnapshot PortalStart(PortalSparks sparks)
    {
        var part = new KernelPart("Place and speed");
        part.Block("Place", "Between its two points, on a line of its own a little inside or outside of the ring.\n両どなりの点のあいだで、輪の少し内側か外側の、自分の線の上です。");
        var (tuft, numbers, radius) = (part.In("Tuft"), Lanes(part, "Bend, throw, growth, second", part.In("Ring numbers", "Vector4")), part.Make("BreakVector2", "Radius", ("a", part.In("Radius", "Vector2"))));
        var (place, along) = PortalPlaceBetween(part);
        var line = part.Add("Line", part.Add("1 + own", 1d, part.Times("Off the line", part.Less("To both sides", part.Times("Twice", part.Random("Inside or outside", 2), 2d), 1d),
            part.Times("How far off", part.Random("Far or near", 3), sparks.Scatter * 2))), part.Times("Tufts lie further out", tuft, .03));
        var middle = PortalMiddle(part);
        var way = part.Less("From the middle to the ring", place, middle);
        part.Out("Position", part.Add("Start", middle, part.Times("Own line", way, line)), "Vector3");
        part.Out("Line", line);
        part.Block("Speed", "Along the ring, outward, and a little in depth. Smaller ring, slower sparks.\n輪に沿った向き、外向き、そして少し奥行きの向きです。輪が小さいほど遅くなります。");
        var speed = part.Times("Speed along the ring", part.Times("Throw", part.Between("Own speed", 5, sparks.Speed), numbers("y")), part.Add("Slower when small", .45, part.Times("By the radius", radius, .55 / PortalRadius)));
        var outward = part.Times("Speed outward", part.Add("Tufts fly further", part.Between("Own outward speed", 6, sparks.Outward), part.Times("Only the tufts", part.Make("Max", "Not below 0", ("a", tuft), ("b", 0d)), sparks.Tuft)), numbers("y"));
        var away = part.Times("Away", part.Make("NormalizeVector3", "Outward", ("a", way)), part.Add("With the ring while it widens", outward, numbers("z")));
        var depth = part.Make("ComposeVector3", "In depth", ("x", 0d), ("y", 0d), ("z", part.Between("Speed in depth", 7, (-.7, .7))));
        part.Out("Velocity", part.Add("Start velocity", part.Add("Along and away", part.Times("Along", along, speed), away), depth), "Vector3");
        part.Out("Along", speed); part.Out("Out", outward);
        return part.Group;
    }

    // In a tuft they are brighter and live longer.
    private static GraphNodeSnapshot PortalLook(PortalSparks sparks)
    {
        var part = new KernelPart("Light and life");
        var tuft = part.In("Tuft");
        var bright = part.Times("Own light", part.Make("Clamp", "Weak in the gaps", ("a", part.Add("Bright in a tuft", .8, part.Times("Tuft adds", tuft, .75))), ("b", .16), ("c", 1.5)), sparks.Light);
        part.Out("Bright", bright);
        part.Out("Color", part.Make("ComposeVector4", "Light, heat in the alpha", ("r", bright), ("g", bright), ("b", bright), ("a", sparks.Heat[0].Item2)), "Vector4");
        part.Out("Life", part.Times("Life in seconds", part.Between("Own life", 8, sparks.Life), part.Make("Max", "Not too short", ("a", part.Add("Longer in a tuft", 1d, part.Times("Tuft: longer", tuft, .6))), ("b", .3))));
        part.Out("Size", part.Make("ComposeVector2", "Width in metres", ("x", sparks.Width), ("y", sparks.Width)), "Vector2");
        return part.Group;
    }

    // Place and direction between the two points.
    private static (Pin Place, Pin Along) PortalPlaceBetween(KernelPart part)
    {
        var between = part.In("Between");
        Pin Mixed(string what) => part.Make("LerpVector3", what + " between the points", ("a", part.In(what + " before", "Vector3")), ("b", part.In(what + " after", "Vector3")), ("c", between));
        return (Mixed("Place"), Mixed("Direction"));
    }

    // Held: a step along the ring, however it bends.
    private static GraphNodeSnapshot PortalStep(bool eddies)
    {
        var part = new KernelPart("A step along the ring");
        var step = part.Step();
        var radius = part.Make("Max", "Not 0", ("a", part.Make("BreakVector2", "Radius", ("a", part.In("Radius", "Vector2")))), ("b", .05));
        var turn = part.Add("Next turn", part.In("Turn"), part.Make("Divide", "Part of a turn in this step", ("a", part.Times("Way along", part.In("Along"), step)), ("b", part.Times("Once round", radius, Math.Tau))));
        part.Out("Turn", turn);
        part.Out("Line", part.Add("Next line", part.In("Line"), part.Make("Divide", "Way out in radii", ("a", part.Times("Way out", part.In("Out"), step)), ("b", radius))));
        PortalBetween(part, turn);
        if (eddies) part.Out("Place in the eddies", part.Times("Size of the eddies", part.Particle("position"), 1.4), "Vector3");
        return part.Group;
    }

    // Gravity, drag and eddies.
    private static GraphNodeSnapshot PortalWeight(PortalSparks sparks)
    {
        var part = new KernelPart("Weight");
        var step = part.Step();
        var push = part.Add("All forces", part.Times("Push of the eddies", part.In("Eddies", "Vector3"), sparks.Noise), part.Make("ComposeVector3", "Falls", ("x", 0d), ("y", sparks.Gravity), ("z", 0d)));
        var speed = part.Add("Speed now", part.Times("Slower by drag", part.Particle("velocity"), part.Less("What drag leaves", 1d, part.Times("Drag in this step", step, sparks.Drag))), part.Times("Push in this step", push, step));
        part.Out("Velocity", speed, "Vector3");
        part.Out("Position", part.Add("Moved", part.Particle("position"), part.Times("Way in this step", speed, step)), "Vector3");
        part.Out("Floor", part.Make("TransformPoint", "On the floor", ("matrix", part.Emitter()), ("point", new[] { 0d, 0, 0 })), "Vector3");
        return part.Group;
    }

    // On the ring; and if the sparks leave it, each lets go after a time of its own.
    private static GraphNodeSnapshot PortalHeld(PortalSparks sparks, bool runs)
    {
        var part = new KernelPart(runs ? "On the ring" : "On the ring, then free");
        var growth = Lanes(part, "Bend, throw, growth, second", part.In("Ring numbers", "Vector4"))("z");
        var (ring, along) = PortalPlaceBetween(part);
        var middle = PortalMiddle(part);
        var way = part.Less("From the middle to the ring", ring, middle);
        var place = part.Add("Place on the ring", middle, part.Times("Own line", way, part.In("Line")));
        var speed = part.Add("Speed on the ring", part.Times("Along the ring", along, part.In("Along")),
            part.Times("Away from it", part.Make("NormalizeVector3", "Outward", ("a", way)), part.Add("With the ring", part.In("Out"), growth)));
        if (!runs)
        {
            var free = part.Make("Step", "Let go", ("a", part.Particle("age")), ("b", part.Between("Seconds held", 11, sparks.Held)));
            Pin Then(string name, Pin held, string pin) => part.Make("LerpVector3", name, ("a", held), ("b", part.In(pin, "Vector3")), ("c", free));
            (place, speed) = (Then("On the ring, then free", place, "Free place"), Then("Speed on the ring, then free", speed, "Free speed"));
        }
        part.Out("Position", place, "Vector3");
        part.Out("Velocity", speed, "Vector3");
        return part.Group;
    }

    // The heat is in the alpha; the material makes the color from it.
    private static GraphNodeSnapshot PortalCools(PortalSparks sparks)
    {
        var part = new KernelPart("Cools down");
        var bright = part.In("Bright");
        var heat = part.Curve("Heat", part.Make("Divide", "Age ÷ life", ("a", part.Particle("age")), ("b", part.Make("Max", "Never 0", ("a", part.Particle("life")), ("b", .0001)))), sparks.Heat);
        part.Out("Color", part.Make("ComposeVector4", "Light, heat in the alpha", ("r", bright), ("g", bright), ("b", bright), ("a", heat)), "Vector4");
        return part.Group;
    }

    private static (KernelGraph[] Kernels, GraphNodeSnapshot[] Groups) PortalKernels(PortalSparks sparks, bool runs)
    {
        static string Number(KernelCards kernel, string id, GpuType type, params double[] value) => kernel.Node(new() { Id = id, Op = GpuOp.Constant, Type = type, Value = [.. value] });
        static string Sample(KernelCards kernel, string id, string index) => kernel.Node(new() { Id = id, Op = GpuOp.PointSetSample, Type = GpuType.Float4, Inputs = [index], Resource = PortalPointSet, ComponentIndex = GpuPointSets.Domains.ToList().IndexOf("vertex"), Value = [] });
        static string Read(KernelCards kernel, string attribute, string location)
        {
            var index = GpuPointSets.Attributes.ToList().IndexOf(attribute);
            return kernel.Node(new() { Id = location + attribute, Op = GpuOp.PointSetRead, Type = GpuPointSets.AttributeType(index), Inputs = [location], ComponentIndex = index });
        }
        // The wires of PortalPlaceBetween, and the numbers of the point before.
        static (string Pin, string Wire)[] Ring(KernelCards kernel, Func<string, string> at)
        {
            var (before, after) = (Sample(kernel, "before", at("Before")), Sample(kernel, "after", at("After")));
            return [("Between", at("Between")), ("Place before", Read(kernel, "Position", before)), ("Place after", Read(kernel, "Position", after)),
                ("Direction before", Read(kernel, "Normal", before)), ("Direction after", Read(kernel, "Normal", after)), ("Ring numbers", Read(kernel, "Color", before))];
        }

        var spawn = new KernelCards(new KernelGraph { Id = "spawn", Stage = KernelStage.Spawn }, sparks.Name);
        var where = spawn.Group("where", PortalWhere(sparks), ("Ring numbers", Read(spawn, "Color", Sample(spawn, "anyPoint", Number(spawn, "first", GpuType.Float, 0)))));
        var ring = Ring(spawn, where);
        var noise = spawn.Node(new() { Id = "tuftNoise", Op = GpuOp.Fbm, Type = GpuType.Float, Inputs = [where("Place in the noise"), Number(spawn, "noiseSeed", GpuType.UInt, 3), Number(spawn, "octaves", GpuType.Int, 2), Number(spawn, "gain", GpuType.Float, .5)] });
        var tuft = spawn.Group("tuft", PortalTuft(), ("Noise", noise), ring[^1])("Tuft");
        var start = spawn.Group("start", PortalStart(sparks), [("Tuft", tuft), ("Radius", Read(spawn, "UV1", "before")), .. ring]);
        var look = spawn.Group("look", PortalLook(sparks), ("Tuft", tuft));
        spawn.Write("Turn", where("Turn"));
        foreach (var attribute in new[] { "Line", "Along", "Out", "Position", "Velocity" }) spawn.Write(attribute, start(attribute));
        foreach (var (attribute, pin) in new[] { ("Bright", "Bright"), ("Lifetime", "Life"), ("Size", "Size"), ("Color", "Color") }) spawn.Write(attribute, look(pin));

        var update = new KernelCards(new KernelGraph { Id = "update", Stage = KernelStage.Update }, sparks.Name);
        string Kept(string name) => update.Attribute(name, GpuType.Float);
        var step = update.Group("step", PortalStep(eddies: !runs), ("Radius", Read(update, "UV1", Sample(update, "anyPoint", Number(update, "first", GpuType.Float, 0)))),
            ("Turn", Kept("Turn")), ("Line", Kept("Line")), ("Along", Kept("Along")), ("Out", Kept("Out")));
        List<(string, string)> held = [.. Ring(update, step), ("Line", step("Line")), ("Along", Kept("Along")), ("Out", Kept("Out"))];
        if (!runs)
        {
            var eddies = update.Node(new() { Id = "eddies", Op = GpuOp.CurlNoise, Type = GpuType.Float3, Inputs = [step("Place in the eddies"), Number(update, "eddySeed", GpuType.UInt, 7), Number(update, "octaves", GpuType.Int, 1), Number(update, "gain", GpuType.Float, .5)] });
            var free = update.Group("weight", PortalWeight(sparks), ("Eddies", eddies));
            var (settings, up) = (Number(update, "floorSettings", GpuType.Float3, .012, sparks.Bounce, .35), Number(update, "up", GpuType.Float3, 0, 1, 0));
            string Floor(string output, string id)
            {
                if (!GpuCollideLowering.TryParse("plane:" + output, out var shape, out var inside, out var selector)) throw new InvalidOperationException(output);
                return update.Node(new() { Id = id, Op = GpuOp.CollideShape, Type = GpuCollideLowering.Type(selector), Inputs = [free("Position"), free("Velocity"), settings, free("Floor"), up], Value = [shape, inside ? 1 : 0], ComponentIndex = selector });
            }
            held.AddRange([("Free place", Floor("position", "floorPlace")), ("Free speed", Floor("velocity", "floorSpeed"))]);
        }
        var now = update.Group("held", PortalHeld(sparks, runs), [.. held]);
        foreach (var attribute in new[] { "Turn", "Line" }) update.Write(attribute, step(attribute));
        foreach (var attribute in new[] { "Position", "Velocity" }) update.Write(attribute, now(attribute));
        update.Write("Color", update.Group("cools", PortalCools(sparks), ("Bright", Kept("Bright")))("Color"));
        return ([spawn.Kernel, update.Kernel], [.. spawn.Groups, .. update.Groups]);
    }
}
