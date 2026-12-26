using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Graph;

namespace LiberaFx.Services.Samples;

/// <summary>
/// The picture of the samples DarkFlame and ToonFlame: one flame out of nodes that a user has, in two looks
/// (docs/site/flame-picture.md), and a simpler one for the small flames beside it. Everything scrolls by whole turns, so both repeat
/// after <see cref="Seconds"/>.
/// </summary>
public static class FlamePicture
{
    public const double Seconds = 3;

    /// <summary>
    /// A flame of darkness, not a natural fire: a dark body, a bright violet torn edge, and outside it the edge's own light, which only
    /// falls. The keys up to the edge are one curve of brightness; the light around the flame is its lower part.
    /// </summary>
    public static ProceduralRecipe Soft() => SoftFlame().Recipe;

    private static (ProceduralRecipe Recipe, PictureSteps Steps) SoftFlame() => Flame([(0, .24f, .02f, .60f, 0), (.08f, .28f, .03f, .70f, .07f), (.16f, .36f, .05f, .85f, .20f), (.24f, .50f, .09f, 1f, .42f), (.32f, .78f, .2f, 1.2f, .72f),
        (.42f, 1.2f, .52f, 1.5f, .94f), (.54f, .44f, .07f, .80f, .96f), (.70f, .08f, .012f, .18f, .96f), (1, .008f, 0, .025f, .95f)], "smooth", cloudLayers: 5, wispLayers: 5, fades: true);

    /// <summary>The same shapes in flat colours: a dark body and one thin bright line. The light outside the line is soft here too.</summary>
    public static ProceduralRecipe Toon() => ToonFlame().Recipe;

    private static (ProceduralRecipe Recipe, PictureSteps Steps) ToonFlame() => Flame(ToonColours(.27f, .325f, .57f), "linear", cloudLayers: 2, wispLayers: 2);

    /// <summary>One of the two with its steps, for a graph that is divided into blocks.</summary>
    internal static (ProceduralRecipe Recipe, PictureSteps Steps) InBlocks(bool toon) => toon ? ToonFlame() : SoftFlame();

    /// <summary>A small flame: one coarse noise and the colours of the large one, dark inside with a thin bright edge.</summary>
    public static ProceduralRecipe SmallSoft() => Small([(0, .24f, .02f, .60f, 0), (.12f, .32f, .04f, .75f, .14f), (.26f, .58f, .11f, 1.05f, .5f), (.42f, .95f, .32f, 1.4f, .85f), (.55f, .42f, .06f, .78f, .92f), (.72f, .10f, .015f, .22f, .94f), (1, .02f, 0, .05f, .94f)], "smooth", look: 3);

    public static ProceduralRecipe SmallToon() => Small(ToonColours(.24f, .4f, .54f), "linear", look: 4);

    // Two keys close to each other are a hard edge of a flat colour. Outside the line there are none.
    private static (float At, float Red, float Green, float Blue, float Alpha)[] ToonColours(float line, float inside, float dark) =>
        [(0, .24f, .02f, .60f, 0), (.09f, .30f, .04f, .70f, .10f), (.18f, .38f, .06f, .80f, .24f), (line - .015f, .46f, .09f, .85f, .7f), (line, 1.3f, .85f, 1.25f, 1), (inside, 1.3f, .85f, 1.25f, 1), (inside + .015f, .30f, .05f, .55f, 1),
            (dark, .30f, .05f, .55f, 1), (dark + .015f, .04f, 0, .09f, 1), (1, .04f, 0, .09f, 1)];

