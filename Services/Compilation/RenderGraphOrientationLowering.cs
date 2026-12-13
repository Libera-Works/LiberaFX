using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using LiberaFx.Models.Graph;

namespace LiberaFx.Services.Compilation;

/// <summary>
/// Facing and orientation nodes of a Render Graph (#127, docs/design/camera-views.md "Facing and orientation").
/// They lower into ordinary vector math before the Render Graph compiles, so the CPU VM and the GPU register
/// compiler draw them the same way and engines need nothing new:
/// <list type="bullet">
/// <item><b>Facing</b> (Camera / Velocity / Axis): a sprite's Right and Up from the drawing Render View. Camera
/// takes the view's Right and Up. Velocity and Axis keep Up along the direction and turn Right toward the viewer
/// (the camera position under a perspective view, -Forward under an orthographic one); a zero direction, or one
/// that points at the viewer, falls back to the camera axes.</item>
/// <item><b>Roll Axes</b>: rolls Right and Up by an angle in radians (Right turns toward Up), as Rotation does.</item>
/// <item><b>Ribbon Facing</b> (#128, Camera / Target / Axis): a ribbon's surface Normal, the direction projected
/// onto the plane perpendicular to the strip's Tangent (Render Particle Tangent of a ribbon point).</item>
/// <item><b>Orient Axes</b>: a model's X, Y and Z axes = Matrix x Orientation (the quaternion rotates the unit
/// axes, then the matrix columns carry them into the world; unconnected Matrix = identity).</item>
/// </list>
/// Unconnected Position and Velocity read the particle; nothing is implicit beyond that.
/// </summary>
public static class RenderGraphOrientationLowering
{
    public const string FacingKind = "RenderFacing";
    public const string RollAxesKind = "RenderRollAxes";
    public const string OrientAxesKind = "RenderOrientAxes";
    public const string RibbonFacingKind = "RenderRibbonFacing";
    /// <summary>Facing modes (enum RenderFacingMode).</summary>
    public const int Camera = 0, Velocity = 1, Axis = 2, Target = 3;
    /// <summary>Ribbon Facing modes (enum RibbonFacingMode, #128).</summary>
    public const int RibbonCamera = 0, RibbonTarget = 1, RibbonAxis = 2;
    private const double Epsilon = 1e-6;

    public static bool IsNode(GraphNodeKind kind) => kind.Value is FacingKind or RollAxesKind or OrientAxesKind or RibbonFacingKind;

    public static GraphSnapshot Lower(GraphSnapshot graph)
    {
        var lowered = graph.Nodes.Where(node => IsNode(node.Kind)).ToArray();
        if (lowered.Length == 0) return graph;
        var nodes = graph.Nodes.Where(node => !IsNode(node.Kind)).ToList();
        var edges = graph.Connections.ToList();
        foreach (var node in lowered)
        {
            var b = new Builder(node, nodes, edges);
            var incoming = edges.Where(edge => edge.TargetNodeId == node.Id).ToArray();
            Source? Input(string port) =>
                incoming.FirstOrDefault(edge => edge.TargetPortId == port) is { } edge ? new Source(edge.SourceNodeId, edge.SourcePortId) : null;
            var outputs = node.Kind.Value switch
            {
                FacingKind => LowerFacing(node, b, Input),
                RollAxesKind => LowerRoll(node, b, Input),
                RibbonFacingKind => LowerRibbonFacing(node, b, Input),
                _ => LowerOrient(node, b, Input)
            };
            edges.RemoveAll(edge => edge.TargetNodeId == node.Id);
            for (var index = 0; index < edges.Count; index++)
            {
                var edge = edges[index];
                if (edge.SourceNodeId != node.Id) continue;
                var output = outputs[edge.SourcePortId ?? outputs.Keys.First()];
                edges[index] = edge with { SourceNodeId = output.Node, SourcePortId = output.Port };
            }
        }
        return graph with { Nodes = nodes.ToArray(), Connections = edges.ToArray() };
    }

    private readonly record struct Source(Guid Node, string? Port);

