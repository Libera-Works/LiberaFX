using LiberaFx.Models.Graph;

namespace LiberaFx.Services.Samples;

// #368: a ring of light that runs over the ground. One Direct Draw of a flat Ring that the Draw Matrix makes larger.
public static partial class ParticleSamples
{
    public const string ShockwaveName = "ProceduralShockwave";

    private static GraphSnapshot Shockwave()
    {
        var root = new Builder();
        var age = OneShot(root, .75);
        var model = root.AddProcedural("ProceduralModel", "Ring", new ProceduralRecipe { Shape = 4, SegmentsU = 96, SegmentsV = 1, Size = [1, 1, 1], InnerRadius = .3f });
        var streaks = new PictureSteps(look: 9);
        var texture = root.AddProcedural("ProceduralTexture", "Streaks", streaks.Result(
            streaks.Noise("Streaks", "perlin", streaks.Add(0, "UV", []), 40, 3, seed: 4, octaves: 3), 512));
        var material = root.AddProcedural("ProceduralMaterial", "Shock wave material", ShockwaveMaterial(out var gone, out var strength));
        root.Wire(texture, material, "texture0", "value");
        root.Wire(AgeCurve(root, age, "How much is gone", (0, 0), (.15, .1), (.7, .75)), material, MaterialPin(material, gone, 0));
        root.Wire(AgeCurve(root, age, "Strength", (0, 1), (.2, 1), (.7, 0)), material, MaterialPin(material, strength, 0));
        var scale = root.Add("ComposeVector3", "Width (metres)", ("y", "float", 1d));
        var width = AgeCurve(root, age, "Growth", (0, .6), (.08, 2.6), (.18, 4), (.35, 5.2), (.75, 6.2));
        root.Wire(width, scale, "x"); root.Wire(width, scale, "z");
        var matrix = root.Add("Transform", "Just above the ground", ("position", "vector3", new[] { 0, .05, 0 }));
        root.Wire(scale, matrix, "scale", "value");
        Show(root, "Shock wave", model, material, matrix);
        root.Comment("Procedural shock wave (one shot, 0.75 s)\nA ring of light that runs outward over the ground, for a landing or an impact. The model is a flat Ring 1 m wide; Growth is its width in metres, fast at first and then slower, on the scale of the Draw Matrix. " +
            "The Procedural Texture Streaks tears the light behind the bright front, and How much is gone eats it away. No mesh and no picture file is needed.\n" +
            "地面を外へ走る光の輪です。着地や衝撃に使います（1 回だけ、0.75 秒）。モデルは幅 1 m の平らな Ring です。Growth がメートルの幅で、Draw Matrix の大きさに入ります。はじめは速く、あとはゆっくりです。" +
            "Procedural Texture の Streaks が、明るい先端の後ろの光をちぎり、How much is gone が少しずつ消します。モデルや画像のファイルは要りません。");
        return root.Graph;
    }

    private static ProceduralRecipe ShockwaveMaterial(out Guid gone, out Guid strength)
    {
        var steps = new PictureSteps(look: 11);
        var across = steps.Add(4, "From the inside to the outside", [0], [0, 1]);
        var front = steps.Lines("Bright front, weak behind", across, false, (0, 0), (.3, .12), (.65, .4), (.86, .7), (.93, 1.15), (.96, 1), (.985, .3), (1, 0));
        var torn = steps.Lines("Torn behind the front", across, false, (0, 1), (.7, .8), (.93, .12), (1, .3));
        var streaks = steps.Add(28, "Streaks", [steps.Texture("Streaks texture", steps.Add(0, "UV", []))], [0]);
        var less = steps.Add(1, "Gone", [], [0, 0, 0, 0]);
        var light = steps.Add(19, "Light", [steps.Add(19, "Light less the streaks", [front, steps.Add(18, "Streaks behind the front", [streaks, torn])]), steps.Add(28, "Gone everywhere", [less], [0])]);
        var colour = steps.Ramp("Color", light, [(0, 0, 0, 0, 1), (.15f, .02f, .06f, .2f, 1), (.4f, .15f, .4f, 1, 1), (.7f, .7f, 1.3f, 2, 1), (1, 2.6f, 2.9f, 3.2f, 1)], "linear");
        var weaker = steps.Add(1, "Strength", [], [1, 1, 1, 1]);
        var recipe = steps.Material(steps.Add(18, "Fading", [colour, steps.Add(28, "Strength of all colors", [weaker], [0])]), "additive");
        (gone, strength) = (Expose(recipe, less, 0), Expose(recipe, weaker, 0));
        return recipe;
    }
}
