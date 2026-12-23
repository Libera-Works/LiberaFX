using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;
using static LiberaFx.Services.Samples.ParticleSamples;

namespace LiberaFx.Tests;

// #192 a Sweep along the Engine Spline slot Path, which the game moves while the effect plays. The texture repeats every metre,
// however long the spline gets. It was the sample DirectSplineBeam until #368 (the sample is a glowing ribbon now); the engine
// tests compare its vertices, and those of a Sweep that also twists.
internal static class SplineBeamFixture
{
    internal static GraphSnapshot Create()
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
            Operations = [Clouds(0, 3, 1, 3, .5f, 0, -1, 2.67f, 2), Ramp([.05f, .2f, .6f, .5f, .6f, .95f, 1, 1, .1568f, .8432f])], OutputRegister = 2
        });
        var draw = root.AddChild(DirectDrawSchema.KindName, "Beam draw", DirectDrawSchema.CreateModelChild(out var modelPin, out var materialPin));
        root.Wire(model, draw, modelPin, "value");
        root.Wire(material, draw, materialPin, "value");
        var attributes = new Builder();
        var spline = attributes.Add(PointSetTable.EngineSplineKind, "Spline of the game", ("slot", "string", SplineBeamSlot));
        attributes.Wire(spline, attributes.Add(PointSetTable.OutputKind, "Point Set", ("name", "string", SplineBeamSlot)), "model", "points");
        root.AddChild(GraphLayers.AttributeLayerKind, "Attribute Graph", attributes.Graph);
        root.Comment("SplineBeam · a tube that follows a spline of the game (#192)");
        return root.Graph;
    }

    private static ProceduralPixelOperation Ramp(float[] values)
    {
        var packed = new float[12]; values.CopyTo(packed, 0);
        return new() { Kind = 27, InputA = 1, Values = packed };
    }
}