    private static Dictionary<string, Source> LowerFacing(GraphNodeSnapshot node, Builder b, Func<string, Source?> input)
    {
        var view = b.Node(RenderGraphSchema.ViewKind, "view");
        var axes = b.Node("MatrixAxes", "viewAxes");
        b.Wire(new(view, "matrix"), axes, "matrix");
        var cameraRight = new Source(axes, "xAxis");
        var cameraUp = new Source(axes, "yAxis");
        var mode = (int)Math.Round(Number(node, "mode"));
        if (mode == Camera) return new(StringComparer.Ordinal) { ["right"] = cameraRight, ["up"] = cameraUp };
        Source Particle(string port)
        {
            var particle = b.Node(RenderGraphSchema.ParticleKind, "particle");
            return new(particle, port);
        }
        var position = input("position") ?? Particle("position");
        if (mode == Target) return LowerFacingTarget(node, b, input, position, cameraRight, cameraUp);
        var direction = mode == Velocity
            ? input("velocity") ?? Particle("velocity")
            : input("axis") ?? b.Vector3("axis", Vector(node, "axis", [0, 1, 0]));
        var up = b.Op("NormalizeVector3", "up", ("a", direction));
        // The direction from the viewer to the particle: perspective = position - camera, orthographic = Forward.
        var toParticle = b.Op("NormalizeVector3", "toParticle",
            ("a", b.Op("SubtractVector3", "offset", ("a", position), ("b", new Source(axes, "translation")))));
        var projection = b.Op("BreakVector4", "projection", ("a", new Source(view, "projection")));
        var orthographic = b.Op("Saturate", "orthographic", ("a", projection with { Port = "x" }));
        var viewing = b.Op("NormalizeVector3", "viewing", ("a", b.Op("LerpVector3", "viewingMix",
            ("a", toParticle), ("b", new Source(axes, "zAxis")), ("c", orthographic))));
        var side = b.Op("CrossVector3", "side", ("a", up), ("b", viewing));
        var valid = b.Op("Step", "valid", ("a", b.Op("LengthVector3", "sideLength", ("a", side))), ("b", b.Float("epsilon", Epsilon)));
        var right = b.Op("LerpVector3", "right", ("a", cameraRight), ("b", b.Op("NormalizeVector3", "sideUnit", ("a", side))), ("c", valid));
        var upOut = b.Op("LerpVector3", "upOut", ("a", cameraUp), ("b", up), ("c", valid));
        return new(StringComparer.Ordinal) { ["right"] = right, ["up"] = upOut };
    }

    // #128 Target: the sprite faces the target as if a camera stood there looking at the particle. Forward = particle -
    // target; Right = worldUp x Forward; Up = Forward x Right (X right, Y up, Z forward). A target straight above or
    // below the particle, or at it, has no Right: the camera axes are used there.
    private static Dictionary<string, Source> LowerFacingTarget(GraphNodeSnapshot node, Builder b, Func<string, Source?> input,
        Source position, Source cameraRight, Source cameraUp)
    {
        var target = input("target") ?? b.Vector3("targetValue", Vector(node, "target", [0, 0, 0]));
        var forward = b.Op("NormalizeVector3", "lookForward", ("a", b.Op("SubtractVector3", "lookOffset", ("a", position), ("b", target))));
        var side = b.Op("CrossVector3", "lookSide", ("a", b.Vector3("worldUp", [0, 1, 0])), ("b", forward));
        var valid = b.Op("Step", "lookValid", ("a", b.Op("LengthVector3", "lookSideLength", ("a", side))), ("b", b.Float("lookEpsilon", Epsilon)));
        var right = b.Op("NormalizeVector3", "lookRight", ("a", side));
        var up = b.Op("CrossVector3", "lookUp", ("a", forward), ("b", right));
        return new(StringComparer.Ordinal)
        {
            ["right"] = b.Op("LerpVector3", "right", ("a", cameraRight), ("b", right), ("c", valid)),
            ["up"] = b.Op("LerpVector3", "upOut", ("a", cameraUp), ("b", up), ("c", valid))
        };
    }

