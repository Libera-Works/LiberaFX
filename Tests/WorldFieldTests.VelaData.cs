using LiberaFx.Models.Graph;

namespace LiberaFx.Tests;

internal static partial class WorldFieldTests
{
    /// <summary>Effects with a GPU Particle that reads what no sample has: a turning shape, fluids, a line that carries, every kind of field, own columns of a Point Set. For the values of Vela.</summary>
    internal static IReadOnlyList<(string Name, GraphSnapshot Graph)> WithGpuData() =>
    [
        ("a turning shape", OwnerPlaced(SpinnerWithGpu())), ("fluids", OwnerPlaced(GpuFluidFixture(cpu: false))), ("a line that carries", LineCarry()),
        ("every kind of field", OwnerPlaced(WithGpuReader(WithKindFields(Crystal(), 0), kinds: true))), ("own columns", PointSetGpuTests.Attributes(PointSetGpuTests.Graph()))
    ];
}