    private static (ProceduralRecipe, PictureSteps) Flame((float At, float Red, float Green, float Blue, float Alpha)[] ramp, string between, int cloudLayers, int wispLayers, bool fades = false)
    {
        var steps = new PictureSteps((byte)(fades ? 1 : 2));
        steps.Block("Two rising noises", "Big clouds rise slowly, Fine wisps fast. Both start again after 3 seconds.\n大きな雲はゆっくり、細かい模様は速く上がります。どちらも 3 秒でくり返します。");
        // V is 0 at the top of a picture. Turned over, 0 is the base of the flame and everything below is written from the base up.
        var fromBase = steps.Add(3, "UV from the base", [0], [1, -1, 0, 0]);
        var across = steps.Add(4, "Across", [fromBase], [1, 0, 0]);
        var up = steps.Add(4, "Up", [fromBase], [0, 1, 0]);
        // The same two for the later steps, from the UV itself: if they kept the turned one to the end, the flame would need more than the 8 registers that are quick.
        // For the same reason the light around the flame reads its height from the top down.
        var height = steps.Add(4, "Height", [0], [0, -1, 1]);
        var side = steps.Add(4, "Side", [0], [1, 0, 0]);
        // Two layers that rise at different speeds.
        var slow = steps.Add(ProceduralResourceSchema.ScrollUvKind, "Slow rise", [fromBase], [0, -1, 3]);
        var fast = steps.Add(ProceduralResourceSchema.ScrollUvKind, "Fast rise", [fromBase], [0, -1, 1.5f]);
        var clouds = steps.Noise("Big clouds", "fbm", slow, 3, 2, 7, cloudLayers);
        var wisps = steps.Noise("Fine wisps", "fbm", fast, 7, 2, 21, wispLayers, .56f);
        steps.Block("Body, and how the noises pull it", "Bright is hot. The noises pull the body aside and upwards, more at the top.\n明るいほど熱い場所です。ノイズが体を横と上へ引っぱります。上ほど強くなります。");
        // The body: high in the middle, lower to the sides and upwards, so the flame gets thin at its top.
        var body = steps.Add(19, "Body", [steps.Curve("Side to side", across, (0, -.9), (.28, .35), (.5, 1.05), (.72, .35), (1, -.9)), steps.Curve("Thin upwards", up, (0, fades ? .5 : .1), (.10, .12), (.3, .12), (.65, .55), (1, 1.55))]);
        // 0 at the base and slow after it: a Displace near the bottom edge must not read below it, where the thin top of the next tile is.
        var loose = steps.Curve("Loose at the top", up, (0, 0), (.35, .45), (1, 1));
        var sway = steps.Displace("Sway", body, clouds, loose, .50f, 0);
        var tongues = steps.Displace("Tongues", sway, wisps, loose, 1.1f, -90);
        steps.Block("Torn edge", "Wisps and cells tear the edge, more at the top.\n細かい模様とセルが縁をちぎります。上ほど強くなります。");
        // Cells that the clouds pull upwards, as in the reference.
        var cells = steps.Displace("Pulled cells", steps.Noise("Cells", "worleyF1", slow, 5, 2, 5), clouds, 0, .6f, -90);
        var fray = steps.Add(17, "Fray", [steps.Curve("Fray by wisps", wisps, (0, -.75), (.5, 0), (1, .75)), steps.Curve("Fray by cells", cells, (0, .22), (.5, 0), (1, -.35))]);
        var frayed = steps.Add(17, "Frayed flame", [tongues, steps.Add(18, "More fray at the top", [fray, steps.Curve("Fray upwards", height, (0, .35), (.5, .7), (1, 1))])]);
        steps.Block("Light around the flame", "It is never as bright as the edge.\n縁より明るくなることはありません。");
        // Outside the edge: the same body, wider and moved by the clouds only, never as bright as the edge and empty at the sides of the picture. It comes in here, so that nothing keeps it.
        var around = steps.Add(18, "Light around it", [steps.Curve("Light to the sides", side, (0, 0), (.06, 0), (.3, .19), (.7, .19), (.94, 0), (1, 0)), steps.Add(18, "Light in height", [steps.Add(26, "Light falls off", [sway], [-1f, .25f]), steps.Curve("Light from the top down", steps.Add(28, "Down", [0], [1]), (0, 0), (.07, 0), (.45, .9), (.7, 1), (.94, .1), (1, 0))])]);
        var lit = steps.Add(21, "With its light", [frayed, around]);
        steps.Block("Dark heart", "Keeps the lower half in one piece.\n下半分が割れないようにします。");
        // The heart: the lower half is never colder than this, so the flame does not split there and no bright rim runs inside.
        // It moves with the clouds, and in the soft one it has a little of the fray, so its edge looks like the rest.
        var heart = steps.Add(19, "Heart", [steps.Curve("Heart to the sides", across, (0, -1.5), (.3, 0), (.39, .7), (.5, 1.05), (.61, .7), (.7, 0), (1, -1.5)), steps.Curve("Heart upwards", up, (0, fades ? .45 : 0), (.04, fades ? .1 : 0), (.12, 0), (.35, .1), (.55, .5), (1, 1.6))]);
        var moving = steps.Displace("Moving heart", steps.Displace("Swaying heart", heart, clouds, loose, .5f, 0), wisps, loose, .6f, -90);
        var limit = fades ? steps.Add(17, "Frayed heart", [moving, steps.Curve("A little fray", wisps, (0, -.25), (.5, 0), (1, .25))]) : moving;
        steps.Block("Colours", "Change Colours first: the shape stays.\nまず Colours を変えてください。形はそのまま残ります。");
        var heat = steps.Add(21, "Heat", [lit, limit]);
        var colour = steps.Ramp("Colours", heat, ramp, between);
        // Nothing is left at the top edge, where a Displace can reach the base of the next tile. At its base the soft one fades out, and the
        // toon one ends in short tongues: the wisps push the line at which it is cut up and down.
        var edges = fades ? steps.Curve("Edges", height, (0, 0), (.06, .10), (.24, .9), (.4, 1), (.88, 1), (.98, 0), (1, 0))
            : steps.Displace("Short tongues", steps.Curve("Edges", height, (0, 0), (.024, 0), (.027, 1), (.5, 1), (.9, 1), (.95, 0), (1, 0)), wisps, 0, .075f, -90);
        return (steps.Result(steps.Opaque(steps.Add(29, "Fade at the edges", [colour, edges])), 512), steps);
    }

