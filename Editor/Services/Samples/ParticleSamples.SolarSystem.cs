using LiberaFx.Models.Graph;

namespace LiberaFx.Services.Samples;

// #230, #368 SolarSystem (docs/site/direct-draw.md): Transform nodes with a Parent. Sun root -> orbit (turns with time) -> frame (moved out by
// the radius) -> body (spin and size). The frame does not spin, so it always has the Sun on its -X side: the night of a planet hangs on it.
public static partial class ParticleSamples
{
    public const string SolarSystemName = "SolarSystem";
    private const double SolarPaper = 14;
    private static readonly (string Name, double Radius, double Orbit, double Spin, double Size, ProceduralRecipe Look)[] SolarPlanets =
    [
        ("Mercury", 1.7, 48, 60, .28, PlanetMaterial(14, 8, 8, [.12f, .1f, .09f], [.5f, .43f, .37f])),
        ("Venus", 2.7, 32, -40, .44, PlanetMaterial(15, 3, 12, [.75f, .42f, .13f], [1, .85f, .5f])),
        ("Earth", 4, 20, 90, .56, PlanetMaterial(16, 4, 4, [.01f, .06f, .3f], [.06f, .32f, .08f], hard: true)),
        ("Mars", 6, 12, 70, .4, PlanetMaterial(17, 5, 7, [.28f, .05f, .02f], [.8f, .28f, .11f]))
    ];

    internal static GraphSnapshot SolarSystem()
    {
        var root = new Builder();
        root.Block("Sun and clock", "Every body turns with this clock and stands in the space of the Sun root.\nどの星もこの時計で回り、Sun root の空間に置かれます。");
        var time = root.Add("Time", "Solar clock (seconds)");
        var sun = Frame("Sun root", root.Add(OwnerMatrixLowering.KindName, "Owner Matrix"), ("position", "vector3", new[] { 0, 1d, 0 }));
        var ball = root.AddProcedural("ProceduralModel", "Ball, 1 m", new ProceduralRecipe { Shape = 11, Size = [1, 1, 1], SegmentsU = 40, SegmentsV = 20, PivotMode = 0 });
        Ball("Sun", Turning("Sun body", sun, 8, 1.5), root.AddProcedural("ProceduralMaterial", "Sun surface", SunMaterial()));
        var glow = DirectDrawSchema.CreateChild();
        var around = root.AddChild(DirectDrawSchema.KindName, "Sun glow", glow);
        root.Wire(root.AddProcedural("ProceduralMaterial", "Glow", SunGlowMaterial()), around, DirectDrawSchema.SpriteMaterialPin(glow)!, "value");
        root.Wire(Frame("Size of the glow", sun, ("scale", "vector3", new[] { 4.6, 4.6, 4.6 })), around, "drawMatrix", "value");
        root.Block("Orbits", "Four thin rings on one plane.\n1 枚の平面に描いた 4 本の細い輪です。");
        var paper = root.AddProcedural("ProceduralModel", "Paper of the orbits",
            new ProceduralRecipe { Shape = 14, Size = [(float)SolarPaper, (float)SolarPaper, 1], SegmentsU = 1, SegmentsV = 1, PivotMode = 0 });
        Draw("Orbits", paper, Frame("Flat", sun, ("rotation", "vector3", new[] { 90d, 0, 0 })), root.AddProcedural("ProceduralMaterial", "Orbit lines", OrbitMaterial()));
        root.Block("Night", "The dark side, on the side away from the Sun. All planets share it.\n太陽と反対の側の暗さ。どの惑星も同じものを使います。");
        var night = root.AddProcedural("ProceduralMaterial", "Night side", NightMaterial());
        Guid earth = default;
        foreach (var planet in SolarPlanets)
        {
            root.Block(planet.Name, "Orbit, frame (moved out by the radius), then the body that spins and the night that does not.\n" +
                "公転、軌道上の場所（半径だけ外へ）の順です。その上に、自転する本体と、自転しない夜の側が乗ります。");
            var frame = OnOrbit(planet.Name, sun, planet.Radius, planet.Orbit);
            Ball(planet.Name, Turning(planet.Name + " body", frame, planet.Spin, planet.Size), root.AddProcedural("ProceduralMaterial", planet.Name + " surface", planet.Look));
            Ball(planet.Name + " night", Frame(planet.Name + " night size", frame, Uniform(planet.Size * 1.03)), night);
            if (planet.Name == "Earth") earth = frame;
        }
        // The Moon's parent is the Earth's frame, not its spinning body.
        root.Block("Moon", "Its parent is the frame of the Earth: it goes with the Earth, but does not spin with it.\n" +
            "親は地球の frame です。地球について動きますが、地球の自転では回りません。");
        var moon = OnOrbit("Moon", earth, .62, 110);
        Ball("Moon", Frame("Moon body", moon, Uniform(.15)), root.AddProcedural("ProceduralMaterial", "Moon surface", PlanetMaterial(18, 7, 7, [.3f, .3f, .32f], [.75f, .75f, .78f])));
        root.Comment("SolarSystem · Transform nodes with a Parent\n" +
            "Each body hangs on a chain of Transform nodes: Sun root, an orbit that turns with the time, a frame moved out by the radius, and the body with its spin and size. " +
            "The Moon hangs on the frame of the Earth. The night side hangs on the frame too: the frame turns with the orbit only, so its -X side always looks at the Sun.\n" +
            "どの星も Transform ノードの列にぶら下がります：Sun root、時間で回る公転、半径だけ外へ動かした frame、自転と大きさを持つ本体の順です。" +
            "月は地球の frame にぶら下がります。夜の側も frame に付いています。frame は公転だけで回るので、-X の側がいつも太陽を向きます。");
        return root.Graph;

        (string, string, object) Uniform(double size) => ("scale", "vector3", new[] { size, size, size });

        Guid Frame(string name, Guid parent, params (string, string, object)[] values)
        {
            var frame = root.Add("Transform", name, values);
            root.Wire(parent, frame, "parent", "value");
            return frame;
        }

        Guid Turning(string name, Guid parent, double degreesPerSecond, double size)
        {
            var frame = Frame(name, parent, Uniform(size));
            var degrees = root.Add("Multiply", name + " (degrees)", ("b", "float", degreesPerSecond));
            root.Wire(time, degrees, "a");
            var rotation = root.Add("ComposeVector3", name + " rotation (Y)");
            root.Wire(degrees, rotation, "y");
            root.Wire(rotation, frame, "rotation", "value");
            return frame;
        }

        Guid OnOrbit(string name, Guid parent, double radius, double degreesPerSecond) =>
            Frame(name + " frame", Turning(name + " orbit", parent, degreesPerSecond, 1), ("position", "vector3", new[] { radius, 0, 0 }));

        void Ball(string name, Guid matrix, Guid material) => Draw(name, ball, matrix, material);

        void Draw(string name, Guid model, Guid matrix, Guid material)
        {
            var draw = root.AddChild(DirectDrawSchema.KindName, name, DirectDrawSchema.CreateModelChild(out var modelPin, out var materialPin));
            root.Wire(model, draw, modelPin, "value");
            root.Wire(material, draw, materialPin, "value");
            root.Wire(matrix, draw, "drawMatrix", "value");
        }
    }

