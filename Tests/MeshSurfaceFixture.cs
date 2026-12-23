using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;
using static LiberaFx.Services.Samples.ParticleSamples;

namespace LiberaFx.Tests;

// The sample CpuMeshSurface as it was until #368: a burst of 256 particles from the surface of a sphere. The checks and the engine tests
// count these particles or put another source in place of the sphere.
internal static class MeshSurfaceFixture
{
    internal static GraphSnapshot Create()
    {
        var root = new Builder();
        root.System(false, 256, 0, 3, [0.2, 0.65, 1, 1], pointSet: MeshSurfacePointSet);
        var attributes = new Builder();
        var mesh = attributes.AddProcedural("ProceduralModel", "Emitter sphere", new ProceduralRecipe { Shape = 11, Size = [2, 2, 2], SegmentsU = 24, SegmentsV = 12 });
        attributes.Wire(mesh, attributes.Add(PointSetTable.OutputKind, "Point Set", ("name", "string", MeshSurfacePointSet)), "model", "value");
        root.AddChild(GraphLayers.AttributeLayerKind, "Attribute Graph", attributes.Graph);
        return Place(root.Graph, "CpuMeshSurface");
    }
}
