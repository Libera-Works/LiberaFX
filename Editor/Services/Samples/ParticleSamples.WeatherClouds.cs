using LiberaFx.Models.Graph;

namespace LiberaFx.Services.Samples;

// #163 Clouds: a few large sprites, each a whole cloud. What does not move is in a picture that is drawn once: the form, its lumps and the light on them.
// A material runs for every pixel of the card, so it only does what moves.
public static partial class ParticleSamples
{
    // A card shows the middle part of the square picture only: the rest is empty and would cost as much as the cloud.
    private const float CloudHeight = .76f;
    private const string CloudHole = "Hole";
    public const string WeatherCloudsName = "WeatherClouds", WeatherCloudsOpenName = "WeatherCloudsOpen";

    // Where the balls are on the square picture (0 to 1, from the lower left), and their radius.
    private static readonly (float X, float Y, float R)[] CloudBalls = [(.55f, .50f, .19f), (.40f, .43f, .13f), (.66f, .41f, .12f), (.47f, .62f, .09f), (.28f, .42f, .10f), (.76f, .42f, .10f), (.19f, .37f, .06f)];
    private static readonly (float X, float Y, float R)[] LowCloudBalls = [(.45f, .43f, .14f), (.62f, .40f, .10f), (.34f, .38f, .08f), (.73f, .375f, .07f)];

    private sealed record CloudCard(string Name, double[] At, double Large, double Cover, bool Low);

    private static GraphSnapshot WeatherClouds(bool opens)
    {
        var root = new Builder();
        double[] light = opens ? [0, .4, 9] : [9, 8, -3];
        CloudCard[] cards = [new("Cloud far behind", [-8.6, 1.7, 9], 9, .75, true), new("Cloud", [.2, -.35, 0], 10.8, 1, false), new("Small cloud", [8.9, .3, 6], 6.5, .85, true)];
        // Where the light is, seen from the middle of a card, in parts of its width; down is positive as in a picture.
        (float X, float Y) From(CloudCard card) => ((float)((light[0] - card.At[0]) / card.Large), (float)((card.At[1] - light[1]) / card.Large));
        root.Block("The clouds as pictures", "Drawn once: balls melted together, lumps, and the light on them. Move the balls to make another cloud.\n一度だけ描く絵です。溶け合わせた球、こぶ、そこに当たる光。球を動かすと別の雲になります。");
        var tall = root.AddProcedural("ProceduralTexture", "Tall cloud", CloudPicture(CloudBalls, 3, From(cards[1]), opens, parts: opens));
        var low = root.AddProcedural("ProceduralTexture", "Low cloud", CloudPicture(LowCloudBalls, 21, From(cards[2]), opens, parts: false));
        var noise = root.AddProcedural("ProceduralTexture", "Cloud noise", BreathNoise(false));
        root.Block("The materials", "Only what moves: a slow noise bends the picture a little.\n動く部分だけです。ゆっくり動くノイズが、絵を少し曲げます。");
        Guid Bends(string name, Guid picture)
        {
            var made = root.AddProcedural("ProceduralMaterial", name, CloudBends());
            root.Wire(picture, made, "texture0", "value"); root.Wire(noise, made, "texture1", "value");
            return made;
        }
        var lowLook = Bends("Low cloud material", low);
        Guid tallLook;
        if (opens) { tallLook = root.AddProcedural("ProceduralMaterial", "Opening cloud material", CloudOpens()); root.Wire(tall, tallLook, "texture0", "value"); }
        else tallLook = Bends("Tall cloud material", tall);
        root.Block("The clouds", "One particle each, one behind the other: so there is depth when the camera moves.\n雲ごとに粒 1 つ。前後にずらして置くので、カメラが動くと奥行きが見えます。");
        root.Add("OwnerMatrix", "Owner Matrix"); // where the game puts the effect
        foreach (var card in cards) CloudSprite(root, card, card.Low ? lowLook : tallLook, opens && !card.Low ? From(card) : null);
        return root.Graph with { AutoDestroyWhenIdle = false };
    }

