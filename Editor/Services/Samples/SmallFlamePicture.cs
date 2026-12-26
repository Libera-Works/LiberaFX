using LiberaFx.Models.Graph;

namespace LiberaFx.Services.Samples;

/// <summary>
/// The materials of the samples SimpleFlame, CandleFlame and FlameInWind.
/// </summary>
internal static class SmallFlamePicture
{
    /// <summary>The particle's own place in the noise, 0 to 1: a random number that its Spawn gives to the material.</summary>
    public const string Place = "Own place";

    // V is 0 at the top of a sprite. Here 0 is the base of the flame.
    private static uint FromBase(PictureSteps s) => s.Add(3, "UV from the base", [s.Add(0, "UV", [])], [1, -1, 0, 0]);

    // A noise that rises. A sprite shows only a part of it, so many seconds pass before it comes round again.
    private static uint Rising(PictureSteps s, uint uv, string name, string kind, float part, float across, float up, float seconds, uint seed, float octaves = 1) =>
        s.Noise(name, kind, s.Add(ProceduralResourceSchema.ScrollUvKind, name + " rises", [s.Add(3, name + ", a part", [uv], [1, part])], [0, -1, seconds]), across, up, seed, octaves);

    public static readonly (float, float, float, float, float)[] Fire =
        [(0, 0, 0, 0, 1), (.08f, .03f, .002f, 0, 1), (.22f, .28f, .028f, .001f, 1), (.45f, .62f, .115f, .006f, 1), (.72f, .88f, .26f, .018f, 1), (1, 1.15f, .48f, .065f, 1)];

    /// <summary>The steps of the page docs/site/simple-flame.md: 1 the glow, 2 swayed and torn, 3 cooled, 4 coloured.</summary>
    public static ProceduralRecipe Simple(int upTo = 4) => SimpleSteps(upTo).Recipe;

    internal static (ProceduralRecipe Recipe, PictureSteps Steps) SimpleSteps(int upTo = 4)
    {
        var s = new PictureSteps(41);
        s.Block("1. Two noises that rise", "Sway is wide and slow, Tongues is fine and fast. Each particle has its own place in them, so no two flames are alike.\n「Sway」は大きくゆっくり、「Tongues」は細かく速いノイズです。粒ごとに使う場所が違うので、同じ形の炎はありません。");
        var uv = FromBase(s);
        var up = s.Add(4, "Up", [uv], [0, 1, 0]);
        var own = s.Add(17, "Own place in the noise", [uv, s.ParticleValue(Place)]);
        var sway = Rising(s, own, "Sway", "perlin", .125f, 2, 8, 8.9f, 9);
        var tongues = Rising(s, own, "Tongues", "fbm", .125f, 4, 6, 6.3f, 4, 2);
        s.Block("2. A glow, and the noises pull it", "A round glow near the ground. Sway pushes it to the sides, Tongues pulls it up. Loose at the top holds the foot still.\n地面の近くの丸い光です。「Sway」が左右へ、「Tongues」が上へ引っぱります。「Loose at the top」が足元を止めます。");
        // Wider than high. Above its middle it is pulled apart, below it stays as it is: the foot of the flame.
        var glow = s.Curve("Glow", s.Add(5, "Ball", [s.Add(3, "Wider than high", [uv], [1, 1.9f, 0, 0])], [.5f, .13f, 2.3f]), (0, 1), (.25, .84), (.5, .56), (.75, .26), (1, 0));
        var loose = s.Curve("Loose at the top", up, (0, 0), (.2, 0), (.5, .45), (1, 1));
        var swayed = s.Displace("Swayed", glow, sway, loose, .4f, 0);
        var torn = s.Displace("Torn", swayed, s.Add(4, "Up more than down", [tongues], [1, 0, .3f]), loose, 1, 90);
        s.Block("3. It cools as it rises", "Less heat is left higher up, so the tongues get thin and end in points. The Color Ramp makes colours of the heat.\n上へ行くほど熱が減るので、炎の舌は細くなり、先がとがります。最後のグラデーションが、熱を色に変えます。");
        var cooled = s.Add(19, "Cooled", [torn, s.Curve("Cooler above", up, (0, 0), (.3, .03), (.6, .2), (.85, .52), (1, 1))]);
        return (s.Material(upTo switch { 1 => glow, 2 => torn, 3 => cooled, _ => s.Ramp("Colours", cooled, Fire, "linear") }, "additive"), s);
    }

