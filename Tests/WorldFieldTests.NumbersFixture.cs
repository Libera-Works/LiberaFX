using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;

namespace LiberaFx.Tests;

internal static partial class WorldFieldTests
{
    /// <summary>Tests/Engines/field_numbers.py: the Radius and the Strength of a Field come from the Game Inputs Reach and Power, and the Output Properties
    /// HeardReach and HeardPower say what a node gets of them. A still particle 1 m beside the Field reads it, one on the CPU and one on the GPU:
    /// Color = (Force x, Influence, Distance, 1).</summary>
    private static GraphSnapshot NumbersFixture(out Guid cpu)
    {
        // A Game Input stands once in the effect, so the Field graph has it by name.
        GraphNodeSnapshot Named(string kind, string name) => Node(kind, Parameter("name", "string", name));
        var push = Field("WorldFieldPublishAttractor", "Push", [OwnTag], ("radius", 99d), ("strength", 99d));
        var (nodes, wires, names, numbers) = (new List<GraphNodeSnapshot>(), new List<GraphConnectionSnapshot>(), new List<GraphNodeSnapshot>(), new List<GraphConnectionSnapshot>());
        foreach (var (name, pin, value) in new[] { ("Reach", "radius", 4d), ("Power", "strength", 2d) })
        {
            var game = Node("InputProperty", Parameter("name", "string", name), Parameter("initialValue", "float", value));
            var (heard, shared, use) = (Named("OutputProperty", "Heard" + name), Named("NamedRerouteDeclaration", pin), Named("NamedRerouteUsage", pin));
            nodes.AddRange([game, heard, shared]);
            wires.AddRange([Gives(game, heard, "value", "value"), Gives(game, shared, "in", "value")]);
            names.Add(use);
            numbers.Add(Gives(use, push, pin, "out"));
        }
        var fields = Fields([push, .. names], [.. numbers]);
        var (one, other) = (StillReader("Cpu", "Push"), StillReader("Gpu", "Push"));
        cpu = one.Id;
        _ = RunsOnTests.Switch((fields with
        {
            Nodes = [.. fields.Nodes, one, other, .. nodes], Connections = [.. wires],
            AutoDestroyWhenIdle = false
        }).Alike(), other.Id, out var graph);
        GraphValidator.ValidateDocument(graph);
        return graph;
    }

    /// <summary>A still particle 1 m along +x that reads a Field of its effect: Color = (Force x, Influence, Distance, 1).</summary>
    private static GraphNodeSnapshot StillReader(string name, string heard) => System(name, (_, output, nodes, edges) =>
    {
        var place = Node("FloatX3", Parameter("value", "vector3", new[] { 1d, 0, 0 }));
        nodes.Add(place);
        edges.Add(new(place.Id, output.Id, "position"));
    }, (_, output, nodes, edges) =>
    {
        var self = Node("CpuParticleAttributesInput");
        var field = Node("CpuParticleWorldField", Parameter("field", "string", heard));
        var (force, rgba, color) = (Node("BreakVector3"), Node("ComposeVector4", Parameter("a", "float", 1d)), Node("Vector4ToColor"));
        nodes.AddRange([self, field, force, rgba, color]);
        edges.AddRange([new(self.Id, field.Id, "position", "position"), new(field.Id, force.Id, "a", "force"), new(force.Id, rgba.Id, "r", "x"),
            new(field.Id, rgba.Id, "g", "influence"), new(field.Id, rgba.Id, "b", "distance"), new(rgba.Id, color.Id, "a", "value"), new(color.Id, output.Id, "color")]);
    });

    /// <summary>InteropGameApiTests.cpp: an effect that hears the wind of the others (Libera.Wind), on the CPU and on the GPU.</summary>
    private static GraphSnapshot WindReader(out Guid cpu)
    {
        var fields = Fields([Field("WorldFieldCollectFields", "Wind", ["Libera.Wind"])]);
        var (one, other) = (StillReader("Cpu", "Wind"), StillReader("Gpu", "Wind"));
        cpu = one.Id;
        _ = RunsOnTests.Switch((fields with { Nodes = [.. fields.Nodes, one, other], AutoDestroyWhenIdle = false }).Alike(), other.Id, out var graph);
        GraphValidator.ValidateDocument(graph);
        return graph;
    }

    private static void WriteNumbersFixture(string directory)
    {
        var numbers = NumbersFixture(out var cpu);
        File.WriteAllBytes(Path.Combine(directory, "field-numbers.lfxp"), SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(numbers)));
        File.WriteAllText(Path.Combine(directory, "field-numbers.txt"), $"{cpu:D}" + Environment.NewLine);
        File.WriteAllBytes(Path.Combine(directory, "wind-reader.lfxp"), SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(WindReader(out cpu))));
        File.WriteAllText(Path.Combine(directory, "wind-reader.txt"), $"cpu {cpu:D}" + Environment.NewLine);
    }
}
