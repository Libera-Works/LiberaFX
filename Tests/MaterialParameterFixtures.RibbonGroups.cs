using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Gpu;

namespace LiberaFx.Tests;

// #524: which neighbours a Spatial joins. ribbon-groups-*.lfxp (--topology-fixtures): one white ribbon particle a second is born by turns at
// x = -1 and x = 1 and rises 1 m a second for 4 seconds, so two that follow each other are 2.24 m apart and the next of the same side is 2 m
// away. Custom0 is the side, 0 or 0.5. On the CPU and on the GPU (Tests/Engines/ribbon_groups.py):
//   plain   radius 2.3: the sides and the steps between them
//   other   connects different groups: only the steps
//   same    connects the same group: only the sides
//   apart   Min Distance 2.1: only the steps
internal static partial class MaterialParameterFixtures
{
    internal static IEnumerable<(string Name, GraphSnapshot Graph)> RibbonGroups()
    {
        foreach (var gpu in new[] { false, true })
            foreach (var (name, settings) in new (string, NodeParameterSnapshot[])[]
                     {
                         ("plain", []), ("other", [Parameter("group", "string", Custom)]),
                         ("same", [Parameter("group", "string", Custom), Parameter("joinGroup", "string", "same")]),
                         ("apart", [Parameter("minDistance", "float", 2.1)])
                     })
            {
                var (system, _, layer) = ParticleRibbon(gpu, Node("TopologySpatial", [Parameter("radius", "float", 2.3), Parameter("maxNeighbors", "int", 8), .. settings]), 1);
                yield return ($"ribbon-groups-{name}-{(gpu ? "gpu" : "cpu")}",
                    new GraphSnapshot([layer, gpu ? GpuSides(system) : CpuSides(system)], []) { AutoDestroyWhenIdle = false });
            }
    }

    private static GraphNodeSnapshot GpuSides(GraphNodeSnapshot system)
    {
        var state = GpuParticleEditorService.ReadState(system);
        var spawn = GpuDsl.Compile("""
            @Position = float3(frac(particleId * 0.5) * 4 - 1, 0, 0);
            @Velocity = float3(0, 1, 0);
            @Lifetime = 4;
            @Size = float2(0.2, 0.2);
            @Color = float4(1, 1, 1, 1);
            @Tint = float4(1, 1, 1, 1);
            @Custom0 = frac(particleId * 0.5);
            """, "spawn", KernelStage.Spawn, options: new DslLoweringOptions { AttributeDeclarations = state.Program.Attributes });
        return CardEmission.WithState(system, state with { Program = state.Program with { Kernels = [spawn, .. state.Program.Kernels.Skip(1)] } });
    }

    private static GraphNodeSnapshot CpuSides(GraphNodeSnapshot system) =>
        Changed(system, kind => CpuParticleSchema.Name(kind) == "CpuParticleSpawn", stage =>
        {
            var graph = stage.ChildGraph!;
            var output = graph.Nodes.Single(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleAttributesOutput");
            GraphNodeSnapshot id = Node("CpuParticleId"), half = Node("Multiply", Parameter("b", "float", 0.5)), side = Node("Fraction"),
                wide = Node("Multiply", Parameter("b", "float", 4.0)), x = Node("Subtract", Parameter("b", "float", 1.0)), place = Node("ComposeVector3"),
                size = Node("FloatX2", Parameter("value", "vector2", new[] { 0.2, 0.2 }));
            string[] changed = ["position", "size", ParticleAttributeFixtures.Pin(Custom)];
            return stage with { ChildGraph = graph with
            {
                Nodes = [.. graph.Nodes, id, half, side, wide, x, place, size],
                Connections = [.. graph.Connections.Where(edge => edge.TargetNodeId != output.Id || !changed.Contains(edge.TargetPortId)),
                    new(id.Id, half.Id, "a", "value"), new(half.Id, side.Id, "a"), new(side.Id, wide.Id, "a", "value"), new(wide.Id, x.Id, "a"), new(x.Id, place.Id, "x"),
                    new(place.Id, output.Id, changed[0], "value"), new(size.Id, output.Id, changed[1], null), new(side.Id, output.Id, changed[2], "value")]
            } };
        });
}
