using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Gpu;
using static LiberaFx.Tests.FinishFixtures;

namespace LiberaFx.Tests;

/// <summary>
/// #562 what the Spawn and the Update of a card read of the Effect Graph, stage-inputs.lfxp of --effect-node-fixtures: the card "CPU" and the same one
/// on the GPU, "GPU". A particle is born where the owner is (Vector 3). Each step moves it by a 100th of the owner's place then, and gives it the owner's place
/// and the effect's age as its colour (Vector 4), 1 + the age + the age of its scope, read in the card, as its width (a Scalar) and, from 0.1 s on, 2 as its height (a Bool; else 1). A pin without a
/// wire adds its Default, 0.25 m, to the first place. Two fixed steps in 1/60 s.
/// </summary>
internal static class StageInputFixture
{
    public const string File = "stage-inputs.lfxp";

    public static void Write(string directory)
    {
        var graph = Graph(out var cpu);
        GraphValidator.ValidateDocument(graph);
        System.IO.File.WriteAllBytes(Path.Combine(directory, File), SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph)));
        System.IO.File.WriteAllText(Path.Combine(directory, Path.ChangeExtension(File, ".txt")), $"cpu {cpu:D}\n");
        // A Vector 4 too many: the message names the card.
        var full = Enumerable.Range(0, 6).Select(_ => Node("FloatX4")).ToArray();
        foreach (var count in new[] { 4, 5 })
        {
            var inputs = full.Take(count).Select(_ => Node("CpuParticleInputVector4")).ToArray();
            var stage = new GraphSnapshot([.. inputs, Node("Add")], [.. inputs.Select(input => new GraphConnectionSnapshot(input.Id, Guid.Empty, "a"))]);
            var wires = inputs.Zip(full).ToDictionary(pair => pair.First.Id, pair => new GraphConnectionSnapshot(pair.Second.Id, Guid.Empty));
            try { _ = new GpuStageInputs(wires, [stage]); if (count == 5) throw new InvalidOperationException("Five Vector 4 do not fit."); }
            catch (InvalidDataException) when (count == 5) { }
        }
    }

    private static GraphSnapshot Graph(out Guid cpu)
    {
        var owner = Node("OwnerMatrix");
        var place = Node("DecomposeTransform");
        var lanes = Node("BreakVector3");
        var age = Node("EffectAge");
        var color = Node("ComposeVector4");
        var width = Node("Add", Parameter("b", "float", 1d));
        var late = Node("Compare", Parameter("operation", "enum:e9778c40-209b-4ce8-918d-35c000000010", 4));
        var limit = Node("Float", Parameter("value", "float", .1));
        var nodes = new List<GraphNodeSnapshot> { owner, place, lanes, age, color, width, late, limit };
        var edges = new List<GraphConnectionSnapshot>
        {
            new(owner.Id, place.Id, "matrix", "value"), new(place.Id, lanes.Id, "a", "position"), new(lanes.Id, color.Id, "r", "x"), new(lanes.Id, color.Id, "g", "y"),
            new(lanes.Id, color.Id, "b", "z"), new(age.Id, color.Id, "a", "value"), new(age.Id, width.Id, "a", "value"), new(age.Id, late.Id, "a", "value"), new(limit.Id, late.Id, "b")
        };
        Guid Add(string name)
        {
            GraphNodeSnapshot Input(string type, string pin, params NodeParameterSnapshot[] parameters) => Node("CpuParticleInput" + type, parameters) with { Name = pin };
            var (born, plus) = (Input("Vector3", "Place"), Input("Vector3", "Beside", Parameter("value", "vector3", new[] { .25, 0, 0 })));
            var (way, tint, wide, high) = (Input("Vector3", "Way"), Input("Vector4", "Tint"), Input("Float", "Wide"), Input("Bool", "High"));
            var card = WorldFieldTests.System(name, (_, output, inner, wires) =>
            {
                var sum = Node("AddVector3");
                inner.AddRange([born, plus, sum]);
                wires.AddRange([new(born.Id, sum.Id, "a"), new(plus.Id, sum.Id, "b"), new(sum.Id, output.Id, "position")]);
            }, (_, output, inner, wires) =>
            {
                var read = inner.Single(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleAttributesInput");
                var (part, sum, toColor, number, one, size) = (Node("MultiplyVector3", Parameter("b", "vector3", new[] { .01, .01, .01 })), Node("AddVector3"), Node("Vector4ToColor"), Node("BoolToFloat"), Node("Add", Parameter("b", "float", 1d)), Node("ComposeVector2"));
                var (scope, both) = (Node("InstanceAge"), Node("Add"));
                inner.AddRange([way, tint, wide, high, part, sum, toColor, number, one, size, scope, both]);
                wires.AddRange([new(way.Id, part.Id, "a"), new(part.Id, sum.Id, "a"), new(read.Id, sum.Id, "b", "position"), new(sum.Id, output.Id, "position"),
                    new(tint.Id, toColor.Id, "a"), new(toColor.Id, output.Id, "color"), new(high.Id, number.Id, "a"), new(number.Id, one.Id, "a"),
                    new(wide.Id, both.Id, "a"), new(scope.Id, both.Id, "b", "value"), new(both.Id, size.Id, "x"), new(one.Id, size.Id, "y"), new(size.Id, output.Id, "size", "value")]);
            });
            nodes.Add(card);
            edges.AddRange([new(place.Id, card.Id, CpuParticleSchema.PortId(born.Id), "position"), new(place.Id, card.Id, CpuParticleSchema.PortId(way.Id), "position"),
                new(color.Id, card.Id, CpuParticleSchema.PortId(tint.Id), "value"), new(width.Id, card.Id, CpuParticleSchema.PortId(wide.Id)),
                new(late.Id, card.Id, CpuParticleSchema.PortId(high.Id), "condition")]);
            return card.Id;
        }
        cpu = Add("CPU");
        var gpu = Add("GPU");
        _ = RunsOnTests.Switch(new GraphSnapshot(nodes, edges) { AutoDestroyWhenIdle = false, FixedStepRate = 120 }.Alike(), gpu, out var graph);
        return graph;
    }
}
