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

    /// <summary>Frayed edges with fine detail, a dark core and a bright rim that fades out.</summary>
    public static ProceduralRecipe Soft() => Flame([(0, .16f, .01f, .42f, 0), (.16f, .30f, .03f, .70f, .22f), (.32f, .72f, .16f, .95f, .66f),
        (.43f, 1.3f, .72f, 1.3f, .92f), (.55f, .46f, .08f, .78f, .95f), (.70f, .09f, .015f, .19f, .95f), (1, .008f, 0, .025f, .94f)], "smooth", cloudLayers: 5, wispLayers: 6, fades: true);

    /// <summary>The same shapes in four flat colours.</summary>
    public static ProceduralRecipe Toon() => Flame([(0, 0, 0, 0, 0), (.16f, .42f, .08f, .75f, 1), (.27f, 1.3f, .85f, 1.25f, 1), (.38f, .30f, .05f, .55f, 1), (.60f, .04f, 0, .09f, 1)], "step", cloudLayers: 2, wispLayers: 2);

    /// <summary>A small flame: one coarse noise and no dark core or bright rim, whose detail would be lines and specks at this size.</summary>
    public static ProceduralRecipe SmallSoft() => Small([(0, .16f, .01f, .42f, 0), (.14f, .30f, .03f, .70f, .45f), (.4f, .62f, .14f, .95f, .85f), (.75f, .30f, .04f, .60f, .9f), (1, .16f, .02f, .36f, .9f)], "smooth", look: 3);

    public static ProceduralRecipe SmallToon() => Small([(0, 0, 0, 0, 0), (.15f, .42f, .08f, .75f, 1), (.58f, 1.3f, .85f, 1.25f, 1)], "step", look: 4);

    private static ProceduralRecipe Flame((float At, float Red, float Green, float Blue, float Alpha)[] ramp, string between, int cloudLayers, int wispLayers, bool fades = false)
    {
        var steps = new PictureSteps((byte)(fades ? 1 : 2));
        // V is 0 at the top of a picture. Turned over, 0 is the base of the flame and everything below is written from the base up.
        var fromBase = steps.Add(3, "UV from the base", [0], [1, -1, 0, 0]);
        var across = steps.Add(4, "Across", [fromBase], [1, 0, 0]);
        var up = steps.Add(4, "Up", [fromBase], [0, 1, 0]);
        // Two layers that rise at different speeds.
        var slow = steps.Add(ProceduralResourceSchema.ScrollUvKind, "Slow rise", [fromBase], [0, -1, 3]);
        var fast = steps.Add(ProceduralResourceSchema.ScrollUvKind, "Fast rise", [fromBase], [0, -1, 1.5f]);
        var clouds = steps.Noise("Big clouds", "fbm", slow, 3, 2, 7, cloudLayers);
        var wisps = steps.Noise("Fine wisps", "fbm", fast, 7, 2, 21, wispLayers, .56f);
        // The body: high in the middle, lower to the sides and upwards, so the flame gets thin at its top.
        var body = steps.Add(19, "Body", [steps.Curve("Side to side", across, (0, -.9), (.28, .35), (.5, 1.05), (.72, .35), (1, -.9)), steps.Curve("Thin upwards", up, (0, fades ? .5 : .1), (.10, .12), (.3, .12), (.65, .55), (1, 1.55))]);
        // 0 at the base and slow after it: a Displace near the bottom edge must not read below it, where the thin top of the next tile is.
        var loose = steps.Curve("Loose at the top", up, (0, 0), (.35, .45), (1, 1));
        var sway = steps.Displace("Sway", body, clouds, loose, .50f, 0);
        var tongues = steps.Displace("Tongues", sway, wisps, loose, 1.1f, -90);
        // Cells that the clouds pull upwards, as in the reference.
        var cells = steps.Displace("Pulled cells", steps.Noise("Cells", "worleyF1", slow, 5, 2, 5), clouds, 0, .6f, -90);
        var fray = steps.Add(17, "Fray", [steps.Curve("Fray by wisps", wisps, (0, -.75), (.5, 0), (1, .75)), steps.Curve("Fray by cells", cells, (0, .22), (.5, 0), (1, -.35))]);
        var frayed = steps.Add(17, "Frayed flame", [tongues, steps.Add(18, "More fray at the top", [fray, steps.Curve("Fray upwards", up, (0, .35), (.5, .7), (1, 1))])]);
        // The heart: the lower half is never colder than this, so the flame does not split there and no bright rim runs inside.
        // It moves with the clouds, and in the soft one it has a little of the fray, so its edge looks like the rest.
        var heart = steps.Add(19, "Heart", [steps.Curve("Heart to the sides", across, (0, -1.5), (.3, 0), (.39, .7), (.5, 1.05), (.61, .7), (.7, 0), (1, -1.5)), steps.Curve("Heart upwards", up, (0, fades ? .45 : 0), (.04, fades ? .1 : 0), (.12, 0), (.35, .1), (.55, .5), (1, 1.6))]);
        var moving = steps.Displace("Moving heart", steps.Displace("Swaying heart", heart, clouds, loose, .5f, 0), wisps, loose, .6f, -90);
        var limit = fades ? steps.Add(17, "Frayed heart", [moving, steps.Curve("A little fray", wisps, (0, -.25), (.5, 0), (1, .25))]) : moving;
        var heat = steps.Add(21, "Heat", [frayed, limit]);
        var colour = steps.Ramp("Colours", heat, ramp, between);
        // Nothing is left at the top edge, where a Displace can reach the base of the next tile. At its base the soft one fades out, and the
        // toon one ends in short tongues: the wisps push the line at which it is cut up and down.
        var edges = fades ? steps.Curve("Edges", up, (0, 0), (.06, .10), (.24, .9), (.4, 1), (.88, 1), (.98, 0), (1, 0))
            : steps.Displace("Short tongues", steps.Curve("Edges", up, (0, 0), (.024, 0), (.027, 1), (.5, 1), (.9, 1), (.95, 0), (1, 0)), wisps, 0, .075f, -90);
        return steps.Result(steps.Add(29, "Fade at the edges", [colour, edges]), 512);
    }

    private static ProceduralRecipe Small((float At, float Red, float Green, float Blue, float Alpha)[] ramp, string between, byte look)
    {
        var steps = new PictureSteps(look);
        var fromBase = steps.Add(3, "UV from the base", [0], [1, -1, 0, 0]);
        var across = steps.Add(4, "Across", [fromBase], [1, 0, 0]);
        var up = steps.Add(4, "Up", [fromBase], [0, 1, 0]);
        var wisps = steps.Noise("Wisps", "fbm", steps.Add(ProceduralResourceSchema.ScrollUvKind, "Rise", [fromBase], [0, -1, 1.5f]), 4, 2, 11, between == "step" ? 2 : 3);
        var body = steps.Add(19, "Body", [steps.Curve("Side to side", across, (0, -1.2), (.27, .1), (.5, 1), (.73, .1), (1, -1.2)), steps.Curve("Thin upwards", up, (0, 1.3), (.07, .55), (.18, .1), (.3, .2), (.6, .72), (1, 1.6))]);
        var loose = steps.Curve("Loose at the top", up, (0, 0), (.35, .45), (1, 1));
        var tongues = steps.Displace("Tongues", steps.Displace("Sway", body, wisps, loose, .5f, 0), wisps, loose, 1.1f, -90);
        var colour = steps.Ramp("Colours", tongues, ramp, between);
        var edges = between == "step" ? steps.Curve("Edges", up, (0, 1), (.5, 1), (.9, 1), (.97, 0), (1, 0)) : steps.Curve("Edges", up, (0, 0), (.06, .3), (.2, 1), (.88, 1), (.98, 0), (1, 0));
        return steps.Result(steps.Add(29, "Fade at the edges", [colour, edges]), 256);
    }
}
