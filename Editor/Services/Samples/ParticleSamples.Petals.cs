using LiberaFx.Models.Graph;

namespace LiberaFx.Services.Samples;

// #192 DirectPetals (docs/site/procedural-resources.md): one Procedural Model with branches. A Leaf is bent and repeated
// around a middle, a Sphere is merged in, and Copy to Points puts the flower on every point of a low Sphere. The Bend's
// Angle is a pin of the model, so Instance Age opens and closes all flowers. No particles.
public static partial class ParticleSamples
{
    public const string PetalsName = "DirectPetals";

    private static GraphSnapshot Petals()
    {
        var root = new Builder();
        var model = root.AddChild("ProceduralModel", "Flowers", Flowers(out var bend));
        var age = root.Add("InstanceAge", "Seconds since the start");
        var speed = root.Add("Multiply", "Open and close speed", ("b", "float", 1.2));
        root.Wire(age, speed, "a", "value");
        var wave = root.Add("Sin", "Open and close");
        root.Wire(speed, wave, "a");
        var angle = root.Add("Mad", "Bend (degrees)", ("b", "float", 45d), ("c", "float", 60d));
        root.Wire(wave, angle, "a", "value");
        root.Wire(angle, model, ProceduralResourceSchema.ScalarPort(bend, 0), "value");
        var material = root.AddProcedural("ProceduralMaterial", "Petal colours", ProceduralResourceSchema.Default("ProceduralMaterial") with
        {
            Blend = "alpha", Emission = 1,
            Operations = [Pixel(4, 0, 0, [1, 0, 0]), Pixel(27, 1, 0, [1, .75f, .2f, 1, .95f, .2f, .45f, 1, 0, .8f])], OutputRegister = 2
        });
        var draw = root.AddChild(DirectDrawSchema.KindName, "Flowers draw", DirectDrawSchema.CreateModelChild(out var modelPin, out var materialPin));
        root.Wire(model, draw, modelPin, "value");
        root.Wire(material, draw, materialPin, "value");
        root.Wire(root.Add("Transform", "Placement", ("position", "vector3", new[] { 0, 1.2, 0 })), draw, "drawMatrix", "value");
        root.Comment("DirectPetals · a model with branches: Merge and Copy to Points (#192)\n" +
            "Open the Procedural Model \"Flowers\" and switch to Nodes. A Leaf is laid down, bent and repeated around a middle by a radial Array. Merge joins the petals and a small Sphere into one flower. Copy to Points puts one flower on each point of a Sphere with few segments, standing along its normals, with a random scale and turn. The Angle of the Bend is exposed as a pin, so Instance Age opens and closes every flower.\n" +
            "Procedural Model「Flowers」を開き、「ノード」表示に切り替えてください。Leaf を寝かせて曲げ、放射状の Array で中心のまわりに並べます。結合で花びらと小さな Sphere を 1 つの花にします。点にコピーは、分割の少ない Sphere の各点に花を 1 つずつ、法線に沿って立てて置きます。大きさと向きは少しずつ変わります。Bend の角度をピンに出しているので、Instance Age ですべての花が開いたり閉じたりします。");
        return root.Graph;
    }

    private static GraphSnapshot Flowers(out Guid bend)
    {
        var graph = new Builder();
        var leaf = graph.Add("GeometryShape", "Petal", ("shape", "string", "Leaf"), ("segmentsU", "int", 6), ("segmentsV", "int", 2),
            ("size", "vector3", new[] { .16, .34, .2 }), ("pivotMode", "string", "Origin"));
        var lay = graph.Add("GeometryTransform", "Lay it down", ("translateX", "float", .17), ("rotateZ", "float", -90d));
        graph.Wire(leaf, lay, "geometry", "value");
        bend = graph.Add("GeometryBend", "Open", ("axis", "string", "X"), ("angle", "float", 60d), (ProceduralGraph.ExposedParameter, "string", "angle"));
        graph.Wire(lay, bend, "geometry", "value");
        var ring = graph.Add("GeometryArray", "Around the middle", ("axis", "string", "Z"), ("count", "int", 8), ("radial", "bool", true), ("radius", "float", .03), ("sweep", "float", 360d));
        graph.Wire(bend, ring, "geometry", "value");
        var up = graph.Add("GeometryTransform", "Face up", ("rotateX", "float", -90d));
        graph.Wire(ring, up, "geometry", "value");
        var middle = graph.Add("GeometryShape", "Middle", ("shape", "string", "Sphere"), ("segmentsU", "int", 6), ("segmentsV", "int", 3),
            ("size", "vector3", new[] { .08, .05, .08 }), ("pivotMode", "string", "Origin"));
        var flower = graph.Add(ProceduralGeometryGraph.MergeKind, "Flower");
        graph.Wire(up, flower, "geometry1", "value");
        graph.Wire(middle, flower, "geometry2", "value");
        var ball = graph.Add("GeometryShape", "Places", ("shape", "string", "Sphere"), ("segmentsU", "int", 6), ("segmentsV", "int", 3),
            ("size", "vector3", new[] { 1.4, 1.4, 1.4 }), ("pivotMode", "string", "Origin"));
        var copies = graph.Add(ProceduralGeometryGraph.CopyKind, "A flower on each point", ("scaleFrom", "float", .7), ("scaleTo", "float", 1.1),
            ("rotationTo", "vector3", new[] { 0d, 45, 0 }), ("seed", "int", 7));
        graph.Wire(flower, copies, "geometry", "value");
        graph.Wire(ball, copies, "points", "value");
        graph.Wire(copies, graph.Add(ProceduralGeometryGraph.ResultKind, "Geometry Result"), "geometry", "value");
        // In the order above: the line of the flower, and each other Shape below the node that reads it.
        (double X, double Y)[] places = [(0, 0), (400, 0), (700, 0), (1000, 0), (1300, 0), (1180, 320), (1600, 0), (1560, 320), (1960, 0), (2340, 0)];
        var made = graph.Graph;
        return made with { Nodes = [.. made.Nodes.Select((node, index) => node with { X = places[index].X, Y = places[index].Y })] };
    }
}