    // Clouds or land: a noise that has no seam, between two colours.
    private static ProceduralRecipe PlanetMaterial(byte look, float across, float up, float[] low, float[] high, bool hard = false)
    {
        var steps = new PictureSteps(look);
        var noise = steps.Noise("Surface", "fbm", steps.Add(0, "UV", []), across, up, look, 4);
        var colour = steps.Ramp("Colour of the surface", noise, hard
            ? [(.47f, low[0], low[1], low[2], 1), (.5f, .5f, .45f, .25f, 1), (.52f, high[0], high[1], high[2], 1), (.72f, .3f, .22f, .1f, 1)]
            : [(.25f, low[0], low[1], low[2], 1), (.75f, high[0], high[1], high[2], 1)], "linear");
        return steps.Material(colour, "opaque");
    }

    private static ProceduralRecipe SunMaterial()
    {
        var steps = new PictureSteps(19);
        var noise = steps.Noise("Boiling", "fbm", steps.Add(0, "UV", []), 10, 10, 3, 4);
        return steps.Material(steps.Ramp("Colour of the Sun", noise, [(.25f, 1.6f, .35f, .03f, 1), (.5f, 2.6f, 1.1f, .15f, 1), (.75f, 3.4f, 2.5f, .9f, 1)], "smooth"), "opaque");
    }

    private static ProceduralRecipe SunGlowMaterial()
    {
        var steps = new PictureSteps(20);
        var fall = steps.Curve("Fades outward", steps.Add(5, "Away from the middle", [0], [.5f, .5f, 2]), (0, .5), (.32, .5), (.5, .16), (.75, .03), (1, 0));
        return steps.Material(steps.Add(18, "Orange", [fall, steps.Add(1, "Colour", [], [1, .42f, .08f, 1])]), "additive");
    }

    private static ProceduralRecipe OrbitMaterial()
    {
        var steps = new PictureSteps(21);
        uint lines = 0;
        foreach (var planet in SolarPlanets)
        {
            var ring = steps.Add(6, planet.Name + " orbit", [0], [.5f, .5f, (float)(planet.Radius / SolarPaper), .0002f, .0016f]);
            lines = lines == 0 ? ring : steps.Add(17, "Lines", [lines, ring]);
        }
        return steps.Material(steps.Add(18, "Blue grey", [lines, steps.Add(1, "Colour", [], [.12f, .2f, .32f, 1])]), "additive");
    }

    // Black with an alpha that follows the way around the ball.
    private static ProceduralRecipe NightMaterial()
    {
        var steps = new PictureSteps(22);
        var around = steps.Add(4, "Around the ball", [0], [1, 0, 0]);
        return steps.Material(steps.Ramp("Day and night", around, [(0, 0, 0, .01f, .93f), (.2f, 0, 0, .01f, .85f), (.32f, 0, 0, .01f, 0), (.68f, 0, 0, .01f, 0), (.8f, 0, 0, .01f, .85f), (1, 0, 0, .01f, .93f)], "smooth"), "alpha");
    }
}