    // #128 Ribbon Facing: the direction toward the Camera / Target / along a fixed Axis, projected onto the plane
    // perpendicular to the strip's Tangent, is the ribbon's surface Normal (side = Tangent x Normal in the ribbon
    // generator). Degenerate cases stay with the generator, which sees the whole strip: a direction parallel to the
    // Tangent is passed on unprojected (no side of its own: the point keeps the previous point's side), and a zero
    // direction gives a zero Normal (the Ribbon renderer's own facing). Twist turns the Normal around the Tangent.
    private static Dictionary<string, Source> LowerRibbonFacing(GraphNodeSnapshot node, Builder b, Func<string, Source?> input)
    {
        Source Particle(string port) => new(b.Node(RenderGraphSchema.ParticleKind, "particle"), port);
        var position = input("position") ?? Particle("position");
        var tangent = b.Op("NormalizeVector3", "tangent", ("a", input("tangent") ?? Particle("tangent")));
        var mode = (int)Math.Round(Number(node, "mode"));
        Source direction;
        if (mode == RibbonCamera)
        {
            var view = b.Node(RenderGraphSchema.ViewKind, "view");
            var axes = b.Node("MatrixAxes", "viewAxes");
            b.Wire(new(view, "matrix"), axes, "matrix");
            // Perspective: toward the camera position; orthographic: toward the viewer (-Forward).
            var toCamera = b.Op("NormalizeVector3", "toCamera",
                ("a", b.Op("SubtractVector3", "cameraOffset", ("a", new Source(axes, "translation")), ("b", position))));
            var back = b.Op("MultiplyVector3", "viewBack", ("a", new Source(axes, "zAxis")), ("b", b.Vector3("minusOne", [-1, -1, -1])));
            var projection = b.Op("BreakVector4", "projection", ("a", new Source(view, "projection")));
            var orthographic = b.Op("Saturate", "orthographic", ("a", projection with { Port = "x" }));
            direction = b.Op("LerpVector3", "toViewer", ("a", toCamera), ("b", back), ("c", orthographic));
        }
        else if (mode == RibbonTarget)
        {
            var target = input("target") ?? b.Vector3("targetValue", Vector(node, "target", [0, 0, 0]));
            direction = b.Op("SubtractVector3", "toTarget", ("a", target), ("b", position));
        }
        else direction = input("axis") ?? b.Vector3("axisValue", Vector(node, "axis", [0, 1, 0]));
        var along = b.Op("ScalarToVector3", "alongVector", ("a", b.Op("DotVector3", "along", ("a", direction), ("b", tangent))));
        var perpendicular = b.Op("SubtractVector3", "perpendicular",
            ("a", direction), ("b", b.Op("MultiplyVector3", "tangentPart", ("a", tangent), ("b", along))));
        var valid = b.Op("Step", "projected", ("a", b.Op("LengthVector3", "perpendicularLength", ("a", perpendicular))),
            ("b", b.Float("epsilon", Epsilon)));
        var normal = b.Op("LerpVector3", "facingNormal", ("a", b.Op("NormalizeVector3", "directionUnit", ("a", direction))),
            ("b", b.Op("NormalizeVector3", "perpendicularUnit", ("a", perpendicular))), ("c", valid));
        var twist = input("twist");
        var twistValue = Number(node, "twist");
        if (twist is not null || twistValue != 0)
        {
            // Rodrigues around the unit Tangent (the Normal is perpendicular to it): n cos a + (t x n) sin a.
            var angle = twist ?? b.Float("twistValue", twistValue);
            var cos = b.Op("ScalarToVector3", "twistCos", ("a", b.Op("Cos", "twistCosScalar", ("a", angle))));
            var sin = b.Op("ScalarToVector3", "twistSin", ("a", b.Op("Sin", "twistSinScalar", ("a", angle))));
            normal = b.Op("AddVector3", "twisted", ("a", b.Op("MultiplyVector3", "normalCos", ("a", normal), ("b", cos))),
                ("b", b.Op("MultiplyVector3", "sideSin", ("a", b.Op("CrossVector3", "twistSide", ("a", tangent), ("b", normal))), ("b", sin))));
        }
        var side = b.Op("NormalizeVector3", "side", ("a", b.Op("CrossVector3", "sideRaw", ("a", tangent), ("b", normal))));
        return new(StringComparer.Ordinal) { ["normal"] = normal, ["side"] = side };
    }