    /// <summary>One flame in the colours of a fire, for the sample ReferenceFire: a tongue that is thin at its top and torn by one noise.</summary>
    internal static ProceduralRecipe Fire((float At, float Red, float Green, float Blue, float Alpha)[] colours)
    {
        var steps = new PictureSteps(6);
        var fromBase = steps.Add(3, "UV from the base", [0], [1, -1, 0, 0]);
        var across = steps.Add(4, "Across", [fromBase], [1, 0, 0]);
        var up = steps.Add(4, "Up", [fromBase], [0, 1, 0]);
        // A noise twice as high as the picture rises as fast and repeats half as often.
        var place = steps.Add(3, "Half of the noise", [fromBase], [1, .5f]);
        var wisps = steps.Noise("Wisps", "fbm", steps.Add(ProceduralResourceSchema.ScrollUvKind, "Rise", [place], [0, -1, 3]), 4, 4, 4, 3);
        var body = steps.Add(19, "Body", [steps.Curve("Side to side", across, (0, -1.2), (.27, .1), (.5, 1), (.73, .1), (1, -1.2)), steps.Curve("Thin upwards", up, (0, 1.3), (.07, .55), (.18, .1), (.3, .2), (.6, .72), (1, 1.6))]);
        var loose = steps.Curve("Loose at the top", up, (0, 0), (.35, .45), (1, 1));
        var tongues = steps.Displace("Tongues", steps.Displace("Sway", body, wisps, loose, .5f, 0), wisps, loose, 1.1f, -90);
        var colour = steps.Ramp("Colours", tongues, colours, "smooth");
        var edges = steps.Curve("Edges", up, (0, 0), (.06, .3), (.2, 1), (.88, 1), (.98, 0), (1, 0));
        return steps.Result(steps.Opaque(steps.Add(29, "Fade at the edges", [colour, edges])), 256);
    }

    // Four different flames in one picture, two beside each other in two rows: small flames that all have the same shape look like stickers.
    private static ProceduralRecipe Small((float At, float Red, float Green, float Blue, float Alpha)[] ramp, string between, byte look)
    {
        var (steps, soft) = (new PictureSteps(look), between == "smooth");
        var fromBase = steps.Add(3, "UV from the base", [0], [1, -1, 0, 0]);
        var cell = steps.Add(3, "Two by two", [fromBase], [2, 2, .5f, .5f]);
        var across = steps.Again("Across one flame", steps.Add(4, "Across", [cell], [1, 0, 0]));
        var up = steps.Again("Up one flame", steps.Add(4, "Up", [cell], [0, 1, 0]));
        var wisps = steps.Noise("Wisps", "fbm", steps.Add(ProceduralResourceSchema.ScrollUvKind, "Rise", [fromBase], [0, -1, 3]), soft ? 8 : 7, 4, 11, soft ? 3 : 1);
        var body = steps.Add(19, "Body", [steps.Curve("Side to side", across, (0, -1), (.25, .1), (.5, 1), (.75, .1), (1, -1)), steps.Curve("Thin upwards", up, (0, 2), (.09, .5), (.2, .1), (.35, .25), (.65, soft ? .75 : 1.15), (1, soft ? 1.7 : 2.4))]);
        var loose = steps.Curve("Loose at the top", up, (0, 0), (.35, .45), (1, 1));
        var tongues = steps.Displace("Tongues", steps.Displace("Sway", body, wisps, loose, .25f, 0), wisps, loose, .42f, -90);
        var heat = soft ? steps.Add(17, "Frayed", [tongues, steps.Curve("Fray", wisps, (0, -.35), (.5, 0), (1, .35))]) : tongues;
        var colour = steps.Ramp("Colours", heat, ramp, between);
        var edges = soft ? steps.Curve("Edges", up, (0, 0), (.12, .03), (.45, 1), (.62, 1), (.86, 0), (1, 0)) : steps.Curve("Edges", up, (0, 0), (.02, 1), (.5, 1), (.88, 1), (.97, 0), (1, 0));
        return steps.Result(steps.Opaque(steps.Add(29, "Fade at the edges", [colour, edges])), 512);
    }

    /// <summary>The material of the small flames: each particle shows one of the four, by its seed. The soft one fades where it meets the ground.</summary>
    public static ProceduralRecipe SmallMaterial(bool soft)
    {
        var steps = new PictureSteps(5);
        var picture = steps.Texture("One of four flames", steps.Add(39, "Own flame", [0, steps.Lines("Which one", steps.Add(36, "Seed", []), true, (0, 0), (.25, 1), (.5, 2), (.75, 3))], [2, 2, 1, 0]));
        return steps.Material(soft ? steps.Add(29, "Soft at the ground", [picture, steps.Add(ProceduralResourceSchema.DepthFadeKind, "Near the ground", [], [.6f])]) : picture, "alpha");
    }
}
