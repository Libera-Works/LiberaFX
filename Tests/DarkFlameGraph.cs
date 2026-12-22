using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Graph;

namespace LiberaFx.Tests;

/// <summary>
/// The dark flame (docs/design/procedural-textures-2.md section 7) out of nodes that a user has, in two looks: the base of the
/// sample. Everything scrolls by whole turns, so it repeats after <see cref="Seconds"/>.
/// </summary>
public static class DarkFlameGraph
{
    public const double Seconds = 3;

    /// <summary>Frayed edges with fine detail, a dark core and a bright rim that fades out.</summary>
    public static ProceduralRecipe Soft() => Flame([(0, .16f, .01f, .42f, 0), (.16f, .30f, .03f, .70f, .22f), (.32f, .72f, .16f, .95f, .66f),
        (.44f, 1.3f, .72f, 1.3f, .92f), (.58f, .46f, .08f, .78f, .95f), (.72f, .09f, .015f, .19f, .95f), (1, .008f, 0, .025f, .94f)], "smooth", cloudLayers: 5, wispLayers: 6, fades: true);

    /// <summary>The same shapes in four flat colours.</summary>
    public static ProceduralRecipe Toon() => Flame([(0, 0, 0, 0, 0), (.16f, .42f, .08f, .75f, 1), (.27f, 1.3f, .85f, 1.25f, 1), (.38f, .30f, .05f, .55f, 1), (.60f, .04f, 0, .09f, 1)], "step", cloudLayers: 2, wispLayers: 2);

    private static ProceduralRecipe Flame((float At, float Red, float Green, float Blue, float Alpha)[] ramp, string between, int cloudLayers, int wispLayers, bool fades = false)
    {
        var operations = new List<ProceduralPixelOperation>();
        uint Add(uint kind, string name, uint[] inputs, float[]? values = null, string? mode = null, uint seed = 1, GpuCurveData? curve = null)
        {
            var op = ProceduralResourceSchema.CreatePixel(kind, 0) with { Name = name, Seed = seed, Id = new Guid(operations.Count + 1, 0x357, 0, 0, 0, 0, 0, 0, 0, 0, (byte)(fades ? 1 : 2)) };
            values?.CopyTo(op.Values, 0);
            if (mode is not null) op = op with { Mode = Array.IndexOf(ProceduralResourceSchema.PixelMode(kind)!.Value.Names, mode) };
            if (curve is not null) op = op with { Curve = curve };
            if (NoiseCard.Has(kind)) op = op with { Stretch = op.Values[0] != op.Values[1] };
            for (var input = 0; input < inputs.Length; ++input) op = ProceduralResourceSchema.WithPixelInput(op, input, inputs[input]);
            operations.Add(op);
            return (uint)operations.Count;
        }
        uint Curve(string name, uint input, params (double In, double Out)[] keys) =>
            Add(ProceduralResourceSchema.CurveKind, name, [input], curve: Smooth(keys));
        uint Noise(string name, string kind, uint uv, float across, float up, uint seed, float octaves = 1, float gain = .5f) =>
            Add(ProceduralResourceSchema.NoiseKind, name, [uv], [across, up, 0, 0, octaves, gain], kind, seed);
        uint Displace(string name, uint picture, uint map, uint mask, float strength, float degrees) =>
            Add(ProceduralResourceSchema.DisplaceKind, name, [picture, map, mask], [strength, degrees]);

        var across = Add(4, "Across", [0], [1, 0, 0]);
        var up = Add(4, "Up", [0], [0, 1, 0]);
        // Two layers that rise at different speeds.
        var slow = Add(ProceduralResourceSchema.ScrollUvKind, "Slow rise", [0], [0, -1, 3]);
        var fast = Add(ProceduralResourceSchema.ScrollUvKind, "Fast rise", [0], [0, -1, 1.5f]);
        var clouds = Noise("Big clouds", "fbm", slow, 3, 2, 7, cloudLayers);
        var wisps = Noise("Fine wisps", "fbm", fast, 7, 2, 21, wispLayers, .56f);
        // The body: high in the middle, lower to the sides and upwards, so the flame gets thin at its top.
        var body = Add(19, "Body", [Curve("Side to side", across, (0, -.9), (.28, .35), (.5, 1.05), (.72, .35), (1, -.9)), Curve("Thin upwards", up, (0, fades ? .5 : 1.1), (.10, fades ? .12 : .2), (.3, .12), (.65, .55), (1, 1.55))]);
        var loose = Curve("Loose at the top", up, (0, .1), (.35, .5), (1, 1));
        var sway = Displace("Sway", body, clouds, loose, .50f, 0);
        var tongues = Displace("Tongues", sway, wisps, loose, 1.1f, 90);
        // Cells that the clouds pull upwards, as in the reference.
        var cells = Displace("Pulled cells", Noise("Cells", "worleyF1", slow, 5, 2, 5), clouds, 0, .6f, 90);
        var fray = Add(17, "Fray", [Curve("Fray by wisps", wisps, (0, -.75), (.5, 0), (1, .75)), Curve("Fray by cells", cells, (0, .22), (.5, 0), (1, -.35))]);
        var heat = Add(17, "Heat", [tongues, Add(18, "More fray at the top", [fray, Curve("Fray upwards", up, (0, .35), (.5, .7), (1, 1))])]);
        var colour = Add(ProceduralResourceSchema.ColorRampKind, "Colours", [heat], mode: between);
        operations[(int)colour - 1] = PictureColorRamp.Write(operations[(int)colour - 1], ramp.Select(key => new PictureColorKey(key.At, key.Red, key.Green, key.Blue, key.Alpha)), operations[(int)colour - 1].Mode);
        // The base of the soft one has no edge: it fades out.
        var result = !fades ? colour : Add(29, "Fade at the base", [colour, Curve("Base", up, (0, 0), (.06, .10), (.24, .9), (.4, 1), (1, 1))]);
        return ProceduralResourceSchema.Default("ProceduralTexture") with { Operations = [.. operations], OutputRegister = result, Resolution = 512 };
    }

    // A curve through these points without corners: each slope is that of the line between the neighbours.
    private static GpuCurveData Smooth((double In, double Out)[] keys)
    {
        double Slope(int at)
        {
            var (from, to) = (keys[Math.Max(0, at - 1)], keys[Math.Min(keys.Length - 1, at + 1)]);
            return (to.Out - from.Out) / (to.In - from.In);
        }
        return new() { Keys = [.. keys.Select((key, at) => new GpuCurveKey(key.In, key.Out, Slope(at), Slope(at)))] };
    }
}
