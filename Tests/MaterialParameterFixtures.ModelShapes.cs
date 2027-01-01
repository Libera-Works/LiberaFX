using System.Text.Json;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;

namespace LiberaFx.Tests;

// #192 a Procedural Model that starts from the engine's own cube is drawn.
//   shape-model-{cpu,direct,gpu}.lfxp   the engine's cube of one metre as the Point Set "Cube", three copies of it 1.25 m apart upward, the
//                                       whole turned by a Twist of a quarter turn from its bottom to its top, with a green one-sided
//                                       opaque Procedural Material.
//   painted-model-{cpu,direct,gpu}.lfxp a mesh of the engine with vertex colours as the Point Set "Painted", and the model made of it, on a white
//                                       one-sided opaque Procedural Material: Tests/Engines/model_vertex_color.py.
// The checks put a red plane through the middle of the towers. The near half of a tower is in front of it, so more than two thirds of
// the green that shows with the plane behind them stays. Of a tower that is inside out only the far half shows, which the plane hides.
internal static partial class MaterialParameterFixtures
{
    private static void WriteModelShapes(string directory)
    {
        foreach (var renderer in LiveShapes)
            File.WriteAllBytes(Path.Combine(directory, $"shape-model-{renderer}.lfxp"),
                SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(ModelShapeGraph(renderer))));
        foreach (var renderer in LiveShapes)
            File.WriteAllBytes(Path.Combine(directory, $"painted-model-{renderer}.lfxp"), SpawnableGroupPackageBinary.Serialize(
                SpawnableGroupPackage.Compile(FromMesh(renderer, "/Game/FX/Painted", [1, 1, 1, 1], ModelInPlanTests.From("Painted", "Painted")))));
    }

    private static GraphSnapshot ModelShapeGraph(string renderer) => FromMesh(renderer, PointSetGpuTests.EngineMeshIdentity, [0, 0.5f, 0, 1],
        ModelInPlanTests.From("Cube", "Tower", Node("GeometryArray", Parameter("count", "int", 3), Parameter("translateY", "float", 1.25)),
            Node("GeometryTwist", Parameter("angle", "float", 90d))));

    // model: made of the Point Set that has its name, which is this mesh of the engine.
    private static GraphSnapshot FromMesh(string renderer, string identity, float[] shown, GraphNodeSnapshot model)
    {
        var color = ProceduralResourceSchema.CreatePixel(1, 0);
        shown.CopyTo(color.Values, 0);
        var material = ProceduralPixelGraph.WithRecipe(Node("ProceduralMaterial"),
            new ProceduralRecipe { Operations = [color], OutputRegister = 1, Blend = "opaque", DoubleSided = false });
        var mesh = Node(PointSetTable.EngineMeshKind, Parameter("mesh", "string", identity));
        var set = Node(PointSetTable.OutputKind, Parameter("name", "string", model.Name == "Tower" ? "Cube" : model.Name));
        var layer = GraphLayers.Find(LiberaFx.Tests.MeshSurfaceFixture.Create(), GraphLayer.Attribute)! with
        {
            ChildGraph = new([mesh, set], [new(mesh.Id, set.Id, "model", "points")])
        };
        return ShapeGraph(renderer + "-shape", "", 0, material, model, new GraphSnapshot([layer], []), white: true);
    }

    private static void ModelShapeEntries()
    {
        foreach (var renderer in LiveShapes)
        {
            var render = JsonDocument.Parse(SpawnableGroupPackage.Compile(ModelShapeGraph(renderer)).RootRenderConfiguration).RootElement;
            Require(render.GetProperty("proceduralResources").EnumerateArray().Any(item => item.GetProperty("kind").GetString() == "ProceduralModel"),
                renderer + ": the tower is a Procedural Model of the package");
        }
    }
}
