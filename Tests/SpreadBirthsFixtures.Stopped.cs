using System.Text.Json;
using System.Text.Json.Nodes;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;

namespace LiberaFx.Tests;

// stopped-births.lfxp: the systems of spread-births.lfxp, "inherit" and "gpuInherit", all of them stopped on Low (quality tier 0).
//   inherit  CPU, born at the owner's point with the way of the owner's step (the place of the Delta Matrix) as its Velocity, in metres a
//            second, and nothing else. So how fast a particle flies tells what the Emitter Delta of its Spawn was.
//   gpuInherit  the same on the GPU, with a Capacity of its own, by which a test finds it: its Spawn reads the Emitter Delta Matrix (Tests/Engines/births_after_rest.py compares the two).
// stopped-births.txt has the ids. stopped-births-fixed.lfxp is the same with a 60 Hz fixed step.
// Native: liberafx_spread_births_tests (stops, pauses and late starts of a moving emitter).
internal static partial class SpreadBirthsFixtures
{
    private static void WriteStopped(string directory)
    {
        var owner = Node("OwnerMatrix");
        GraphNodeSnapshot[] systems = [Cpu("cpu", 1000, false), Gpu(), Cpu("follow", 1000, false, true), Inherit(), Gpu("gpuInherit", "transformPoint(emitterDeltaMatrix, float3(0, 0, 0))", 512)];
        var graph = RibbonTestGraphs.Direct(new GraphSnapshot([owner, .. systems],
            systems.Select(system => new GraphConnectionSnapshot(owner.Id, system.Id, "emitterMatrix", "value")).ToArray()));
        GraphValidator.ValidateDocument(graph);
        foreach (var (name, document) in new[] { ("stopped-births.lfxp", graph), ("stopped-births-fixed.lfxp", graph with { FixedStepRate = FixedRate }) })
            File.WriteAllBytes(Path.Combine(directory, name), SpawnableGroupPackageBinary.Serialize(OffOnLow(SpawnableGroupPackage.Compile(document), systems)));
        File.WriteAllLines(Path.Combine(directory, "stopped-births.txt"), systems.Select(system => $"{system.Name} {system.Id:D}"));
    }

    // The Stop rows as DrawLevelsLowering writes them. CPU systems that nothing draws have no row in Quality Profiles, so they are given here.
    private static SpawnableGroupPackage OffOnLow(SpawnableGroupPackage package, IEnumerable<GraphNodeSnapshot> systems)
    {
        var configuration = JsonNode.Parse(package.RootRenderConfiguration)!.AsObject();
        configuration[DrawLevelsLowering.StopsProperty] = new JsonArray([.. systems.Select(system => new JsonObject
        {
            ["kind"] = system.Kind.Value == "GpuParticle" ? "gpu" : "cpu", ["system"] = system.Id.ToString("D"), ["tiers"] = 1
        })]);
        return package with { RootRenderConfiguration = JsonSerializer.SerializeToUtf8Bytes(configuration) };
    }

    private static GraphNodeSnapshot Inherit()
    {
        var system = Cpu("inherit", 1000, false);
        return system with
        {
            ChildGraph = system.ChildGraph! with
            {
                Nodes = system.ChildGraph.Nodes.Select(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleSpawn"
                    ? node with { ChildGraph = InheritedVelocity(node.ChildGraph!) } : node).ToArray()
            }
        };
    }

    private static GraphSnapshot InheritedVelocity(GraphSnapshot stage)
    {
        var output = stage.Nodes.Single(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleAttributesOutput");
        GraphNodeSnapshot emitter = Node("CpuParticleEmitterInput"), moved = Node("TransformPoint"),
            origin = Node("FloatX3", Parameter("value", "vector3", new[] { 0d, 0, 0 }));
        return stage with
        {
            Nodes = [.. stage.Nodes, emitter, moved, origin],
            Connections = [.. stage.Connections.Where(edge => !(edge.TargetNodeId == output.Id && edge.TargetPortId == "velocity")),
                new(emitter.Id, moved.Id, "matrix", "deltaMatrix"), new(origin.Id, moved.Id, "point"),
                new(moved.Id, output.Id, "velocity", "value")]
        };
    }
}
