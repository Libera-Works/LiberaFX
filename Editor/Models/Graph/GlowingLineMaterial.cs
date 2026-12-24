using LiberaFx.Converter.Gpu;

namespace LiberaFx.Models.Graph;

/// <summary>
/// #368: the course of a glowing line across its width, and the Procedural Material made from it (Add Node ▸ Procedural ▸ Glowing Line).
/// These are the only numbers of it: the preset and the samples both take them from here.
/// A line has a nearly white core above 1, then a light colour, then its full colour, and ends softly at 0 on its edge. The numbers were
/// chosen so that what the screen shows (sRGB) falls evenly: a cliff beside the core looks like a white line with one colour next to it.
/// </summary>
public static class GlowingLineMaterial
{
    /// <summary>Which ends of a line fade. An end under the glow of a star or a ball keeps full light up to it, or a gap would show; the glow rounds it off.</summary>
    public enum SoftEnds
    {
        /// <summary>No end: both lie under a glow, or U repeats (Tile), or the ribbon's Render Graph fades it.</summary>
        None,
        /// <summary>Only where U is 1: the oldest point of a trail.</summary>
        Tail,
        Both,
        /// <summary>Where U is 1 the line lies under a round end of its own width: the finished light dims there and does not get narrower, so the core has no gap.</summary>
        UnderGlow
    }

    /// <summary>Brightness over the distance from the middle (0) to the edge (1). Round in the middle, so that a weak line has no crease there.</summary>
    public static readonly (double Away, double Bright)[] Course =
        [(.001, 1), (.02, .994), (.045, .972), (.08, .924), (.12, .858), (.18, .753), (.29, .57), (.42, .382), (.56, .221), (.7, .103), (.85, .026), (1, 0)];

    /// <summary>What a brightness looks like: a strength, and how much white is mixed into the line's colour.</summary>
    public static readonly (float Bright, float Strength, float White)[] Look =
        [(0, 0, 0), (.011f, .0008f, 0), (.046f, .0047f, 0), (.103f, .0204f, 0), (.183f, .0698f, 0), (.285f, .1811f, 0), (.382f, .3273f, .002f), (.479f, .4921f, .014f), (.57f, .6477f, .052f),
            (.668f, .7978f, .143f), (.753f, .9025f, .275f), (.84f, .974f, .456f), (.908f, .9989f, .631f), (.953f, 1.0029f, .768f), (.977f, 1.1834f, .82f), (.994f, 3.188f, .82f), (1, 6, .82f)];

    /// <summary>
    /// A trail of light that cools down, over its heat: 1 at the head, 0 at the end of the tail. White and yellow far above 1, then gold and orange, at
    /// last dark red. Multiplied into the whole line, core and glow, so the light loses strength and hue together and never turns pale.
    /// </summary>
    public static readonly (float Heat, float Red, float Green, float Blue)[] Cooling =
        [(0, 0, 0, 0), (.08f, .1f, .012f, .002f), (.2f, .55f, .09f, .012f), (.4f, 1.6f, .6f, .09f), (.7f, 2.5f, 1.75f, .5f), (1, 3, 2.8f, 2)];

    /// <summary>How the line gets narrower while it cools. It falls from the start, so that the white middle melts away and does not end suddenly.</summary>
    public static readonly (double Heat, double Bright)[] CoolingWidth = [(0, .4), (.15, .66), (.35, .84), (.6, .93), (.85, .972), (1, 1)];

