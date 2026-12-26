using LiberaFx.Models.Graph;

namespace LiberaFx.Services.Samples;

// #192 DirectDomeBurst (docs/site/procedural-resources.md): two Revolves. The wave on the ground is a flat profile whose
// height curve gives it a crest; the dome is an upright one whose radius curve is a quarter of a circle, and its End is a pin,
// so it rises from the ground.
public static partial class ParticleSamples
{
    public const string DomeBurstName = "DirectDomeBurst";

    private static GraphSnapshot DomeBurst()
    {
        var root = new Builder();
        var age = OneShot(root, 1.4);

        var inner = new Builder();
        var wave = inner.Add(ProceduralGeometryGraph.RevolveKind, "Wave", ("path", "string", "flat"), ("innerRadius", "float", .45), ("outerRadius", "float", 1d),
            ("radiusOrHeight", "float", .3), ("segments", "int", 32), ("sides", "int", 96),
            ("radiusCurve", "curve", new object[] { new { time = 0, value = 0 }, new { time = .55, value = .22, @in = .9, @out = .9 }, new { time = .8, value = 1 }, new { time = 1, value = 0, @in = -7 } }));
        inner.Wire(wave, inner.Add(ProceduralGeometryGraph.ResultKind, "Geometry Result"), "geometry", "value");
        var ring = root.AddChild("ProceduralModel", "Wave", inner.Graph);

        inner = new Builder();
        // The texture goes round once, and the twist lays it in a spiral.
        var shell = inner.Add(ProceduralGeometryGraph.RevolveKind, "Dome", ("height", "float", 1d), ("radiusOrHeight", "float", 1d),
            ("radiusCurve", "curve", new[] { 0, .2, .4, .55, .7, .8, .88, .94, .98, 1 }.Select(up => (object)new { time = up, value = Math.Round(Math.Sqrt(1 - up * up), 3), interpolation = "linear" }).ToArray()),
            ("segments", "int", 48), ("sides", "int", 96), ("twist", "float", 70d), (ProceduralGraph.ExposedParameter, "string", "end"));
        inner.Wire(shell, inner.Add(ProceduralGeometryGraph.ResultKind, "Geometry Result"), "geometry", "value");
        var dome = root.AddChild("ProceduralModel", "Dome", inner.Graph);
        root.Wire(AgeCurve(root, age, "Rise from the ground", (0, .02), (.12, .55), (.3, .9), (.42, 1)), dome, ProceduralResourceSchema.ScalarPort(shell, 3));

        var streaks = new PictureSteps(look: 9);
        var texture = root.AddProcedural("ProceduralTexture", "Streaks", streaks.Result(
            streaks.Noise("Streaks", "perlin", streaks.Add(0, "UV", []), 28, 4, seed: 12, octaves: 3), 512));
        Skin("Wave", ring, .06, [(0, 0), (.4, .2), (.76, .75), (.82, 1.15), (.95, .55), (1, 0)], [(0, 1), (.35, .9), (1.1, 0)], (0, 1.2), (.1, 2.6), (.3, 4.2), (.7, 5.6), (1.4, 6.4));
        Skin("Dome", dome, .02, [(0, 1.1), (.06, .85), (.25, .5), (.7, .38), (1, .5)], [(0, 1), (.5, .85), (1.25, 0)], (0, 1.7), (.3, 2), (1.4, 2.25));

        root.Comment("DirectDomeBurst · profiles that turn around an axis (#192, one shot, 1.4 s)\n" +
            "Both models start with a Revolve. \"Wave\" turns a flat profile: from the inner to the outer radius, and the curve gives the height, so the ring has a crest. \"Dome\" turns an upright profile: its curve is the distance from the axis, a quarter of a circle that ends at 0, so the top is closed. End is a pin of the dome, and it rises from the ground. The twist lays the streaks in a spiral. Growth is the width in metres, on the scale of the Draw Matrix.\n" +
            "モデルは 2 つとも回転体（Revolve）から始まります。「Wave」は寝かせた輪郭です。内側の半径から外側の半径まで広がり、カーブが高さになるので、輪に盛り上がりができます。「Dome」は立てた輪郭です。カーブが軸からの距離になります。円の 4 分の 1 の形で、最後は 0 なので、てっぺんが閉じます。ドームの「終わり」をピンに出しているので、地面からせり上がります。ねじりで、すじがらせんになります。Growth はメートルの大きさで、Draw Matrix に入ります。");
        return root.Graph;

        void Skin(string name, Guid model, double lift, (double In, double Out)[] along, (double Second, double Value)[] strength, params (double Second, double Value)[] growth)
        {
            var material = root.AddProcedural("ProceduralMaterial", name + " material", DomeBurstMaterial(along, out var fade));
            root.Wire(texture, material, "texture0", "value");
            root.Wire(AgeCurve(root, age, name + " strength", strength), material, MaterialPin(material, fade, 0));
            var scale = root.Add("ComposeVector3", name + " size (metres)");
            var size = AgeCurve(root, age, name + " growth", [.. growth.Select(key => (key.Second, key.Value / 2))]);
            foreach (var axis in (string[])["x", "y", "z"]) root.Wire(size, scale, axis);
            var matrix = root.Add("Transform", name + " place", ("position", "vector3", new[] { 0, lift, 0 }));
            root.Wire(scale, matrix, "scale", "value");
            Show(root, name + " draw", model, material, matrix);
        }
    }

    // Light along the profile (V), torn by the streaks that go around.
    private static ProceduralRecipe DomeBurstMaterial((double In, double Out)[] along, out Guid strength)
    {
        var steps = new PictureSteps(look: 11);
        var light = steps.Lines("Light along the profile", steps.Add(4, "Along the profile", [0], [0, 1]), false, along);
        var streaks = steps.Add(28, "Streaks", [steps.Texture("Streaks texture", steps.Add(0, "UV", []))], [0]);
        var torn = steps.Add(18, "Light in the streaks", [light, steps.Lines("Contrast of the streaks", streaks, false, (0, .1), (.42, .3), (.6, 1), (1, 1.5))]);
        var weaker = steps.Add(1, "Strength", [], [1, 1, 1, 1]);
        var left = steps.Add(18, "Fading", [torn, steps.Add(28, "Strength everywhere", [weaker], [0])]);
        var colour = steps.Ramp("Color", left, [(0, 0, 0, 0, 1), (.2f, .02f, .07f, .16f, 1), (.5f, .06f, .4f, .75f, 1), (.8f, .4f, 1.2f, 1.6f, 1), (1.2f, 2, 2.6f, 2.8f, 1)], "linear");
        var recipe = steps.Material(colour, "additive") with { DoubleSided = true };
        strength = Expose(recipe, weaker, 0);
        return recipe;
    }
}
