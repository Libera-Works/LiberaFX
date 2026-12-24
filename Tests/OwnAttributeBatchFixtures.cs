using System.Text.Json;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;

namespace LiberaFx.Tests;

/// <summary>#500: stages that read and write many attributes of their own, for the batch ctest. "values": reads, writes, and a write that a
/// Compare sends to some particles, with Core nodes of every family between them (Smoothstep, quaternions, noise, random, a collider), so that the
/// Update uses worker threads only when each of them may run there. "late-error": the same, and the Move after the writes fails for particle 40.</summary>
internal static class OwnAttributeBatchFixtures
{
    internal static void Write(string directory, GraphSnapshot lasting, GraphSnapshot shortLived, VfxCompileOptions options)
    {
        foreach (var late in new[] { false, true })
            File.WriteAllBytes(Path.Combine(directory, late ? "CpuOwn-late-error.lfxp" : "CpuOwn-values.lfxp"),
                SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(Create(late ? lasting : shortLived, late), options: options)));
    }

    private static GraphSnapshot Create(GraphSnapshot graph, bool late)
    {
        GraphNodeSnapshot Stage(GraphNodeSnapshot stage)
        {
            var name = CpuParticleSchema.Name(stage.Kind);
            if (name is not ("CpuParticleSpawn" or "CpuParticleUpdate")) return stage;
            var (nodes, edges) = (stage.ChildGraph!.Nodes.ToList(), stage.ChildGraph.Connections.ToList());
            GraphNodeDefinition Definition(string kind) => GraphNodeDefinition.All.Single(item => item.TypeName == kind);
            GraphNodeSnapshot Add(string kind, params (string Id, string Type, object Value)[] parameters)
            {
                var definition = Definition(kind);
                var node = new GraphNodeSnapshot(Guid.NewGuid(), definition.Kind, definition.Name, 0, 0, definition.PortType, definition.PortCategory,
                    Parameters: [.. parameters.Select(item => new NodeParameterSnapshot(item.Id, item.Type, JsonSerializer.SerializeToElement(item.Value)))]);
                nodes.Add(node);
                return node;
            }
            void Wire(GraphNodeSnapshot source, GraphNodeSnapshot target, string input, string? output = null) =>
                edges.Add(new(source.Id, target.Id, input, output ?? GraphNodeDefinition.All.Single(item => item.Kind == source.Kind).OutputPorts?.FirstOrDefault()?.Id));
            GraphNodeSnapshot Read(string attribute, string type) =>
                Add(ParticleAttributeSchema.ReadKind, ("attribute", "string", attribute), ("type", "string", type));
            GraphNodeSnapshot Set(string attribute, string type, GraphNodeSnapshot? value = null, object? number = null)
            {
                var set = number is null ? Add(ParticleAttributeSchema.SetKind, ("attribute", "string", attribute), ("type", "string", type)) :
                    Add(ParticleAttributeSchema.SetKind, ("attribute", "string", attribute), ("type", "string", type), ("value", VariableSchema.ParameterType(type), number));
                if (value is not null) Wire(value, set, "value");
                return set;
            }
            var last = nodes.Single(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleAttributesOutput");
            void Then(GraphNodeSnapshot next)
            {
                edges.Add(new(last.Id, next.Id, "signal", "then"));
                last = next;
            }
            var id = Add("CpuParticleId");
            if (name == "CpuParticleSpawn")
            {
                var start = Add("Multiply", ("b", "float", .1)); Wire(id, start, "a");
                Then(Set("Phase", "Float", start));
                Then(Set("Wind", "FloatX3", number: new[] { .1, .05, -.02 }));
                Then(Set("Tint", "Color", number: new[] { .2, .4, .6, .8 }));
            }
            else
            {
                var (age, position, phase, wind, tint) = (Add("CpuParticleAge"), Add("CpuParticlePosition"), Read("Phase", "Float"), Read("Wind", "FloatX3"), Read("Tint", "Color"));
                var step = Add("RandomFloat", ("seed", "float", 7d), ("sampleIndex", "float", 3d), ("min", "float", .01), ("max", "float", .02)); // the same for all
                var ahead = Add("Add"); Wire(phase, ahead, "a"); Wire(step, ahead, "b");
                var turn = Add("QuaternionAxisAngle", ("axis", "vector3", new[] { 0d, 1, 0 })); Wire(ahead, turn, "angle");
                var turned = Add("QuaternionRotateVector"); Wire(turn, turned, "q"); Wire(wind, turned, "vector");
                var swirl = Add("CurlNoise", ("seed", "float", 5d), ("octaves", "float", 2d), ("gain", "float", .5)); Wire(position, swirl, "position");
                var slow = Add("MultiplyVector3", ("b", "vector3", new[] { .01, .01, .01 })); Wire(swirl, slow, "a");
                var blown = Add("AddVector3"); Wire(turned, blown, "a"); Wire(slow, blown, "b");
                var fade = Add("Smoothstep", ("b", "float", 0d), ("c", "float", 2d)); Wire(age, fade, "a");
                var ease = Add("Fraction"); Wire(fade, ease, "a");
                var moved = Add("AddVector3"); Wire(position, moved, "a"); Wire(blown, moved, "b");
                var ground = Add("CollidePlane"); Wire(moved, ground, "position"); Wire(turned, ground, "velocity");
                var size = Add("ComposeVector2"); Wire(ease, size, "x"); Wire(phase, size, "y");
                Then(Set("Phase", "Float", ahead)); Then(Set("Wind", "FloatX3", turned)); Then(Set("Tint", "Color", tint));
                var (setPosition, setSize, setColor) = (Add("CpuParticleSetPosition"), Add("CpuParticleSetSize"), Add("CpuParticleSetColor"));
                Wire(ground, setPosition, "value"); Wire(size, setSize, "value"); Wire(tint, setColor, "value");
                Then(setPosition); Then(setSize); Then(setColor);
                var fired = Add(GraphLogicalSchema.CompareKind, ("operation", "enum:" + GraphLogicalSchema.CompareOperatorTypeId.ToString("D"), 5),
                    ("mode", "enum:" + GraphLogicalSchema.CompareModeTypeId.ToString("D"), 0));
                Wire(age, fired, "a"); Wire(Add("Float", ("value", "float", .3)), fired, "b");
                Wire(fired, Set("Tint", "Color", number: new[] { .9, .1, .3, 1 }), "signal", GraphLogicalSchema.EventOutput);
                if (late)
                {
                    // 3e38 for particle 40, 0 for the others: one step of Move goes past the largest float.
                    var away = Add("Subtract", ("b", "float", 40d)); Wire(id, away, "a");
                    var distance = Add("Abs"); Wire(away, distance, "a");
                    var near = Add("Subtract", ("a", "float", 1d)); Wire(distance, near, "b");
                    var only = Add("Saturate"); Wire(near, only, "a");
                    var push = Add("Multiply", ("b", "float", 3e38)); Wire(only, push, "a");
                    var acceleration = Add("ComposeVector3"); Wire(push, acceleration, "x");
                    var kick = Add("CpuParticleSetVelocity"); Wire(acceleration, kick, "value");
                    Then(kick);
                    var move = Add("CpuParticleMove"); Wire(acceleration, move, "acceleration");
                    Then(move);
                    Then(Set("Phase", "Float", phase));
                }
            }
            return stage with { ChildGraph = stage.ChildGraph with { Nodes = [.. nodes], Connections = [.. edges] } };
        }
        GraphNodeSnapshot System(GraphNodeSnapshot node) => !CpuParticleSchema.IsContainer(node.Kind) ? node :
            ParticleAttributeFixtures.With(node with { ChildGraph = node.ChildGraph! with { Nodes = [.. node.ChildGraph.Nodes.Select(Stage)] } },
                ("Phase", "Float"), ("Wind", "FloatX3"), ("Tint", "Color"));
        return graph with { Nodes = [.. graph.Nodes.Select(System)] };
    }
}
