using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Graph;

namespace LiberaFx.Services.Samples;

// The Spawn and Update of the dots of GpuPointSetBand: a Graph Group for each thought (#358). The Point Set cards stand between the groups.
public static partial class ParticleSamples
{
    // Of two places the one nearer the middle is more likely, so the edge is soft; along the band there are thick and thin parts.
    private static GraphNodeSnapshot BandChoice()
    {
        var part = new KernelPart("How likely the first place is", exact: false);
        var uv = part.Make("BreakVector2", "Along and across", ("a", part.In("UV of the first", "Vector2"))).Node;
        var (along, across) = (new Pin(uv, "x"), new Pin(uv, "y"));
        var middle = part.Less("Near the middle", 1d, part.Make("Pow", "Only the edge", ("a", part.Make("Abs", "Way to the edge, 0 to 1", ("a", part.Less("Middle is 0", part.Times("0 to 2", across, 2d), 1d)))), ("b", 2.5)));
        var coarse = part.Make("Sin", "Coarse clumps", ("a", part.Add("Coarse, a little slanted", part.Times("47 along", along, 47d), part.Times("5 across", across, 5d))));
        var fine = part.Make("Sin", "Fine clumps", ("a", part.Add("Not together with the coarse", part.Less("Fine, slanted the other way", part.Times("83 along", along, 83d), part.Times("7 across", across, 7d)), 2d)));
        var clump = part.Add("Thick or thin, 0 to 1", part.Add("With the coarse ones", .5, part.Times("A quarter coarse", .25, coarse)), part.Times("A quarter fine", .25, fine));
        var chance = part.Times("Chance of the first place", middle, part.Add("At least a quarter", .25, part.Times("Up to three quarters", .75, clump)));
        part.Out("Lot", part.Random("Lot, 0 to 1", 17));
        part.Out("Chance", chance);
        return part.Group;
    }

    // What a dot keeps for its whole life. A few (random to a high power) are larger and brighter, or float off the band.
    private static GraphNodeSnapshot BandDot()
    {
        var part = new KernelPart("Own look of a dot", exact: false);
        part.Block("How far off the band", "Most dots lie on it, a few float up to 0.9 m above or below.\nほとんどは帯の上にあり、少しだけ、上下 0.9 m まで離れて浮きます。");
        var off = part.Less("-1 to 1", part.Times("0 to 2", part.Random("Below or above", 11), 2d), 1d);
        var few = part.Times("Down or up", part.Make("Pow", "Only a few", ("a", part.Make("Abs", "How far", ("a", off))), ("b", 24d)), part.Make("Sign", "Which side", ("a", off)));
        part.Out("Height", part.Add("Height over the band", part.Times("Most within 7 cm", off, .07), part.Times("The few up to 0.9 m", few, .9)));
        var three = part.Add("Three together", part.Add("Two together", part.Random("Side, first", 18), part.Random("Side, second", 19)), part.Random("Side, third", 22));
        part.Out("Side", part.Times("Beside its place", part.Less("Mostly near 0", three, 1.5), .7));

        part.Block("How large and how bright", "A few dots are both: large and very bright.\n少しだけ、大きくてとても明るい粒があります。");
        var rare = part.Make("Pow", "Only a few are 1", ("a", part.Random("Rare or not", 12)), ("b", 22d));
        part.Out("Brightness", part.Add("With the few very bright ones", part.Add("At least 0.5", .5, part.Times("Up to 3 more", 3d, part.Make("Pow", "Mostly dim", ("a", part.Random("Dim or bright", 13)), ("b", 3d)))), part.Times("8 more for a few", 8d, rare)));
        part.Out("Width", part.Add("With the few large ones", part.Add("At least 12 cm", .12, part.Times("Up to 17 cm more", .17, part.Make("Pow", "Mostly small", ("a", part.Random("Small or large", 14)), ("b", 2d)))), part.Times("28 cm more for a few", .28, rare)));

        part.Block("Colour of its own", "Moves the dot along the colours; one in 15 has a colour of another part.\n色の並びの上で少しずらします。15 粒に 1 つは、離れた場所の色になります。");
        var other = part.Times("A third of the colours", part.Make("Floor", "1 for a few, else 0", ("a", part.Times("Just over 1", part.Random("Another colour or not", 16), 1.07))), .33);
        part.Out("Tint", part.Add("Way along the colours", part.Times("A little", part.Random("A little earlier or later", 15), .12), other));
        return part.Group;
    }

