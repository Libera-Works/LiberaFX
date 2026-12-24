using LiberaFx.Models.Graph;

namespace LiberaFx.Services.Samples;

// #410: a ball of energy that is only its glowing rim: one Direct Draw of a sphere and the Fresnel step. The bright line does not lie on the edge
// of the sphere but inside it, so the light has room to fade on both sides and the sphere itself is never seen.
public static partial class ParticleSamples
{
    public const string EnergyBallName = "ProceduralEnergyBall";

    private static GraphSnapshot EnergyBall()
    {
        var root = new Builder();
        var model = root.AddProcedural("ProceduralModel", "Ball", new ProceduralRecipe { Shape = Array.IndexOf(ProceduralResourceSchema.ShapeNames, "Sphere"), Size = [2.4f, 2.4f, 2.4f], SegmentsU = 64, SegmentsV = 32 });
        var clouds = new PictureSteps(look: 14);
        var texture = root.AddProcedural("ProceduralTexture", "Clouds", clouds.Result(clouds.Noise("Clouds", "fbm", clouds.Add(0, "UV", []), 6, 3, seed: 5, octaves: 3, gain: .4f), 256));
        var material = root.AddProcedural("ProceduralMaterial", "Rim material", EnergyBallMaterial());
        root.Wire(texture, material, "texture0", "value");
        Show(root, "Energy ball", model, material, root.Add("Transform", "Above the ground", ("position", "vector3", new[] { 0, 1.3, 0 })));
        root.Comment("Procedural energy ball (loops)\nA ball that is only its glowing rim, for a shield, a bubble, a ghost or a charged shot. It is one sphere with one material. Fresnel is 0 where the sphere faces the camera and 1 at its edge. " +
            "The curve Rim makes a bright line out of it, a little inside the edge, so the light fades softly on both sides. The noise bends the line and tears it.\n" +
            "Make it your own: move the keys of Rim for a thicker or thinner line, and change the colours in Color. Keep the last key of Rim at 0, or the edge of the sphere shows.\n" +
            "縁だけが光る球です（ループ）。シールド、泡、幽霊、溜めた弾などに使えます。球 1 つとマテリアル 1 つだけです。フレネルは、球がカメラを向く所で 0、縁で 1 になります。" +
            "カーブの Rim が、そこから縁の少し内側に明るい線を作ります。だから光は両側へやわらかく消えます。ノイズが線を揺らし、ところどころ途切れさせます。\n" +
            "変えるときは、Rim のキーで線の太さを、Color で色を変えます。Rim の最後のキーは 0 のままにしてください。0 でないと、球の縁が見えます。");
        return root.Graph with { AutoDestroyWhenIdle = false };
    }

    internal static ProceduralRecipe EnergyBallMaterial()
    {
        var steps = new PictureSteps(look: 15);
        var angle = steps.Add(ProceduralResourceSchema.FresnelKind, "Fresnel", [], [1]);
        // Two reads of the same clouds that pass each other: they boil instead of sliding by.
        var uv = steps.Add(0, "UV", []);
        uint Clouds(string name, float across, float up, float seconds) => steps.Texture(name, steps.Add(ProceduralResourceSchema.ScrollUvKind, "Scroll " + name, [uv], [across, up, seconds]));
        var both = steps.Add(18, "Clouds together", [Clouds("Clouds to the left", 1, 1, 9), Clouds("Clouds to the right", -1, 1, 7)]);
        var noise = steps.Add(28, "Clouds", [both], [0]);
        // The clouds are about 0.25 together. They move the line, but not the edge of the sphere: Rim ends at 0 there in any case.
        var bend = steps.Add(4, "Bend", [noise], [.34f, 0, -.09f]);
        var bent = steps.Add(17, "Fresnel, bent", [angle, bend]);
        var rim = steps.Curve("Rim", bent, (0, .02), (.2, .06), (.36, .26), (.46, .85), (.5, 1), (.55, .8), (.68, .3), (.84, .08), (1, 0));
        var edge = steps.Curve("Nothing at the edge", angle, (0, 1), (.7, 1), (.96, 0), (1, 0));
        var torn = steps.Curve("Torn", noise, (0, .3), (.15, .55), (.3, .85), (.5, 1), (1, 1.05));
        var light = steps.Add(18, "Light", [steps.Add(18, "Rim, torn", [rim, torn]), edge]);
        var colour = steps.Ramp("Color", light, [(0, 0, 0, 0, 1), (.12f, .005f, .03f, .16f, 1), (.38f, .03f, .2f, .75f, 1), (.68f, .16f, .7f, 1.4f, 1), (.9f, .7f, 1.4f, 2, 1), (1, 1.6f, 2.1f, 2.5f, 1)], "linear");
        return steps.Material(colour, "additive") with { DoubleSided = false };
    }
}