    // Right' = cos a Right + sin a Up, Up' = cos a Up - sin a Right.
    private static Dictionary<string, Source> LowerRoll(GraphNodeSnapshot node, Builder b, Func<string, Source?> input)
    {
        var right = input("right") ?? b.Vector3("rightValue", Vector(node, "right", [1, 0, 0]));
        var up = input("up") ?? b.Vector3("upValue", Vector(node, "up", [0, 1, 0]));
        var angle = input("angle") ?? b.Float("angleValue", Number(node, "angle"));
        var cos = b.Op("ScalarToVector3", "cosVector", ("a", b.Op("Cos", "cos", ("a", angle))));
        var sin = b.Op("ScalarToVector3", "sinVector", ("a", b.Op("Sin", "sin", ("a", angle))));
        var rolledRight = b.Op("AddVector3", "right", ("a", b.Op("MultiplyVector3", "rightCos", ("a", right), ("b", cos))),
            ("b", b.Op("MultiplyVector3", "upSin", ("a", up), ("b", sin))));
        var rolledUp = b.Op("SubtractVector3", "up", ("a", b.Op("MultiplyVector3", "upCos", ("a", up), ("b", cos))),
            ("b", b.Op("MultiplyVector3", "rightSin", ("a", right), ("b", sin))));
        return new(StringComparer.Ordinal) { ["right"] = rolledRight, ["up"] = rolledUp };
    }

    // Each unit axis v is rotated by the normalized quaternion (u, w): v + 2w (u x v) + 2 u x (u x v); a connected
    // Matrix then maps it through its axis columns (Draw Matrix x Orientation).
    private static Dictionary<string, Source> LowerOrient(GraphNodeSnapshot node, Builder b, Func<string, Source?> input)
    {
        var orientation = input("orientation") ?? b.Vector4("orientationValue", Vector(node, "orientation", [0, 0, 0, 1]));
        var unit = b.Op("NormalizeVector4", "unit", ("a", orientation));
        var q = b.Op("BreakVector4", "q", ("a", unit));
        var u = b.Op("Vector4ToVector3", "u", ("a", unit));
        var twoW = b.Op("ScalarToVector3", "twoW", ("a", b.Op("Multiply", "twoWScalar", ("a", q with { Port = "w" }), ("b", b.Float("two", 2)))));
        var two = b.Vector3("twoVector", [2, 2, 2]);
        Source Rotate(string axis, double[] unit)
        {
            var v = b.Vector3(axis + "Unit", unit);
            var first = b.Op("CrossVector3", axis + "Cross", ("a", u), ("b", v));
            var second = b.Op("CrossVector3", axis + "Cross2", ("a", u), ("b", first));
            return b.Op("AddVector3", axis + "Rotated", ("a", b.Op("AddVector3", axis + "Twist", ("a", v),
                    ("b", b.Op("MultiplyVector3", axis + "Scaled", ("a", first), ("b", twoW))))),
                ("b", b.Op("MultiplyVector3", axis + "Second", ("a", second), ("b", two))));
        }
        var local = new[] { Rotate("x", [1, 0, 0]), Rotate("y", [0, 1, 0]), Rotate("z", [0, 0, 1]) };
        string[] ports = ["xAxis", "yAxis", "zAxis"];
        if (input("matrix") is not { } matrix)
            return new(StringComparer.Ordinal) { [ports[0]] = local[0], [ports[1]] = local[1], [ports[2]] = local[2] };
        var columns = b.Node("MatrixAxes", "matrixAxes");
        b.Wire(matrix, columns, "matrix");
        var result = new Dictionary<string, Source>(StringComparer.Ordinal);
        for (var axis = 0; axis < 3; axis++)
        {
            var lanes = b.Op("BreakVector3", ports[axis] + "Lanes", ("a", local[axis]));
            Source Term(int lane) => b.Op("MultiplyVector3", $"{ports[axis]}Term{lane}",
                ("a", new Source(columns, ports[lane])),
                ("b", b.Op("ScalarToVector3", $"{ports[axis]}Lane{lane}", ("a", lanes with { Port = "xyz"[lane].ToString() }))));
            result[ports[axis]] = b.Op("AddVector3", ports[axis] + "World",
                ("a", b.Op("AddVector3", ports[axis] + "WorldXY", ("a", Term(0)), ("b", Term(1)))), ("b", Term(2)));
        }
        return result;
    }