    private static void CloudSprite(Builder root, CloudCard card, Guid material, (float X, float Y)? hole)
    {
        var spawn = new FireStage(update: false);
        spawn.Set("position", spawn.G.AtEmitter(spawn.G.Add("FloatX3", "Its place", ("value", "vector3", card.At))), "value");
        spawn.Set("velocity", spawn.G.Add("FloatX3", "Slow wind", ("value", "vector3", new[] { .06, 0, 0 })), null);
        spawn.Init((600, 600), [card.Large, card.Large * CloudHeight], 0, [1, 1, 1, card.Cover]);
        var (update, motion) = Falling(0);
        Moved(update, motion);
        if (hole is { } at)
        {
            var g = update.G;
            g.Block("The hole", "Where it is on the card, how wide it is, and how ragged its wall is. The curves run with the age.\n穴の場所、広さ、壁のほつれ具合です。カーブは経過時間で進みます。");
            Guid Curve(string name, params (double At, double Value)[] keys)
            {
                var curve = g.AddCurve(name, new([.. keys.Select(key => new FCurveKey(Guid.NewGuid(), key.At, key.Value, 0, 0, CurveInterpolation.Cubic))]));
                g.Wire(update.In, curve, "time", "age");
                return curve;
            }
            var told = g.Add("ComposeVector4", CloudHole, ("r", "float", .5 + at.X), ("g", "float", .5 + at.Y / CloudHeight));
            // One divided by the width, so that the material multiplies.
            var width = g.Add("Divide", "1 divided by its width", ("a", "float", 1d));
            g.Wire(Curve("How wide the hole is, in parts of the card", (0, .00001), (1.5, .00001), (3.0, .09), (5.0, .18), (8, .25), (14, .30)), width, "b");
            g.Wire(width, told, "b");
            g.Wire(Curve("How ragged its wall is", (0, 1), (3, 1), (5, .55), (14, .4)), told, "a");
            var set = g.Add("CpuParticleSetMaterial", "Tell the material", ("parameterName", "string", CloudHole), ("type", "string", "FloatX4"));
            g.Wire(update.Out, set, "signal", "then"); g.Wire(told, set, "value", "value");
        }
        FireSystem(root, card.Name, 1, CloudBurst(1), spawn, update, material);
    }

    private static GraphSnapshot CloudBurst(int count) => ParticleEmission.Create(Guid.NewGuid(), 0, count).ChildGraph!;

