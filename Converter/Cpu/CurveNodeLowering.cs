using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using LiberaFx.Models.Graph;

namespace LiberaFx.Converter.Cpu;

// Sample Curve and Follow Curve (#105, docs/design/spline-point-sets.md) in CPU particle stages. Both expand
// into generic nodes and a curve Point Set Sample + Read Point Attributes, which LowerPointSets lowers next:
//   Sample Curve:  u -> Location -> Position, frame, Scale, Length, Roll and the Curve Matrix, whose
//                  columns are (Normal * Scale.x, Binormal * Scale.y, Tangent * Scale.z, Position).
//   Follow Curve:  u = Start (+ the Start Location's global u) + Speed * Age, wrapped (Loop) or clamped
//                  (Clamp, Kill); theta = Phase + Angular Speed * Age;
//                  Position = Matrix x CurveMatrix(u) x (r cos theta, r sin theta, 0), then Kill sets Life 0
//                  once u leaves [0, 1]. Matrix defaults to the Emitter Input matrix.
internal static class CurveNodes
{
    public static GraphSnapshot Expand(GraphSnapshot graph)
    {
        if (!graph.Nodes.Any(node => node.Kind.Value is "PointSetCurveSample" or "PointSetCurveFollow")) return graph;
        var nodes = graph.Nodes.ToList();
        var edges = graph.Connections.ToList();
        foreach (var node in graph.Nodes)
        {
            if (node.Kind.Value is not ("PointSetCurveSample" or "PointSetCurveFollow")) continue;
            nodes.Remove(node);
            var builder = new Builder(node, nodes, edges);
            if (node.Kind.Value == "PointSetCurveSample") builder.Sample();
            else builder.Follow();
        }
        return graph with { Nodes = nodes.ToArray(), Connections = edges.ToArray() };
    }

    private readonly record struct Value(Guid Node, string? Port);

    private sealed class Builder(GraphNodeSnapshot node, List<GraphNodeSnapshot> nodes, List<GraphConnectionSnapshot> edges)
    {
        private readonly List<GraphConnectionSnapshot> _incoming =
            edges.Where(edge => edge.TargetNodeId == node.Id).ToList();

        private string PointSet => node.Parameters?.FirstOrDefault(p => p.Id == "pointSet")?.Value is { ValueKind: JsonValueKind.String } value
            ? value.GetString() ?? "" : "";

        private double Number(string id, double fallback) =>
            node.Parameters?.FirstOrDefault(p => p.Id == id)?.Value is { ValueKind: JsonValueKind.Number } value ? value.GetDouble() : fallback;

        private string Text(string id, string fallback) =>
            node.Parameters?.FirstOrDefault(p => p.Id == id)?.Value is { ValueKind: JsonValueKind.String } value ? value.GetString() ?? fallback : fallback;

        private Guid Add(string kind, string role, params (string Id, string Type, object Value)[] values)
        {
            var definition = GraphNodeDefinition.Find(new GraphNodeKind(kind))!;
            var id = new Guid(SHA256.HashData(Encoding.UTF8.GetBytes($"LiberaFx.Cpu.Curve.v1:{node.Id:D}:{role}")).AsSpan(0, 16), true);
            nodes.Add(new GraphNodeSnapshot(id, definition.Kind, $"{node.Name}: {role}", node.X, node.Y, definition.PortType, definition.PortCategory,
                Parameters: values.Select(v => new NodeParameterSnapshot(v.Id, v.Type, JsonSerializer.SerializeToElement(v.Value))).ToArray()));
            return id;
        }

        private void SetNumber(Guid id, string parameter, double value)
        {
            var at = nodes.FindIndex(item => item.Id == id);
            nodes[at] = nodes[at] with { Parameters = [.. nodes[at].Parameters!, new NodeParameterSnapshot(parameter, "float", JsonSerializer.SerializeToElement(value))] };
        }

        private void Wire(Value source, Guid target, string? port) => edges.Add(new(source.Node, target, port, source.Port));

