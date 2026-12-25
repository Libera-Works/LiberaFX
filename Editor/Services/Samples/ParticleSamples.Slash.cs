using LiberaFx.Models.Graph;

namespace LiberaFx.Services.Samples;

// #368: the light of a sword. One Direct Draw of a flat Arc; its material draws the picture and a curve over Instance Age moves it.
public static partial class ParticleSamples
{
    public const string SlashName = "ProceduralSlash";

    private static GraphSnapshot Slash()
    {
        var root = new Builder();
        var age = OneShot(root, .45);
        var model = root.AddProcedural("ProceduralModel", "Arc", new ProceduralRecipe { Shape = 5, SegmentsU = 64, SegmentsV = 1, Size = [3.4f, 1, 3.4f], InnerRadius = .42f, SweepDegrees = 220 });
        var material = root.AddProcedural("ProceduralMaterial", "Slash material", SlashMaterial(out var place, out var strength));
        root.Wire(AgeCurve(root, age, "Where the light starts", (0, -.65), (.05, -.18), (.1, .08), (.16, .14), (.45, .175)), material, MaterialPin(material, place, 0));
        root.Wire(AgeCurve(root, age, "Strength", (0, 1), (.14, 1), (.24, .55), (.4, 0)), material, MaterialPin(material, strength, 0));
        var matrix = root.Add("Transform", "In front, tilted", ("position", "vector3", new[] { 0, 1.1, 0 }), ("rotation", "vector3", new[] { -28d, -10, 20 }));
        Show(root, "Slash", model, material, matrix);
        root.Comment("Procedural slash (one shot, 0.45 s)\nThe light of a sword swung in front of the owner. The model is a flat Arc, and it does not move: Where the light starts moves the picture along the arc, fast at first and then slower. " +
            "The light is widest at the blade and gets thinner behind it. Strength fades it out. Turn In front, tilted for another cut. No mesh and no picture file is needed.\n" +
            "オーナーの前で振った剣の光です（1 回だけ、0.45 秒）。モデルは平らな Arc で、動きません。Where the light starts が、絵を弧に沿って動かします。はじめは速く、あとはゆっくりです。" +
            "光は刃の所でいちばん太く、後ろほど細くなります。Strength で消えます。切る向きは In front, tilted で変えます。モデルや画像のファイルは要りません。");
        return root.Graph;
    }

    // U runs along the arc, V from the inside to the outside. The light is .8 long and starts at the value of Start, a pin.
    private static ProceduralRecipe SlashMaterial(out Guid place, out Guid strength)
    {
        var steps = new PictureSteps(look: 10);
        var uv = steps.Add(0, "UV", []);
        // 0 at the end of the light, .8 at the blade.
        var start = steps.Add(1, "Start", [], [0, 0, 0, 0]);
        var behind = steps.Add(19, "Place in the light", [steps.Add(4, "Along the arc", [0], [1, 0]), steps.Add(28, "Start of the light", [start], [0])]);
        var trail = steps.Lines("Width of the light", behind, false, (.02, 0), (.15, .2), (.35, .52), (.6, .82), (.7, .9), (.76, .72), (.8, .4), (.82, 0));
        var inside = steps.Lines("Thin at the outer edge", steps.Add(4, "Across the arc", [0], [0, 1]), false, (0, 1), (.9, .08), (.95, 0), (.985, .15), (1, 1));
        var streaks = steps.Add(18, "Weak streaks", [steps.Noise("Streaks along the arc", "perlin", uv, 3, 26, seed: 2, octaves: 2), steps.Add(1, "How strong", [], [.32f, .32f, .32f, .32f])]);
        var light = steps.Add(19, "Light", [steps.Add(19, "Light less the inside", [trail, inside]), streaks]);
        var colour = steps.Ramp("Color", light,
            [(0, 0, 0, 0, 1), (.08f, .01f, .06f, .3f, 1), (.25f, .04f, .4f, 1.1f, 1), (.45f, .3f, 1.1f, 1.8f, 1), (.65f, 1.8f, 2.3f, 2.6f, 1), (1, 3, 3.2f, 3.4f, 1)], "linear");
        var weaker = steps.Add(1, "Strength", [], [1, 1, 1, 1]);
        var recipe = steps.Material(steps.Add(18, "Fading", [colour, steps.Add(28, "Strength of all colors", [weaker], [0])]), "additive");
        (place, strength) = (Expose(recipe, start, 0), Expose(recipe, weaker, 0));
        return recipe;
    }
}
