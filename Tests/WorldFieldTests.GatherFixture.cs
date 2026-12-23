using System.Globalization;
using LiberaFx.Converter.Cpu;
using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Gpu;

namespace LiberaFx.Tests;

// #404: a GPU and a CPU system with the same three particles, a Particle Field of each, and CPU systems that read both at the
// same places. The engine gathers the GPU's particles in a compute pass and reads the grid back; Core gathers the CPU's, so an
// engine test only compares the readers in pairs (Godot particle_field_smoke, Unity LiberaParticleFieldVerification).
internal static partial class WorldFieldTests
{
    // Reader of the GPU's field, reader of the CPU's field that must say the same.
    private static readonly (string Gpu, string Cpu)[] GatherPairs = [("GpuDensity", "CpuDensity"), ("GpuVelocity", "CpuVelocity"), ("GpuHeat", "CpuHeat")];

    // Particle n (0, 1, 2) stays at First + n * Step with the velocity (n + 1) * Speed. No two lie in the same cell.
    private static readonly double[] First = [.65, .1, -.15], Step = [.6, .2, .25], Speed = [3, -1, .5];

    // particle-field.lfxp and particle-field.txt: "gpu <GPU Particle>", then "pair <reader of the GPU's> <reader of the CPU's>".
    private static void WriteGatherFixture(string directory)
    {
        var graph = OwnerPlaced(GatherPair());
        string Id(string name) => graph.Nodes.Single(node => node.Name == name).Id.ToString("D");
        File.WriteAllBytes(Path.Combine(directory, "particle-field.lfxp"),
            SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(RibbonTestGraphs.Direct(graph))));
        File.WriteAllLines(Path.Combine(directory, "particle-field.txt"),
            [$"gpu {Id("Sparks")}", .. GatherPairs.Select(pair => $"pair {Id("Read" + pair.Gpu)} {Id("Read" + pair.Cpu)}")]);
    }

    // The CPU's half has values that tell something: no zeros, no full influence, and different ones at the two places.
    private static void GatherFixtureTellsSomething()
    {
        foreach (var name in GatherPairs.Select(pair => pair.Cpu).Distinct())
        {
            var (one, two) = Leaves(GatherPair(), 4, reader: "Read" + name);
            Require(one.Concat(two).All(value => Math.Abs(value) > .01) && one[3] < .9 && two[3] < .9 && Math.Abs(one[0] - two[0]) > .05,
                $"The {name} readers of the Particle Field fixture: {string.Join(", ", one)} / {string.Join(", ", two)}");
        }
    }

    private static GraphSnapshot GatherPair()
    {
        GraphNodeSnapshot Field(string name, string system, double channel, params (string Id, object Value)[] more) => Kind(WorldFieldTable.GatherKind, name,
            [("system", system), ("channel", channel), ("extent", new[] { 4d, 4, 4 }), ("cell", 1d), ("fullDensity", 2d), .. more]);
        var graph = Fields([Field("GpuDensity", "Sparks", 0), Field("GpuVelocity", "Sparks", 1), Field("GpuHeat", "Sparks", 2, ("attribute", "Heat")),
            Field("CpuDensity", "Twin", 0), Field("CpuVelocity", "Twin", 1),
            Field("CpuHeat", "Twin", 2, ("attribute", "0"), ("attributeWidth", 3d))]);
        foreach (var name in GatherPairs.Select(pair => pair.Gpu).Concat(GatherPairs.Select(pair => pair.Cpu)).Distinct())
            graph = Reader("Read" + name, graph, name, ("force", "x"), ("force", "y"), ("force", "z"), ("influence", null));
        return Staying(graph with { Nodes = [.. graph.Nodes, Twin(), GatherSparks()] });
    }

    // A CPU particle's id begins at 1. Its custom slots 0-2 hold the GPU's Heat: a custom attribute is gathered as it is, while the
    // velocity turns with the owner, so the two fields differ as soon as an engine test turns the owner.
    private static GraphNodeSnapshot Twin() => System("Twin", (spawn, output, nodes, edges) =>
    {
        var id = Node("CpuParticleId");
        var number = Node("ScalarToVector3");
        var along = Node("MultiplyVector3", Parameter("b", "vector3", Step));
        var place = Node("AddVector3", Parameter("b", "vector3", First.Zip(Step, (first, step) => first - step).ToArray()));
        var speed = Node("MultiplyVector3", Parameter("b", "vector3", Speed));
        var lanes = Node("BreakVector3");
        nodes.AddRange([id, number, along, place, speed, lanes]);
        edges.AddRange([new(id.Id, number.Id, "a", "value"), new(number.Id, along.Id, "a"), new(along.Id, place.Id, "a"), new(place.Id, output.Id, "position"),
            new(number.Id, speed.Id, "a"), new(speed.Id, output.Id, "velocity"), new(speed.Id, lanes.Id, "a")]);
        var last = output;
        foreach (var (lane, slot) in new[] { ("x", 0), ("y", 1), ("z", 2) })
        {
            var write = Node("CpuParticleCustomWrite", Parameter("slot", "int", slot));
            nodes.Add(write);
            edges.AddRange([new(last.Id, write.Id, "signal", "then"), new(lanes.Id, write.Id, "value", lane)]);
            last = write;
        }
    }, (_, _, _, _) => { }, burst: 3);

    private static GraphNodeSnapshot GatherSparks()
    {
        string Vector(double[] value) => $"float3({string.Join(", ", value.Select(lane => lane.ToString(CultureInfo.InvariantCulture)))})";
        var state = new GpuEditorState();
        var heat = new AttributeDeclaration("Heat", GpuType.Float3) { Key = Guid.NewGuid() };
        var options = new DslLoweringOptions { AttributeDeclarations = [.. state.Program.Attributes, heat] };
        var values = $"@Position = {Vector(First)} + {Vector(Step)} * particleId; @Velocity = {Vector(Speed)} * (particleId + 1); @Heat = {Vector(Speed)} * (particleId + 1);";
        state = state with
        {
            ResourceAssetPaths = state.Program.Resources.ToDictionary(r => r.Id, _ => "builtin:white"),
            Program = state.Program with
            {
                Capacity = 4, InitialBurst = 3, SpawnRate = 0, Attributes = [.. state.Program.Attributes, heat],
                Kernels = [GpuDsl.Compile(values + " @Lifetime = 1000; @Size = float2(1, 1); @Color = float4(1, 1, 1, 1);", "spawn", KernelStage.Spawn, options: options),
                    GpuDsl.Compile(values, "update", KernelStage.Update, options: options)]
            }
        };
        var definition = Definition("GpuParticle");
        var id = Guid.NewGuid();
        return RenderGraphSchema.WithDefault(new GraphNodeSnapshot(id, definition.Kind, "Sparks", 0, 0, definition.PortType, definition.PortCategory,
            Parameters: [new(GpuParticleEditorService.ParameterId, "gpuState",
                global::System.Text.Json.JsonSerializer.SerializeToElement(state, GpuParticleEditorService.Json))],
            ChildGraph: new GraphSnapshot([ParticleEmission.Create(id, 0, 3)], [])));
    }
}