    // #488 FlameInWind: the flame of SimpleFlame, and the air of a Fluid 2D bends it. The sprite is twice as wide, so that the flame has room to lean.
    public const float AirWidth = 6, AirHeight = 2.4f, WindyWidth = 2.2f, WindyHeight = 1.3f, WindyMiddle = .58f;

    internal static (ProceduralRecipe Recipe, PictureSteps Steps) WindySteps()
    {
        var s = new PictureSteps(43);
        s.Block("1. The flame of SimpleFlame", "A glow that two rising noises pull apart: open the sample SimpleFlame for these steps. Only the sprite is twice as wide here, so that the flame has room to lean.\n上へ流れる 2 つのノイズが、丸い光を引っぱります。ここの手順は、サンプル SimpleFlame で見てください。違うのは、炎が傾く場所を空けるために、スプライトの幅が 2 倍なことだけです。");
        var sprite = s.Add(0, "UV", []);
        var uv = s.Add(3, "UV from the base", [sprite], [2, -1, 0, 0]);
        var up = s.Add(4, "Up", [uv], [0, 1, 0]);
        var own = s.Add(17, "Own place in the noise", [uv, s.ParticleValue(Place)]);
        var sway = Rising(s, own, "Sway", "perlin", .125f, 2, 8, 8.9f, 9);
        var tongues = Rising(s, own, "Tongues", "fbm", .125f, 4, 6, 6.3f, 4, 2);
        var glow = s.Curve("Glow", s.Add(5, "Ball", [s.Add(3, "Wider than high", [uv], [1, 1.9f, 0, 0])], [.5f, .13f, 2.3f]), (0, 1), (.25, .84), (.5, .56), (.75, .26), (1, 0));
        var loose = s.Curve("Loose at the top", up, (0, 0), (.2, 0), (.5, .45), (1, 1));
        var torn = s.Displace("Torn", s.Displace("Swayed", glow, sway, loose, .2f, 0), s.Add(4, "Up more than down", [tongues], [1, 0, .3f]), loose, 1, 90);
        s.Block("2. The wind bends it", "Air is the FieldOutput of the Fluid 2D: how fast the air moves, in metres a second. Displace reads it as Velocity of a fluid, so the flame goes where the air goes. Bends more above keeps the foot in its place. Gone at the sides: a gale would push the flame out of its sprite, and there it fades instead of being cut. Place in the air finds the sprite in the picture of the fluid, which is larger.\n「Air」は Fluid 2D の FieldOutput で、空気の速さ（メートル毎秒）です。Displace がこれを「速度（流体の）」として読むので、炎は空気の流れる方へ動きます。「Bends more above」が足元を止めます。強い風は炎をスプライトの外まで押すので、「Gone at the sides」が端で薄くし、切れて見えないようにします。流体の絵はスプライトより大きいので、「Place in the air」で場所を合わせます。");
        var air = s.Texture("Air", s.Add(3, "Place in the air", [sprite], [WindyWidth / AirWidth, WindyHeight / AirHeight, 0, .5f - WindyMiddle / AirHeight]));
        var bent = s.Add(ProceduralResourceSchema.DisplaceKind, "Bent by the wind", [torn, air, s.Curve("Bends more above", up, (0, 0), (.1, 0), (.5, .5), (1, 1.1))], [.2f], "velocity");
        var whole = s.Add(18, "Never cut off", [bent, s.Curve("Gone at the sides", s.Add(4, "Across", [sprite], [1, 0, 0]), (0, 0), (.02, 0), (.16, 1), (.84, 1), (.98, 0), (1, 0))]);
        s.Block("3. It cools as it rises", "As in SimpleFlame: thinner above, and a Color Ramp makes colours of the heat.\nSimpleFlame と同じです。上ほど細くなり、グラデーションが熱を色に変えます。");
        var cooled = s.Add(19, "Cooled", [whole, s.Curve("Cooler above", up, (0, 0), (.3, .03), (.6, .2), (.85, .52), (1, 1))]);
        return (s.Material(s.Ramp("Colours", cooled, Fire, "linear"), "additive"), s);
    }

