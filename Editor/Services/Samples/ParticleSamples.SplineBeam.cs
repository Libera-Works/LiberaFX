using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;

namespace LiberaFx.Services.Samples;

// #192 DirectSplineBeam (docs/site/procedural-resources.md): a Sweep along the Engine Spline slot Path, which the game can move
// while the effect plays. The texture repeats every metre, however long the spline gets. No particles.
public static partial class ParticleSamples
{
    public const string SplineBeamName = "DirectSplineBeam", SplineBeamSlot = "Path";

    private static GraphSnapshot SplineBeam()
    {
        var root = new Builder();
        var tube = new Builder();
        var sweep = tube.Add(ProceduralGeometryGraph.SweepKind, "Along the spline", (ProceduralGeometryGraph.Path, "string", ProceduralGeometryGraph.FromPointSet),
            (ProceduralGeometryGraph.PointSet, "string", SplineBeamSlot), ("segments", "int", 48), ("sides", "int", 12), ("radius", "float", .12),
            ("radiusCurve", "curve", new object[] { new { time = 0, value = .3, @out = 3 }, new { time = .2, value = 1 }, new { time = .8, value = 1 }, new { time = 1, value = .3, @in = -3 } }),
            ("textureV", "string", "tile"), ("tileLength", "float", 1d));
        tube.Wire(sweep, tube.Add(ProceduralGeometryGraph.ResultKind, "Geometry Result"), "geometry", "value");
        var model = root.AddChild("ProceduralModel", "Beam", tube.Graph);
        var material = root.AddProcedural("ProceduralMaterial", "Energy", ProceduralResourceSchema.Default("ProceduralMaterial") with
        {
            // One-sided: the far wall would show through in the order of the triangles, as stripes.
            Blend = "alpha", DoubleSided = false, Emission = 2,
            Operations = [Clouds(0, 3, 1, 3, .5f, 0, -1, 2.67f, 2), Pixel(27, 1, 0, [.05f, .2f, .6f, .5f, .6f, .95f, 1, 1, .1568f, .8432f])], OutputRegister = 2
        });
        var draw = root.AddChild(DirectDrawSchema.KindName, "Beam draw", DirectDrawSchema.CreateModelChild(out var modelPin, out var materialPin));
        root.Wire(model, draw, modelPin, "value");
        root.Wire(material, draw, materialPin, "value");
        var attributes = new Builder();
        var spline = attributes.Add(PointSetTable.EngineSplineKind, "Spline of the game", ("slot", "string", SplineBeamSlot));
        attributes.Wire(spline, attributes.Add(PointSetTable.OutputKind, "Point Set", ("name", "string", SplineBeamSlot)), "model", "points");
        root.AddChild(GraphLayers.AttributeLayerKind, "Attribute Graph", attributes.Graph);
        root.Comment("DirectSplineBeam · a tube that follows a spline of the game (#192)\n" +
            "The Attribute Graph has an Engine Spline with the slot Path. In the Procedural Model \"Beam\" a Sweep moves a round section along it. Put a spline on the object that plays the effect: the beam appears on it, and follows when the game moves the spline. Texture along the path is Tile, so one repeat stays one metre long. Without a spline nothing is drawn, also in the preview of this editor.\n" +
            "Attribute Graph に、スロット「Path」の Engine Spline があります。Procedural Model「Beam」では、スイープが丸い断面をそれに沿って動かします。エフェクトを再生するオブジェクトにスプラインを付けると、その上にビームが現れ、ゲームがスプラインを動かすと追いかけます。道すじ方向の模様は「くり返す」なので、1 回分の長さはいつも 1 m です。スプラインがないと何も描きません。このエディターのプレビューでも同じです。");
        return root.Graph;
    }
}