        private Value Op(string kind, string role, params (string Port, Value Source)[] inputs)
        {
            var id = Add(kind, role);
            foreach (var (port, source) in inputs) Wire(source, id, port);
            // A single output port is named; several (Break*) are picked with `with { Port = ... }`.
            return new(id, GraphNodeDefinition.Find(new GraphNodeKind(kind))!.OutputPorts is { Count: 1 } ports ? ports[0].Id : null);
        }

        // The edge into an input of the expanded node, removed from the graph; null when unconnected.
        private Value? Input(string port)
        {
            var edge = _incoming.SingleOrDefault(item => item.TargetPortId == port);
            if (edge is null) return null;
            edges.Remove(edge);
            return new(edge.SourceNodeId, edge.SourcePortId);
        }

        private Value Scalar(string port, double fallback) =>
            Input(port) ?? new(Add("Float", port, ("value", "float", Number(port, fallback))), null);

        // Every edge out of a port of the expanded node now leaves the given value.
        private void Output(string port, Value value)
        {
            for (var index = 0; index < edges.Count; index++)
                if (edges[index].SourceNodeId == node.Id && edges[index].SourcePortId == port)
                    edges[index] = edges[index] with { SourceNodeId = value.Node, SourcePortId = value.Port };
        }

        private bool Used(string port) => edges.Any(edge => edge.SourceNodeId == node.Id && edge.SourcePortId == port);

        private (Guid Sample, Guid Read) Curve(Value u)
        {
            var sample = Add("PointSetSample", "sample", ("pointSet", "string", PointSet), ("domain", "string", "curve"));
            if (Input("pointSet") is { } chosen) Wire(chosen, sample, "pointSet"); // #359: the shape comes by a wire
            Wire(u, sample, "index");
            // #116: which curve of a set of several.
            if (Input("curve") is { } wired) Wire(wired, sample, "curve");
            else if (Number("curve", 0) is not 0 and var number) SetNumber(sample, "curve", number);
            var read = Add("PointSetRead", "read");
            edges.Add(new(sample, read, "location", "location"));
            return (sample, read);
        }

        private Value Scaled(Value vector, Value factor, string role) =>
            Op("MultiplyVector3", role, ("a", vector), ("b", Op("ScalarToVector3", role + "-splat", ("a", factor))));

        public void Sample()
        {
            var (sample, read) = Curve(Input("u") ?? new(Add("Float", "u", ("value", "float", Number("u", 0))), null));
            Output("location", new(sample, "location"));
            Output("position", new(read, "Position"));
            Output("normal", new(read, "Normal"));
            Output("binormal", new(read, "Binormal"));
            Output("scale", new(read, "Scale"));
            var tangent = Op("Vector4ToVector3", "tangent", ("a", new(read, "Tangent")));
            Output("tangent", tangent);
            if (Used("length") || Used("roll"))
            {
                var uv1 = Op("BreakVector2", "uv1", ("a", new(read, "UV1")));
                Output("length", uv1 with { Port = "x" });
                Output("roll", uv1 with { Port = "y" });
            }
            if (!Used("matrix")) return;
            var scale = Op("BreakVector3", "scale", ("a", new(read, "Scale")));
            var axes = new[]
            {
                Op("BreakVector3", "x-axis", ("a", Scaled(new(read, "Normal"), scale with { Port = "x" }, "x"))),
                Op("BreakVector3", "y-axis", ("a", Scaled(new(read, "Binormal"), scale with { Port = "y" }, "y"))),
                Op("BreakVector3", "z-axis", ("a", Scaled(tangent, scale with { Port = "z" }, "z"))),
                Op("BreakVector3", "origin", ("a", new(read, "Position")))
            };
            var compose = Add("MatrixCompose", "matrix");
            string[] lanes = ["x", "y", "z"];
            for (var row = 0; row < 3; row++)
            {
                var vector = Add("ComposeVector4", $"row{row}");
                string[] channels = ["r", "g", "b", "a"];
                for (var column = 0; column < 4; column++) Wire(axes[column] with { Port = lanes[row] }, vector, channels[column]);
                edges.Add(new(vector, compose, $"row{row}", "value"));
            }
            Output("matrix", new(compose, "value"));
        }

