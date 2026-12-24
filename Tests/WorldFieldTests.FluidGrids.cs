using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Gpu;

namespace LiberaFx.Tests;

// #455: GPU particles that read a fluid (docs/design/fluid-fields.md), for the engines.
internal static partial class WorldFieldTests
{
    /// <summary>Where the readers of <see cref="GpuFluidFixture"/> read the fluid: in its source, off the middle.</summary>
    private static readonly double[] GridPoint = [.1, .05, 0];

    /// <summary>A Fluid 2D at the owner, and GPU particles that read it at GridPoint: one system of its own effect and one of a placed
    /// effect. Each particle stands at (3, 0, 0) + the velocity that it reads, so a particle at the origin sees by its distance what
    /// the GPU read: "Near" that of its own effect, "Far" that of the other. Everything is placed by the owner, so the two distances
    /// stay when an engine turns the owner, and only then if the fluid's velocity turns with it. <paramref name="cpu"/>: a particle
    /// "Leaf" reads the same fluid at the same place on the CPU; without it nothing on the CPU does, and no grid may be read back.</summary>
    internal static GraphSnapshot GpuFluidFixture(bool cpu)
    {
        var flow = Field("WorldFieldCollectFluids", "Flow", ["Libera.Ink"]);
        flow = WithFlag(flow, excludeSelf: false);
        var at = FormattableString.Invariant($"float3({GridPoint[0]}, {GridPoint[1]}, {GridPoint[2]})");
        GraphSnapshot Walker(string tag)
        {
            var walker = GpuKi(update: $$"""
                @Position = float3(3, 0, 0) + worldField("Flow:velocity", {{at}});
                @Velocity = float3(0, 0, 0);
                """);
            // The tag is the system's own: that of the container would also be on the particles that look for it.
            walker = walker with { Nodes = [.. walker.Nodes.Select(node => node.Kind.Value == "GpuParticle" || GraphLayers.IsLayer(node.Kind)
                ? node with { Parameters = GraphLayers.WithTags(node.Parameters, GraphLayers.IsLayer(node.Kind) ? [] : [tag]) } : node)] };
            return WithField(walker, flow);
        }
        var graph = EffectNodePlayTests.Parent(Asset(OwnerPlaced(Walker("FarWalker.Spark")).Alike()));
        var own = OwnerPlaced(Walker("NearWalker.Spark"));
        Fluid(TaggedFluid2D(), "Fluid2D", out var ink);
        graph = graph with { Nodes = [.. graph.Nodes, .. own.Nodes, ink with { Name = "Ink" }], Connections = [.. graph.Connections, .. own.Connections] };
        foreach (var name in new[] { "Near", "Far" })
        {
            var seen = WithFlag(Field("WorldFieldCollectParticles", name + "Seen", [name + "Walker"], ("radius", 6d)), excludeSelf: false);
            graph = At(Reader(name, WithField(graph, seen), name + "Seen", ("influence", null), ("inside", null), ("distance", null), ("count", null)), name, [0, 0, 0]);
        }
        if (cpu) graph = At(Reader("Leaf", graph, "Flow", ("velocity", "x"), ("velocity", "y"), ("velocity", "z"), ("count", null)), "Leaf", GridPoint);
        return LiberaFx.Services.Samples.SampleOwnerWiring.Wire(Staying(graph) with { AutoDestroyWhenIdle = false }, "gpu-fluids");

        // Reader puts its first particle at (1, 0, 0), as the product of (1, 1, 1) and (1, 0, 0): here a sum.
        static GraphSnapshot At(GraphSnapshot graph, string system, double[] place)
        {
            GraphNodeSnapshot Move(GraphNodeSnapshot node) => node with
            {
                ChildGraph = node.ChildGraph is not { } child ? null : child with
                {
                    Nodes = [.. child.Nodes.Select(inner => inner.Kind.Value != "MultiplyVector3" ? Move(inner)
                        : Node("AddVector3", Parameter("b", "vector3", place.Select(value => value - 1).ToArray())) with { Id = inner.Id })]
                }
            };
            return graph with { Nodes = [.. graph.Nodes.Select(node => node.Name == system ? Move(node) : node)] };
        }
    }

    /// <summary>The kernels and the editor cannot include the header with the sizes of the grids: they have the same numbers.</summary>
    private static void VerifyFluidGridLimits()
    {
        var core = Path.Combine(GodotPackagePreviewTests.FindRepositoryRoot(), "Core");
        var header = File.ReadAllText(Path.Combine(core, "include", "liberafx", "engine", "Fields", "LbFluidField.h"));
        (int Axis, int Cells) Limit(string name)
        {
            var match = global::System.Text.RegularExpressions.Regex.Match(header, name + @"\{(\d+), (\d+)\}");
            Require(match.Success, "LbFluidField.h has " + name + ".");
            return (int.Parse(match.Groups[1].Value), int.Parse(match.Groups[2].Value));
        }
        var (cpu, gpu) = (Limit("kLbFluidFieldCpuLimit"), Limit("kLbFluidFieldGpuLimit"));
        Require(cpu == (GpuFluidField.MaxAxisCells, GpuFluidField.MaxCells), "The editor has the CPU grid's size of LbFluidField.h.");
        foreach (var name in new[] { "Fluid2D", "Fluid3D" })
        {
            var shader = File.ReadAllText(Path.Combine(core, "Shared", "Shaders", name, name + ".lsl"));
            Require(shader.Contains($"Reduce(id, {cpu.Axis}, {cpu.Cells});") && shader.Contains($"Reduce(id, {gpu.Axis}, {gpu.Cells});"),
                name + ".lsl has the grid sizes of LbFluidField.h.");
        }
    }

    /// <summary>gpu-fluid.txt: name, file, the systems Near and Far, the two GPU systems, and Leaf when it has one.</summary>
    private static void WriteGpuFluids(string directory)
    {
        var lines = new List<string>();
        foreach (var (name, cpu) in new[] { ("gpu-only", false), ("with-cpu", true) })
        {
            var graph = GpuFluidFixture(cpu);
            File.WriteAllBytes(Path.Combine(directory, $"gpu-fluid-{name}.lfxp"),
                SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(RibbonTestGraphs.Direct(graph))));
            Guid Id(string system) => graph.Nodes.Single(node => node.Name == system).Id;
            var ids = new List<Guid> { Id("Near"), Id("Far"), graph.Nodes.Single(node => node.Kind.Value == "GpuParticle").Id, PlacedGpuSystems(graph).Single() };
            if (cpu) ids.Add(Id("Leaf"));
            lines.Add($"{name} gpu-fluid-{name}.lfxp " + string.Join(' ', ids.Select(id => id.ToString("D"))));
        }
        File.WriteAllLines(Path.Combine(directory, "gpu-fluid.txt"), lines);
    }
}