    private static double Number(GraphNodeSnapshot node, string id)
    {
        var value = CpuParticleCompilation.Parameter(node, id);
        var number = value.ValueKind == JsonValueKind.Number ? value.GetDouble() : 0;
        if (!double.IsFinite(number)) throw new InvalidDataException($"'{node.Name}': '{id}' must be finite.");
        return number;
    }

    private static double[] Vector(GraphNodeSnapshot node, string id, double[] fallback)
    {
        var value = node.Parameters?.FirstOrDefault(parameter => parameter.Id == id)?.Value
            ?? GraphNodeDefinition.Find(node.Kind)?.Parameters.FirstOrDefault(parameter => parameter.Id == id)?.DefaultValue;
        if (value is not { ValueKind: JsonValueKind.Array } array) return fallback;
        var numbers = array.EnumerateArray().Select(item => item.GetDouble()).ToArray();
        if (numbers.Length != fallback.Length || numbers.Any(number => !double.IsFinite(number)))
            throw new InvalidDataException($"'{node.Name}': '{id}' must be {fallback.Length} finite numbers.");
        return numbers;
    }

    /// <summary>Adds lowered nodes beside one authored node; ids derive from the authored node and a role.</summary>
    private sealed class Builder(GraphNodeSnapshot near, List<GraphNodeSnapshot> nodes, List<GraphConnectionSnapshot> edges)
    {
        private Guid Id(string role) =>
            new(SHA256.HashData(Encoding.UTF8.GetBytes($"LiberaFx.Render.Orientation.v1:{near.Id:D}:{role}")).AsSpan(0, 16), true);

        public Guid Node(string kind, string role, params (string Id, string Type, object Value)[] parameters)
        {
            var id = Id(role);
            if (nodes.Any(node => node.Id == id)) return id;
            var definition = GraphNodeDefinition.Find(new GraphNodeKind(kind))
                ?? throw new InvalidOperationException($"Missing node definition {kind}.");
            nodes.Add(new GraphNodeSnapshot(id, definition.Kind, definition.Name, near.X, near.Y, definition.PortType, definition.PortCategory,
                Parameters: parameters.Length == 0 ? null : parameters.Select(parameter =>
                    new NodeParameterSnapshot(parameter.Id, parameter.Type, JsonSerializer.SerializeToElement(parameter.Value))).ToArray()));
            return id;
        }

        private static string? OutputPort(string kind) => GraphNodeDefinition.Find(new GraphNodeKind(kind))?.OutputPorts?.FirstOrDefault()?.Id;

        public void Wire(Source source, Guid target, string port) => edges.Add(new(source.Node, target, port, source.Port));

        public Source Op(string kind, string role, params (string Port, Source Value)[] inputs)
        {
            var id = Node(kind, role);
            if (!edges.Any(edge => edge.TargetNodeId == id))
                foreach (var (port, value) in inputs) Wire(value, id, port);
            return new(id, OutputPort(kind));
        }

        public Source Float(string role, double value) => new(Node("Float", role, ("value", "float", value)), OutputPort("Float"));
        public Source Vector3(string role, double[] value) => new(Node("FloatX3", role, ("value", "vector3", value)), OutputPort("FloatX3"));
        public Source Vector4(string role, double[] value) => new(Node("FloatX4", role, ("value", "vector4", value)), OutputPort("FloatX4"));
    }
}