        public void Follow()
        {
            var end = Text("end", "loop");
            if (end is not ("loop" or "clamp" or "kill"))
                throw new InvalidDataException($"'{node.Name}' has an unknown end '{end}': use Loop, Clamp or Kill.");
            var age = Input("age") ?? new(Add("CpuParticleAge", "age"), "value");
            var start = Scalar("start", 0);
            if (Input("location") is { } location)
            {
                // Continue from where the particle was placed: the Location's global u (UV0.x).
                var read = Add("PointSetRead", "start-read");
                Wire(location, read, "location");
                start = Op("Add", "start-u", ("a", start), ("b", Op("BreakVector2", "start-uv0", ("a", new(read, "UV0"))) with { Port = "x" }));
            }
            var raw = Op("Add", "u-raw", ("a", start), ("b", Op("Multiply", "travel", ("a", Scalar("speed", .25)), ("b", age))));
            var u = Op(end == "loop" ? "Fraction" : "Saturate", "u", ("a", raw));
            var (_, curve) = Curve(u);
            var theta = Op("DegToRad", "theta", ("a", Op("Add", "angle", ("a", Scalar("phase", 0)),
                ("b", Op("Multiply", "turn", ("a", Scalar("angularSpeed", 360)), ("b", age))))));
            var radius = Scalar("radius", 0);
            var scale = Op("BreakVector3", "scale", ("a", new(curve, "Scale")));
            var across = Op("Multiply", "cos-r", ("a", Op("Cos", "cos", ("a", theta))), ("b", radius));
            var up = Op("Multiply", "sin-r", ("a", Op("Sin", "sin", ("a", theta))), ("b", radius));
            var offset = Op("AddVector3", "offset",
                ("a", Scaled(new(curve, "Normal"), Op("Multiply", "cos-x", ("a", across), ("b", scale with { Port = "x" })), "normal")),
                ("b", Scaled(new(curve, "Binormal"), Op("Multiply", "sin-y", ("a", up), ("b", scale with { Port = "y" })), "binormal")));
            var local = Op("AddVector3", "local", ("a", new(curve, "Position")), ("b", offset));
            var matrix = Input("matrix") ?? new(Add("CpuParticleEmitterInput", "emitter"), "matrix");
            var world = Op("TransformPoint", "world", ("matrix", matrix), ("point", local)) with { Port = "value" };
            var set = Add("CpuParticleSetPosition", "set-position");
            Wire(world, set, "value");
            var last = set;
            if (end == "kill")
            {
                // Life 0 once u leaves [0, 1]: alive = 1 - min(1, ceil(|raw - saturate(raw)|)).
                var outside = Op("Min", "outside", ("a", Op("Ceil", "ceil", ("a", Op("Abs", "past", ("a", Op("Subtract", "beyond",
                    ("a", raw), ("b", u))))))), ("b", new(Add("Float", "one", ("value", "float", 1d)), null)));
                var alive = Op("Subtract", "alive", ("a", new(Add("Float", "one-alive", ("value", "float", 1d)), null)), ("b", outside));
                var life = Add("CpuParticleSetLife", "kill");
                Wire(Op("Multiply", "life", ("a", new(Add("CpuParticleLife", "life-in"), "value")), ("b", alive)), life, "value");
                edges.Add(new(set, life, "signal", "then"));
                last = life;
            }
            foreach (var edge in _incoming.Where(item => item.TargetPortId == "signal"))
                edges[edges.IndexOf(edge)] = edge with { TargetNodeId = set };
            for (var index = 0; index < edges.Count; index++)
                if (edges[index].SourceNodeId == node.Id && edges[index].SourcePortId == "then")
                    edges[index] = edges[index] with { SourceNodeId = last };
        }
    }
}
