using System.Text.Json;
using LiberaFx.Models.Graph;

namespace LiberaFx.Converter.Cpu;

// #562 (docs/design/sdf.md §5): Collide Field on the CPU. With a Scene Depth Field it is Collide Scene Depth. With an SDF Field it is
// reads of its signed distance and normal and ordinary math: touching when the distance is under the radius (any depth inside counts), the
// position pushed out to the radius, the velocity's inward part reflected by bounce and the tangential part slowed by friction. The GPU
// form of the same math is GpuSdfCollide.
public static partial class CpuParticleCompilation
{
    private static GraphSnapshot LowerCollideFields(GraphSnapshot graph, WorldFieldTable world)
    {
        var collides = graph.Nodes.Where(node => CpuParticleSchema.Name(node.Kind) == "CollideField").ToArray();
        if (collides.Length == 0) return graph;
        var nodes = graph.Nodes.Where(node => !collides.Contains(node)).ToList();
        var edges = graph.Connections.ToList();
        foreach (var node in collides)
        {
            var name = node.Parameters?.FirstOrDefault(parameter => parameter.Id == "field")?.Value is { ValueKind: JsonValueKind.String } value ? value.GetString()!.Trim() : "";
            if (name.Length == 0) throw new InvalidDataException($"'{node.Name}' needs the name of an SDF Field or of a Scene Depth Field.");
            if (world.SceneDepth(name) is { } depth)
            {
                var seen = GraphNodeDefinition.Find(new("CollideSceneDepth"))!;
                nodes.Add(node with
                {
                    Kind = seen.Kind, Parameters = [.. node.Parameters!.Where(parameter => parameter.Id != "field"), new("thickness", "float", JsonSerializer.SerializeToElement(depth.Thickness))]
                });
                continue;
            }
            if (world.Fields[world.IndexOf(name, node.Name)].Kind != WorldFieldKind.Sdf)
                throw new InvalidDataException($"'{node.Name}' needs an SDF Field or a Scene Depth Field, and '{name}' is another kind of Field.");
            Expand(node, name, new(node, nodes, edges), edges);
        }
        return graph with { Nodes = nodes.ToArray(), Connections = edges.ToArray() };
    }

    private static void Expand(GraphNodeSnapshot node, string name, GoalBuilder build, List<GraphConnectionSnapshot> edges)
    {
        GoalBuilder.Source Input(string pin, bool vector)
        {
            if (edges.FirstOrDefault(edge => edge.TargetNodeId == node.Id && edge.TargetPortId == pin) is { } wire) return new(wire.SourceNodeId, wire.SourcePortId);
            if (!vector) return build.Constant("field-" + pin, Number(node, pin));
            return GoalBuilder.Output(build.Node("FloatX3", "field-" + pin, ("value", "vector3", Parameter(node, pin))), "FloatX3");
        }
        GoalBuilder.Source Op(string kind, string role, params (string Port, GoalBuilder.Source Value)[] inputs) => build.Op(kind, "field-" + role, inputs);
        GoalBuilder.Source Wide(string role, GoalBuilder.Source number) => Op("ScalarToVector3", role, ("a", number));
        GoalBuilder.Source Less(string type, string role, GoalBuilder.Source number, GoalBuilder.Source limit, GoalBuilder.Source below, GoalBuilder.Source reached) =>
            Op("LogicRuntimeSelect" + type, role, ("number", number), ("limit", limit), ("below", below), ("reached", reached));

        var (position, velocity) = (Input("position", true), Input("velocity", true));
        var field = build.Node("CpuParticleWorldField", "field-read", ("field", "string", name));
        build.Wire(position, field, "position");
        var (distance, normal) = (new GoalBuilder.Source(field, "distance"), new GoalBuilder.Source(field, "direction"));
        var (zero, one) = (build.Constant("field-zero", 0), build.Constant("field-one", 1));
        var radius = Op("Max", "radius-used", ("a", Input("radius", false)), ("b", zero));
        foreach (var port in edges.Where(edge => edge.SourceNodeId == node.Id).Select(edge => edge.SourcePortId ?? "value").Distinct().ToArray())
        {
            GoalBuilder.Source result;
            if (port == "hit") result = Less("Float", "hit", distance, radius, one, zero);
            else if (port == "velocity")
            {
                var speed = Op("DotVector3", "speed", ("a", velocity), ("b", normal));
                var along = Op("SubtractVector3", "along", ("a", velocity), ("b", Op("MultiplyVector3", "inward", ("a", normal), ("b", Wide("speed-wide", speed)))));
                var kept = Op("Subtract", "kept", ("a", one), ("b", Op("Saturate", "friction-used", ("a", Input("friction", false)))));
                var back = Op("Multiply", "back", ("a", speed), ("b", Op("Max", "bounce-used", ("a", Input("bounce", false)), ("b", zero))));
                var bounced = Op("SubtractVector3", "bounced", ("a", Op("MultiplyVector3", "slowed", ("a", along), ("b", Wide("kept-wide", kept)))),
                    ("b", Op("MultiplyVector3", "reflected", ("a", normal), ("b", Wide("back-wide", back)))));
                result = Less("Vector3", "velocity", distance, radius, Less("Vector3", "approaching", speed, zero, bounced, velocity), velocity);
            }
            else
            {
                // surface + normal x radius = position + normal x (radius - distance)
                var push = Op("MultiplyVector3", "push", ("a", normal), ("b", Wide("depth-wide", Op("Subtract", "depth", ("a", radius), ("b", distance)))));
                result = Less("Vector3", "position", distance, radius, Op("AddVector3", "pushed", ("a", position), ("b", push)), position);
            }
            for (var index = 0; index < edges.Count; index++)
                if (edges[index].SourceNodeId == node.Id && (edges[index].SourcePortId ?? "value") == port) edges[index] = edges[index] with { SourceNodeId = result.Node, SourcePortId = result.Port };
        }
        edges.RemoveAll(edge => edge.TargetNodeId == node.Id);
    }
}