    // Drawn once. Finished: colour and cover. In parts (for the cloud that opens): red thickness, green its own light, blue how ragged, alpha the lumps' bright sides.
    private static (ProceduralRecipe, PictureSteps) CloudPicture((float X, float Y, float R)[] balls, uint seed, (float X, float Y) light, bool behind, bool parts)
    {
        var s = new PictureSteps((byte)(0x70 + seed));
        uint Number(double value) => s.Add(1, "Number", [], [(float)value, (float)value, (float)value, (float)value]);
        uint Plus(string name, uint a, uint b) => s.Add(17, name, [a, b]);
        uint Less(string name, uint a, uint b) => s.Add(19, name, [a, b]);
        uint Times(string name, uint a, double b) => s.Add(18, name, [a, Number(b)]);
        s.Block("The large form", "The nearest ball counts. Round on top, nothing outside.\nいちばん近い球を使います。");
        var uv = s.Add(3, "Only the middle of the height", [0], [1, CloudHeight]);
        uint near = 0;
        foreach (var (x, y, r) in balls)
        {
            var ball = s.Add(5, "Ball", [uv], [x, 1 - y, .5f / r]);
            near = near == 0 ? ball : s.Add(20, "Nearer ball", [near, ball]);
        }
        var form = s.Curve("Round", near, (0, 1), (.25, .75), (.5, 0), (.75, -1.0), (1, -1.2));
        s.Block("Lumps", "Three sizes of round heads: large ones count most, the smallest are only on top.\n3 つの大きさのこぶ。大きいものほど強く効きます。");
        uint Heads(string name, float cells, uint own) => s.Curve(name + ", round", s.Add(28, name, [s.Noise(name, "worleyF1", uv, cells, cells, own)], [0]), (0, 1), (.475, .75), (.95, 0), (1, 0));
        var lumps = Plus("Lumps", Plus("Large and middle", Times("Large", Heads("Large heads", 4, seed), .50), Times("Middle", Heads("Middle heads", 9, seed + 1), .32)), Times("Small", Heads("Small heads", 20, seed + 2), .18));
        var bends = s.Add(ProceduralResourceSchema.CurlNoiseKind, "Bends", [uv], [4, 4, 0, 0, 2, .4f], seed: seed + 3);
        var bent = s.Add(ProceduralResourceSchema.DisplaceKind, "Bent lumps", [lumps, bends], [.055f, 0], "vector");
        var wisps = s.Noise("Wisps", "fbm", uv, 6, 6, seed + 4, 6, .55f);
        var loose = s.Add(ProceduralResourceSchema.DisplaceKind, "The form, loosened", [form, bends], [.05f, 0], "vector");
        s.Block("Put together", "Lumps on top, wisps below, a flat foot, and nothing at the rim of the picture.\n上はこぶ、下はほつれ、底は平らにします。絵の縁には何も置きません。");
        var up = s.Add(4, "Up", [uv], [0, -1, 1]);
        var heads = s.Add(18, "Lumps on top", [Plus("Lumps, less their middle", bent, Number(-.36)), s.Curve("More on top", up, (0, .16), (.25, .24), (.55, .8), (1, .8))]);
        var torn = s.Add(18, "Wisps below", [Plus("Wisps, less their middle", wisps, Number(-.5)), s.Curve("More below", up, (0, .66), (.25, .61), (.55, .3), (1, .3))]);
        var foot = s.Curve("A flat foot, and the rim", up, (0, -2), (.20, -1.2), (.28, -.28), (.38, 0), (.76, 0), (.88, -1.2), (1, -1.2));
        var sides = s.Curve("Nothing at the left and right", s.Add(4, "Across", [uv], [1, 0, 0]), (0, -1.4), (.04, -.7), (.15, 0), (.85, 0), (.96, -.7), (1, -1.4));
        var all = Plus("All", Plus("Form and lumps", Times("Form", loose, .52), Plus("Details", heads, torn)), Plus("Foot and sides", Plus("Foot", foot, Number(.08)), sides));
        var thick = s.Add(24, "Thickness", [Times("A little less than 1", all, .833)]);
        s.Block("Light", "Thinner towards the light: this side looks at it. Thin here: the light comes through.\n光の側が薄ければ、こちらは光に向いた面です。ここが薄ければ、光が通り抜けます。");
        var way = s.Add(18, "In the picture's own height", [s.Add(ProceduralResourceSchema.NormalizeKind, "Direction to the light",
            [s.Add(ProceduralResourceSchema.MaskKind, "On the card", [Less("To the light", s.Add(1, "The light", [], [.5f + light.X, .5f + light.Y, 0, 0]), uv)], [0, 1, 0, 1])]), s.Add(1, "Width, height", [], [1, 1 / CloudHeight, 0, 0])]);
        uint Rises(string name, float step, double weight) => Times(name + ", weighed", Less(name, thick, s.Add(ProceduralResourceSchema.DisplaceKind, name + ": thickness there", [thick, way], [step, 0], "vector")), weight);
        var lit = Plus("Looks at the light", Plus("Lumps", Number(.5), Rises("A little nearer", .014f, 1.7)), Rises("Nearer", .07f, 1.0));
        var fine = s.Add(18, "Not where there is no cloud", [Times("Fine", Plus("Up and down", s.Noise("Fine lumps", "fbm", uv, 16, 16, seed + 5, 4, .55f), Number(-.5)), .15), s.Add(26, "In the cloud", [thick], [0, .25f])]);
        var here = s.Add(24, "Thickness with fine lumps", [Plus("Fine lumps on top", thick, fine)]);
        var shade = Plus("With fine lumps", lit, Times("Fine ones, brighter", fine, 1.6));
        uint tone;
        if (behind)
        {
            var glow = s.Curve("Near the light", s.Add(5, "How far is the light", [uv], [.5f + light.X, .5f + light.Y, 1.1f]), (0, 1.2), (.15, .85), (.35, .55), (.65, .30), (1, .19));
            var thin = s.Curve("Comes through", here, (0, 1), (.08, .66), (.2, .32), (.45, .09), (1, .02));
            tone = Plus("Through and from the side", s.Add(18, "Through", [thin, glow]), Times("Side", s.Add(18, "Only where it is thin", [s.Curve("Thin on the whole", thick, (0, 1), (.25, .85), (.5, .5), (.75, .22), (1, .12)), Plus("Less the middle", shade, Number(-.42))]), .5));
            if (parts)
            {
                s.Block("The parts", "The material puts them together again, because the hole changes them.\n穴で変わるので、組み立てはマテリアルがします。");
                var rags = Plus("Large and small rags", Times("Large rags", Plus("Large, less its middle", s.Noise("Large rag noise", "fbm", uv, 7, 7, seed + 6, 4, .5f), Number(-.5)), 1.3), Times("Small rags", Plus("Small, less its middle", s.Noise("Small rag noise", "fbm", uv, 22, 22, seed + 7, 3, .5f), Number(-.5)), .55));
                uint Unit(string name, uint value) => s.Add(24, name, [value]);
                return (s.Result(s.Add(42, "Parts of the cloud", [here, Unit("Its own light", tone), Unit("How ragged", Plus("Around a half", rags, Number(.5))), Unit("Bright sides", shade)]), 1024), s);
            }
        }
        else tone = s.Add(18, "Darker below", [shade, s.Curve("Light from above", up, (0, .6), (.3, .74), (.7, 1.05), (1, 1.15))]);
        s.Block("Colour and cover", "Thin is soft.\n薄い所は透けます。");
        return (s.Result(s.Add(29, "Cloud", [CloudColours(s, tone, behind), CloudCover(s, here)]), 1024), s);
    }