    // Where the kept place is now. The band also turns slowly around X.
    private static GraphNodeSnapshot BandPlace()
    {
        var part = new KernelPart("Place on the band now", exact: false);
        var (position, normal, binormal) = (part.In("Position", vector: true), part.In("Normal", vector: true), part.In("Binormal", vector: true));
        var (height, side) = (part.In("Height"), part.In("Side"));
        var on = part.Make("BreakVector3", "X, Y, Z", ("a", part.Add("And beside", part.Add("Off the band", position, part.Times("Up or down", normal, height)), part.Times("To the side", binormal, side)))).Node;
        var turn = part.Times("Turned so far", part.Make("Time", "Time"), .2);
        var (cos, sin) = (part.Make("Cos", "Cosine", ("a", turn)), part.Make("Sin", "Sine", ("a", turn)));
        var (y, z) = (new Pin(on, "y"), new Pin(on, "z"));
        part.Out("Place", part.Make("ComposeVector3", "Turned around X", ("x", new Pin(on, "x")),
            ("y", part.Less("New Y", part.Times("Y, cosine", y, cos), part.Times("Z, sine", z, sin))),
            ("z", part.Add("New Z", part.Times("Y, sine", y, sin), part.Times("Z, cosine", z, cos)))), "Vector3");
        return part.Group;
    }

    // Gold, violet and cyan run along the band, each a wave of the same length a third apart; every dot twinkles at its own pace.
    private static GraphNodeSnapshot BandColour()
    {
        var part = new KernelPart("Colour now", exact: false);
        part.Block("Where in the colours", "Along the band, a little slanted, and slowly on with the time.\n帯に沿って、少し斜めに。時間とともにゆっくり進みます。");
        var uv = part.Make("BreakVector2", "Along and across", ("a", part.In("UV", "Vector2"))).Node;
        var time = part.Make("Time", "Time");
        var slanted = part.Add("A little slanted", part.Times("2.2 times over the band", new Pin(uv, "x"), 2.2), part.Times("Across", new Pin(uv, "y"), .12));
        var along = part.Add("Place in the colours", part.Less("Slowly on", slanted, part.Times("Way of the colours", time, .035)), part.In("Tint"));

        Pin Wave(string colour, string words, string japanese, double third, double red, double green, double blue)
        {
            part.Block(colour, words + "\n" + japanese);
            var at = third == 0 ? along : part.Less($"{colour}: later", along, third);
            var wave = part.Add($"{colour}: 0 to 1", .5, part.Times($"{colour}: half", .5, part.Make("Cos", $"{colour}: wave", ("a", part.Times($"{colour}: angle", at, 6.2832)))));
            return part.Times(colour, part.Vector($"{colour}: colour", red, green, blue), part.Make("Pow", $"{colour}: narrow", ("a", wave), ("b", 3d)));
        }
        var gold = Wave("Gold", "The first of three waves. Change its colour here.", "3 つの波の 1 つ目です。色はここで変えます。", 0, 1, .42, .06);
        var violet = Wave("Violet", "The same wave, a third later.", "同じ波を 3 分の 1 ずらします。", .3333, .55, .13, 1);
        var cyan = Wave("Cyan", "The same wave, two thirds later.", "同じ波を 3 分の 2 ずらします。", .6667, .03, .5, 1);

        part.Block("Twinkle", "Every dot has its own pace and start.\n粒ごとに、速さと始まりが違います。");
        var pace = part.Times("Time at its pace", time, part.Add("Own pace", 1.5, part.Times("Up to 4 more", 4d, part.Random("Slow or fast", 20))));
        var twinkle = part.Add("Twinkle, never dark", .72, part.Times("28 %", .28, part.Make("Sin", "Up and down", ("a", part.Add("Where it is in its twinkle", pace, part.Times("Own start", 6.2832, part.Random("Early or late", 21)))))));

        part.Block("All together", "The three colours, as bright as this dot is now.\n3 つの色を足し、この粒の今の明るさを掛けます。");
        var shine = part.Times("With its twinkle", part.Times("As bright as the dot", part.Add("And cyan", part.Add("Gold and violet", gold, violet), cyan), part.In("Brightness")), twinkle);
        var lanes = part.Make("BreakVector3", "Red, green, blue", ("a", shine)).Node;
        part.Out("Color", part.Make("ComposeVector4", "Opaque", ("r", new Pin(lanes, "x")), ("g", new Pin(lanes, "y")), ("b", new Pin(lanes, "z")), ("a", 1d)), "Vector4");
        return part.Group;
    }