    /// <summary>The colour of the same fluid, as large as the fluid is. It is seen above the flame, and gone before the edge of the fluid.</summary>
    internal static ProceduralRecipe WindySmoke()
    {
        var s = new PictureSteps(44);
        var sprite = s.Add(0, "UV", []);
        var above = s.Curve("Only above the flame", s.Add(4, "Down", [sprite], [0, 1, 0]), (0, 0), (.02, 0), (.25, 1), (.55, 1), (.78, 0), (1, 0));
        var inside = s.Curve("Gone before the edge", s.Add(4, "Across", [sprite], [1, 0, 0]), (0, 0), (.08, 0), (.25, 1), (.72, 1), (.93, 0), (1, 0));
        return s.Material(s.Add(18, "Smoke that is seen", [s.Texture("Smoke of the fluid", sprite), s.Add(18, "Where it is seen", [above, inside])]), "alpha");
    }

    public static ProceduralRecipe Candle() => CandleSteps().Recipe;

    internal static (ProceduralRecipe Recipe, PictureSteps Steps) CandleSteps()
    {
        var s = new PictureSteps(42);
        s.Block("1. The shape of the flame", "A Curve of the way across minus a Curve of the height: thin at the wick, wide, then a point.\n横方向のカーブから高さのカーブを引いた形です。芯の所は細く、広がって、先がとがります。");
        var uv = FromBase(s);
        var up = s.Add(4, "Up", [uv], [0, 1, 0]);
        var own = s.Add(17, "Own place in the noise", [uv, s.ParticleValue(Place)]);
        var body = s.Add(19, "Body", [s.Curve("Side to side", s.Add(4, "Across", [uv], [1, 0, 0]), (0, -2), (.31, 0), (.4, .6), (.5, 1), (.6, .6), (.69, 0), (1, -2)),
            s.Curve("Thin upwards", up, (0, 2.4), (.1, 1.25), (.16, .62), (.24, .18), (.33, 0), (.48, .16), (.64, .5), (.76, .82), (.85, 1.08), (1, 2))]);
        var loose = s.Curve("Loose at the top", up, (0, 0), (.16, 0), (.45, .3), (1, 1));
        s.Block("2. Calm air", "Lean is so slow that the flame leans only now and then. Flicker makes the tip long and short. Each candle has its own place in both.\n「Lean」はとても遅いので、炎はときどき傾くだけです。「Flicker」は先を長く短くします。ろうそくごとに使う場所が違います。");
        // A wide wave passes in some seconds: now and then the flame leans. A quicker one runs up and makes the tip long and short.
        var lean = Rising(s, own, "Lean", "perlin", .06f, 1, 8, 23, 3, 2);
        var flicker = Rising(s, own, "Flicker", "perlin", .1f, 1, 10, 7.7f, 8);
        var flame = s.Displace("Flickers", s.Displace("Leans", body, lean, loose, .8f, 0), flicker, loose, .22f, 90);
        s.Block("3. Light", "Yellow light above, dim and orange around the wick, and a blue rim at the base.\n上は黄色い光、芯のまわりは暗いオレンジ、根元の縁は青です。");
        // Around the wick the flame is dim, and what light it has there is orange: less blue and green are left than red.
        var light = s.Ramp("Yellow light", flame, [(0, 0, 0, 0, 1), (.08f, .25f, .06f, .01f, 1), (.25f, 1.5f, .7f, .16f, 1), (.6f, 2.6f, 1.7f, .62f, 1), (1, 3, 2.3f, 1.1f, 1)], "smooth");
        var above = s.Ramp("Dim around the wick", up, [(0, 0, 0, 0, 1), (.17f, .02f, .006f, .001f, 1), (.27f, .085f, .04f, .011f, 1), (.36f, .32f, .22f, .12f, 1), (.48f, .85f, .8f, .72f, 1), (.58f, 1, 1, 1, 1), (1, .5f, .5f, .5f, 1)], "linear");
        var rim = s.Ramp("Blue rim", flame, [(0, 0, 0, 0, 1), (.14f, .015f, .05f, .2f, 1), (.4f, .008f, .018f, .065f, 1), (1, .006f, .006f, .012f, 1)], "smooth");
        var blue = s.Add(18, "Blue at the base", [rim, s.Curve("Only below", up, (0, 1), (.2, 1), (.36, .1), (.42, 0), (1, 0))]);
        return (s.Material(s.Opaque(s.Add(17, "Flame", [s.Add(18, "Light", [light, above]), blue])), "additive"), s);
    }
}