    /// <summary>
    /// The material. The brightness is made weaker first (soft ends, the alpha of the particle or ribbon) and coloured afterwards, so a line that
    /// fades gets narrower and keeps its course. Emission makes all of it stronger.
    /// </summary>
    /// <param name="colour">The line's colour in linear light, its largest channel at 1.</param>
    /// <param name="sprite">A stretched sprite lies along V; a ribbon lies along U.</param>
    /// <param name="soft">Which ends of the length fade.</param>
    /// <param name="cooling">For a trail: the alpha is its heat (see Cooling), and red, green and blue of the particle or ribbon dim it.</param>
    /// <param name="round">The end of a line for a sprite: the same course around the middle. A sprite as large as the ribbon is wide, over a ribbon
    /// that fades in below it, makes the line end round without a seam.</param>
    /// <param name="course">Another course than Course, for example a small light in the middle and a rim.</param>
    /// <param name="flow">Above 0: weak spots run along the line (U), this many on its length; they need half a second for the whole line. Along a ribbon only.</param>
    /// <param name="other">A second colour: each particle gets its own mixture of both (Particle Seed).</param>
    /// <param name="near">Weaker close to the camera: Bright is the part that is left up to Start metres, and Length metres further it has its full light.</param>
    public static ProceduralRecipe Create(float[] colour, bool sprite = false, SoftEnds soft = SoftEnds.Both, float[]? other = null, bool cooling = false, bool round = false,
        (double Away, double Bright)[]? course = null, float flow = 0, (float Start, float Length, double Bright)? near = null)
    {
        var steps = new List<ProceduralPixelOperation>();
        uint Add(uint kind, string name, uint a = 0, uint b = 0, float[]? values = null, (double In, double Out)[]? curve = null)
        {
            var step = ProceduralResourceSchema.CreatePixel(kind, a) with { Id = new Guid(steps.Count + 1, 0x368, (short)(sprite ? 1 : 0), 0, 0, 0, 0, 0, 0, 0, 1), Name = name, InputB = b };
            if (values is not null) { Array.Clear(step.Values); values.CopyTo(step.Values, 0); }
            if (curve is not null) step = step with { Curve = new() { Keys = [.. curve.Select(key => new GpuCurveKey(key.In, key.Out, Interpolation: 1))] } };
            steps.Add(step);
            return (uint)steps.Count;
        }
        uint Curve(string name, uint input, IEnumerable<(double, double)> keys) => Add(ProceduralResourceSchema.CurveKind, name, input, curve: [.. keys]);

        course ??= Course;
        var light = round
            ? Curve("Soft course", Add(5, "Distance from the middle", values: [.5f, .5f, 2]), [(0, course[0].Bright), .. course])
            : Curve("Soft course", Add(4, "Across the line", values: sprite ? [1, 0] : [0, 1]), [.. course.Reverse().Select(key => (.5 - key.Away * .5, key.Bright)), .. course.Select(key => (.5 + key.Away * .5, key.Bright))]);
        if (!round && soft is (SoftEnds.Tail or SoftEnds.Both))
            light = Add(18, "With soft ends", light, Curve("Soft ends", Add(4, "Along the line", values: sprite ? [0, 1] : [1, 0]), [.. soft == SoftEnds.Tail ? [(0d, 1d)] : new[] { (0d, 0d), (.01, .55), (.03, 1d) }, (.97, 1), (.99, .55), (1, 0)]));
        if (flow > 0)
        {
            var spots = Add(ProceduralResourceSchema.NoiseKind, "Spots", Add(ProceduralResourceSchema.ScrollUvKind, "Run along the line", 0, values: [1, 0, .5f]), values: [flow, 1, 0, 0, 2, .5f]);
            light = Add(18, "Energy that runs", light, Curve("Weak spots", spots, [(.2, .72), (.75, 1)]));
        }
        var particle = Add(37, "Particle Color");
        var alpha = Add(28, "Alpha", particle, values: [3]);
        light = cooling ? Add(18, "Narrower as it cools", light, Curve("Width over the heat", alpha, CoolingWidth)) : Add(18, "Weaker with the alpha", light, alpha);
        if (near is { } close)
            light = Add(18, "Weaker close to the camera", light, Curve("How weak", Add(ProceduralResourceSchema.CameraFadeKind, "Camera Fade", values: [close.Start, close.Length]), [(0, close.Bright), (1, 1)]));
        // The line's colour × one curve + white × the other: the same as each key of Look mixed with white.
        var line = Add(1, "Line color", values: [colour[0], colour[1], colour[2], 1]);
        if (other is not null)
            line = Add(17, "Own mixture", line, Add(18, "Share of the second color", Add(1, "Second color less the first", values: [other[0] - colour[0], other[1] - colour[1], other[2] - colour[2], 0]), Add(36, "Particle Seed")));
        var glow = Add(18, "Colored glow", line, Curve("Glow", light, Look.Select(key => ((double)key.Bright, (double)key.Strength * (1 - key.White)))));
        var all = Add(17, "Glow and white core", glow, Curve("White core", light, Look.Select(key => ((double)key.Bright, (double)key.Strength * key.White))));
        if (soft == SoftEnds.UnderGlow)
            all = Add(18, "Dimmed under the glow", all, Curve("Under the glow", Add(4, "Along the line", values: sprite ? [0, 1] : [1, 0]), [(0, 1), (.965, 1), (.982, .5), (1, 0)]));
        if (cooling)
        {
            var ramp = Add(ProceduralResourceSchema.ColorRampKind, "Cooling down", alpha);
            var step = steps[^1] with { Mode = Array.IndexOf(ProceduralResourceSchema.PixelMode(ProceduralResourceSchema.ColorRampKind)!.Value.Names, "linear") };
            steps[^1] = PictureColorRamp.Write(step, Cooling.Select(key => new PictureColorKey(key.Heat, key.Red, key.Green, key.Blue, 1)), step.Mode);
            all = Add(18, "Dimmed by the ribbon", Add(18, "Light that cools", all, ramp), particle);
        }
        return ProceduralResourceSchema.Default("ProceduralMaterial") with
        {
            Operations = [.. steps], OutputRegister = all, Blend = "additive", DoubleSided = true,
            OutputChannels = [new() { Register = all, Channel = 0 }, new() { Register = all, Channel = 1 }, new() { Register = all, Channel = 2 }, new() { Constant = 1 }]
        };
    }
}
