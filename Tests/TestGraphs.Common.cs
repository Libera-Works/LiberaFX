using System.Text.Json;
using System.Text.Json.Serialization;
using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Project;
using LiberaFx.Models.Project;
using LiberaFx.Converter.Cpu;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.Assets;

// The names that fixtures share with the samples, and a Field that writes to the World.
internal static partial class TestGraphs
{
    // Names that fixtures share with the samples.
    internal const string ElementHitsName = "ElementHits";
    internal const string LogoFromPointSet = "LogoA", LogoToPointSet = "LogoB";
    internal const double LogoArrivalSeconds = 2.5;
    internal const string SplineBeamSlot = "Path";

    public const string MeshSurfacePointSet = "Sphere";

    // A sample's Field source: its tags, and Write to World Field on (off by default).
    internal static IReadOnlyList<NodeParameterSnapshot> WritingToWorldField(IReadOnlyList<NodeParameterSnapshot>? parameters,
        IReadOnlyList<string> tags) =>
        [.. GraphLayers.WithTags(parameters, tags)!.Where(parameter => parameter.Id != LiberaFx.Converter.Cpu.WorldFieldTable.WriteParameter),
            new NodeParameterSnapshot(LiberaFx.Converter.Cpu.WorldFieldTable.WriteParameter, "bool", System.Text.Json.JsonSerializer.SerializeToElement(true))];
}
