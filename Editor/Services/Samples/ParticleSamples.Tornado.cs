using LiberaFx.Models.Graph;

namespace LiberaFx.Services.Samples;

// #192 DirectTornado (docs/site/procedural-resources.md): two Sweeps along a line, one inside the other, narrow at the
// ground and wide at the top, bent by the same moving Noise. Masked materials (#343) tear the rim of the funnel and leave
// only streaks of the wider layer. End is a pin of both models, so Effect Age lets the tornado grow. Dust at the foot.
public static partial class ParticleSamples
{
    public const string TornadoName = "DirectTornado";

    private static GraphSnapshot Tornado()
    {
        var root = new Builder();
        var age = root.Add("EffectAge", "Effect age");
        var grow = root.Add("Mad", "Grow from the ground", ("b", "float", .6), ("c", "float", .15));
        root.Wire(age, grow, "a", "value");
        var whole = root.Add("Min", "Not longer than the path", ("b", "float", 1d));
        root.Wire(grow, whole, "a", "value");
        Wall("Funnel", 4, 1.3, [new { time = 0, value = .1, @out = .1 }, new { time = .5, value = .24, @in = .6, @out = .6 },
                new { time = .85, value = .62, @in = 1.9, @out = 1.9 }, new { time = 1, value = 1, @in = 3.2 }],
            TornadoSkin(uv => Clouds(uv, 2, 11, 4, .55f, 10, -1, 25), .26f, [.17f, .135f, .11f, 1, .86f, .75f, .6f, 1, .2f, .8f], [0, -3.2f, 3.1f]));
        Wall("Streaks", 3.8, 1.6, [new { time = 0, value = .2, @out = -.2 }, new { time = .15, value = .165, @in = 0, @out = .1 },
                new { time = .55, value = .3, @in = .7, @out = .7 }, new { time = .85, value = .66, @in = 1.9, @out = 1.9 }, new { time = 1, value = 1, @in = 3 }],
            TornadoSkin(uv => Clouds(uv, 1, 15, 4, .6f, 10, -1, 21.94f, 2), .269f, [.3f, .25f, .2f, 1, 1, .9f, .74f, 1, .45f, .8f], [0, -.2f, .04f]));
        AddLayer(root, new Layer("Dust at the foot")
        {
            Rate = 32, Shape = EmitShape.Circle, ShapeSize = [.2], ShapeCenter = [0, .1, 0], RadialSpeed = (.5, 1.1),
            Velocity = [0, .3, 0], VelocitySpread = [.15, .15, .15], Life = (.9, 1.6), Size = [.45, .45], SizeRandom = .3, SizeOverLife = (.6, 1.9),
            Drag = 1.6, ColorStart = [.5, .42, .33, 1], ColorEnd = [.62, .54, .44, 1], Alpha = [(0, 0), (.2, .5), (1, 0)], Additive = false, Texture = Look.Smoke
        });
        root.Comment("DirectTornado · a section swept along a path (#192)\n" +
            "Open the Procedural Model \"Funnel\". A Sweep moves a round section along a line of 4 m. The curve of its radius makes it narrow at the ground and wide at the top; the twist turns the texture around it. Noise moves the rings while playing. \"Streaks\" is the same, a little wider. Both materials are Masked: the noise of the colours also cuts holes, more of them toward the rim, so the edge is torn and only streaks are left of the wider layer. End is exposed as a pin, so Effect Age lets the tornado grow from the ground. A CPU Particle makes the dust at the foot.\n" +
            "Procedural Model「Funnel」を開いてください。スイープは、丸い断面を 4 m の線に沿って動かします。半径のカーブで、地面では細く、上では太くなります。ねじりは、テクスチャをまわりに巻きます。ノイズは、再生中に輪を揺らします。「Streaks」は同じ作りで、少し太くしています。マテリアルは 2 つともマスクです。色のノイズで穴もあけ、ふちに近いほど多く切り抜くので、ふちはちぎれ、太いほうは筋だけが残ります。「終わり」をピンに出しているので、Effect Age で地面から伸びます。足もとの土ぼこりは CPU Particle です。");
        return root.Graph with { AutoDestroyWhenIdle = false };

        void Wall(string name, double length, double radius, object[] radiusCurve, ProceduralRecipe skin)
        {
            var inner = new Builder();
            // Many sides: the twist turns the corners of the section, which a coarse one shows as teeth in the outline.
            var sweep = inner.Add(ProceduralGeometryGraph.SweepKind, name, ("length", "float", length), ("segments", "int", 96), ("sides", "int", 48), ("radius", "float", radius),
                ("radiusCurve", "curve", radiusCurve), ("twist", "float", 420d), ("end", "float", 1d), (ProceduralGraph.ExposedParameter, "string", "end"));
            // Around the origin, not the middle of each layer, so that both sway together.
            var sway = inner.Add("GeometryNoise", "Sway", ("animated", "bool", true), ("axis", "string", "X"), ("amplitude", "float", .22), ("frequency", "float", .7), ("speed", "float", 1.1), ("customPivot", "bool", true));
            inner.Wire(sweep, sway, "geometry", "value");
            inner.Wire(sway, inner.Add(ProceduralGeometryGraph.ResultKind, "Geometry Result"), "geometry", "value");
            var model = root.AddChild("ProceduralModel", name, inner.Graph);
            root.Wire(whole, model, ProceduralResourceSchema.ScalarPort(sweep, 3), "value");
            var material = root.AddProcedural("ProceduralMaterial", name + " material", skin);
            var draw = root.AddChild(DirectDrawSchema.KindName, name + " draw", DirectDrawSchema.CreateModelChild(out var modelPin, out var materialPin));
            root.Wire(model, draw, modelPin, "value");
            root.Wire(material, draw, materialPin, "value");
        }
    }

    // Noise around the sweep without a seam: the noise at U and at U - 1, mixed by U, so U = 0 and U = 1 are the same. It
    // gives the colour, and with `cut` (a, b, c of a U + b V + c) added the opacity: Masked draws it from 0.5 up.
    private static ProceduralRecipe TornadoSkin(Func<uint, ProceduralPixelOperation> noise, float low, float[] colours, float[] cut) => ProceduralResourceSchema.Default("ProceduralMaterial") with
    {
        Operations =
        [
            noise(0), Greys(1, low), Pixel(3, 0, 0, [1, 1, -1, 0, 0, 0, 0]), noise(3), Greys(4, low), Pixel(4, 0, 0, [1, 0, 0]), Pixel(25, 6, 0, []),
            Pixel(18, 2, 7, []), Pixel(18, 5, 6, []), Pixel(17, 8, 9, []), Pixel(27, 10, 0, colours), Pixel(4, 0, 0, cut), Pixel(17, 10, 12, []),
            Pixel(29, 11, 13, [])
        ],
        OutputRegister = 14, Blend = "masked", DoubleSided = true, Emission = 1
    };
}