    private static (KernelGraph[] Kernels, GraphNodeSnapshot[] Groups) BandKernels(DslLoweringOptions options)
    {
        static string Read(KernelCards kernel, string attribute, string place)
        {
            var index = GpuPointSets.Attributes.ToList().IndexOf(attribute);
            return kernel.Node(new() { Id = $"{place}{attribute}", Op = GpuOp.PointSetRead, Type = GpuPointSets.AttributeType(index), Inputs = [place], ComponentIndex = index });
        }
        // Where the dot is now, and how it looks there: the same at Spawn and at each Update.
        static void Follow(KernelCards kernel, string place, Func<string, string> own)
        {
            var on = kernel.Group("onTheBand", BandPlace(), ("Position", Read(kernel, "Position", place)), ("Normal", Read(kernel, "Normal", place)),
                ("Binormal", Read(kernel, "Binormal", place)), ("Height", own("Height")), ("Side", own("Side")))("Place");
            var emitter = kernel.Node(new() { Id = "emitter", Op = GpuOp.ReadUniform, Type = GpuType.Float3, Uniform = "emitterPosition" });
            kernel.Write("Position", kernel.Node(new() { Id = "atTheEmitter", Op = GpuOp.Add, Type = GpuType.Float3, Inputs = [emitter, on] }));
            kernel.Write("Color", kernel.Group("colour", BandColour(), ("UV", Read(kernel, "UV0", place)), ("Tint", own("Tint")), ("Brightness", own("Brightness")))("Color"));
            kernel.Write("Size", kernel.Node(new() { Id = "bothSides", Op = GpuOp.Compose, Type = GpuType.Float2, Inputs = [own("Width"), own("Width")] }));
        }

        var spawn = new KernelCards(GpuDsl.Compile("""
            @Place = pointSetSample("Band:surface:1", -1);
            @Color = pointSetSample("Band:surface:2", -1);
            @Velocity = float3(0, 0, 0);
            @Lifetime = 1000;
            """, "spawn", KernelStage.Spawn, options: options), "Dots");
        var (first, second) = (spawn.Written("Place"), spawn.Written("Color"));
        var choice = spawn.Group("choice", BandChoice(), ("UV of the first", Read(spawn, "UV0", first)));
        var likely = spawn.Node(new() { Id = "likely", Op = GpuOp.LessThan, Type = GpuType.Bool, Inputs = [choice("Lot"), choice("Chance")] });
        var place = spawn.Node(new() { Id = "place", Op = GpuOp.Select, Type = GpuType.Float4, Inputs = [likely, first, second] });
        spawn.Write("Place", place);
        var dot = spawn.Group("dot", BandDot());
        foreach (var attribute in new[] { "Height", "Side", "Brightness", "Width", "Tint" }) spawn.Write(attribute, dot(attribute));
        Follow(spawn, place, dot);

        var update = new KernelCards(new KernelGraph { Id = "update", Stage = KernelStage.Update }, "Dots");
        Follow(update, update.Attribute("Place", GpuType.Float4), name => update.Attribute(name, GpuType.Float));
        return ([spawn.Kernel, update.Kernel], [.. spawn.Groups, .. update.Groups]);
    }
}