    private static uint CloudCover(PictureSteps s, uint thick) => s.Curve("Thin is soft", thick, (0, 0), (.04, .08), (.10, .36), (.2, .68), (.4, .92), (.7, .985), (1, 1));

    private static uint CloudColours(PictureSteps s, uint tone, bool behind) => behind
        ? s.Ramp("Core, middle, rim", tone, [(0, .050f, .050f, .080f, 1), (.16f, .12f, .10f, .12f, 1), (.38f, .48f, .28f, .17f, 1), (.68f, 1.0f, .68f, .36f, 1), (1, 1.0f, .93f, .70f, 1)], "smooth")
        : s.Ramp("Shadow to light", tone, [(0, .30f, .33f, .41f, 1), (.25f, .42f, .45f, .53f, 1), (.45f, .62f, .64f, .69f, 1), (.65f, .88f, .87f, .85f, 1), (.9f, 1.0f, .98f, .93f, 1)], "smooth");

    // The finished picture, bent a little by a noise that wanders.
    private static ProceduralRecipe CloudBends()
    {
        var s = new PictureSteps(0x7a);
        var wander = s.Texture("Wandering noise", s.Add(ProceduralResourceSchema.ScrollUvKind, "Wanders", [s.Add(3, "Large", [0], [.45f, .3f])], [1, 0, 90]), 1);
        var place = s.Add(17, "Bent place", [0, s.Add(18, "Bends a little", [s.Add(17, "Both ways", [wander, s.Add(1, "Half", [], [-.5f, -.5f, 0, 0])]), s.Add(1, "How far", [], [.022f, .024f, 0, 0])])]);
        return s.Material(s.Texture("Cloud", place), "alpha");
    }

    private static (ProceduralRecipe, PictureSteps) CloudOpens()
    {
        var s = new PictureSteps(0x7c);
        uint Plus(string name, uint a, uint b) => s.Add(17, name, [a, b]);
        uint Less(string name, uint a, uint b) => s.Add(19, name, [a, b]);
        uint Times(string name, uint a, uint b) => s.Add(18, name, [a, b]);
        uint Of(string name, uint source, int channel) => s.Add(28, name, [source], [channel]);
        uint Number(double value) => s.Add(1, "Number", [], [(float)value, (float)value, (float)value, (float)value]);
        s.Block("The hole pushes", "How far is the hole, in widths of the hole. Near it the picture is moved away from the light.\n穴までの距離を、穴の幅で測ります。近い所ほど、絵を光から遠ざけます。");
        var told = s.ParticleValue(CloudHole, 4);
        var way = s.Add(ProceduralResourceSchema.MaskKind, "On the card", [Less("To the hole", told, 0)], [0, 1, 0, 1]);
        var far = Times("Far, in holes", s.Add(ProceduralResourceSchema.LengthKind, "How far", [Times("As wide as high", way, s.Add(1, "Width, height", [], [1, CloudHeight, 0, 0]))], mode: "2"), Of("1 divided by its width", told, 2));
        var from = Times("Far, ÷ 4", far, Number(.25));
        var push = s.Curve("Pushed most near the hole", from, (0, .5), (.06, .39), (.125, .30), (.25, .18), (.5, .068), (1, 0));
        var cloud = s.Texture("Parts of the cloud", Plus("Pushed place", 0, Times("Comes from nearer to the hole", way, push)));
        s.Block("The hole eats", "What is near is gone. The ragged part of the picture makes the wall uneven.\n近い所は消えます。ほつれの絵が、壁をでこぼこにします。");
        var ragged = Times("As ragged as now", Plus("Around 0", Of("How ragged", cloud, 2), Number(-.5)), Of("Raggedness", told, 3));
        var eaten = s.Add(24, "Eaten", [Plus("Rags less distance", ragged, s.Curve("Less with the distance", from, (0, 1.2), (.25, .35), (.375, -.1), (.5, -.6), (1, -2)))]);
        var left = s.Add(24, "What is left", [Less("Thickness less what is eaten", Of("Thickness", cloud, 0), eaten)]);
        s.Block("Light", "The new wall looks at the light: its lumps shine, and its thin rim most.\n新しい壁は光に向くので、こぶが光り、薄い縁がいちばん光ります。");
        var wall = s.Curve("Near the wall", from, (0, 1), (.3, .85), (.42, .36), (.65, .1), (1, .02));
        var shines = Times("The wall shines", wall, Plus("Lumps and rim", Of("Bright sides", cloud, 3), s.Curve("Thin rim", left, (0, .55), (.12, .3), (.4, 0), (1, -.35))));
        return (s.Material(s.Add(29, "Cloud", [CloudColours(s, Plus("Its own light and the wall", Of("Its own light", cloud, 1), shines), true), CloudCover(s, left)]), "alpha"), s);
    }
}
