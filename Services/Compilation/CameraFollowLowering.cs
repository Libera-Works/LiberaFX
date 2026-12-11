using LiberaFx.Models.Graph;
using Source = LiberaFx.Services.Compilation.CameraLoweringBuilder.Source;

namespace LiberaFx.Services.Compilation;

/// <summary>
/// Camera Anchor (#128, docs/design/camera-views.md "Rain and snow"): a matrix that follows a camera, lowered into
/// ordinary nodes before compilation. Follow = Position (world axes), Position and yaw (turns around world up toward the
/// flattened view direction; no pitch or roll) or Full rotation. Offset is in the anchor's axes. Unconnected Camera
/// Matrix = identity. Lower also lowers Owner Discontinuity (OwnerDiscontinuityLowering), so callers run one pass.
/// </summary>
public static class CameraFollowLowering
{
    public const string AnchorKind = "CameraAnchor";
    /// <summary>Follow (enum CameraAnchorFollow).</summary>
    public const int FollowPosition = 0, FollowYaw = 1, FollowFull = 2;
    private const double Epsilon = 1e-4;

    // GPU Particles reading discontinuity uniforms get Owner Discontinuity on their unconnected inputs first (#128).
    public static GraphSnapshot Lower(GraphSnapshot graph) =>
        OwnerDiscontinuityLowering.Lower(GpuDiscontinuityLowering.WirePorts(LowerAnchors(graph)));

    private static GraphSnapshot LowerAnchors(GraphSnapshot graph)
    {
        if (!Needs(graph)) return graph;
        var nodes = graph.Nodes.Select(node =>
            node.ChildGraph is { } child && !CpuParticleSchema.IsStage(node.Kind) ? node with { ChildGraph = LowerAnchors(child) } : node).ToList();
        var edges = graph.Connections.ToList();
        foreach (var anchor in nodes.Where(node => node.Kind.Value == AnchorKind).ToArray())
        {
            nodes.Remove(anchor);
            LowerAnchor(anchor, nodes, edges);
        }
        return graph with { Nodes = nodes.ToArray(), Connections = edges.ToArray() };
    }

    private static bool Needs(GraphSnapshot graph) => graph.Nodes.Any(node => node.Kind.Value == AnchorKind ||
        node.ChildGraph is { } child && !CpuParticleSchema.IsStage(node.Kind) && Needs(child));

    // ---- Camera Anchor ----------------------------------------------------------------------------------------------

    private static void LowerAnchor(GraphNodeSnapshot node, List<GraphNodeSnapshot> nodes, List<GraphConnectionSnapshot> edges)
    {
        var b = new CameraLoweringBuilder("CameraAnchor", node, nodes, edges);
        var follow = (int)Math.Round(CameraLoweringBuilder.Number(node, "rotation"));
        if (follow is < FollowPosition or > FollowFull)
            throw new InvalidDataException($"Camera Anchor '{node.Name}' has an unknown Follow value {follow}.");
        var offset = CameraLoweringBuilder.Vector(node, "offset", [0, 0, 0]);
        var incoming = edges.FirstOrDefault(edge => edge.TargetNodeId == node.Id && edge.TargetPortId == "camera");
        var camera = incoming is not null ? new Source(incoming.SourceNodeId, incoming.SourcePortId)
            : new Source(b.Node("MatrixCompose", "identity"), "value");
        var axes = b.Node("MatrixAxes", "cameraAxes");
        b.Wire(camera, axes, "matrix");
        Source right, up, forward;
        switch (follow)
        {
            case FollowPosition:
                (right, up, forward) = (b.Vector3("right", [1, 0, 0]), b.Vector3("up", [0, 1, 0]), b.Vector3("forward", [0, 0, 1]));
                break;
            case FollowYaw:
            {
                // Forward flattened onto the ground; looking straight down, the camera's Up (the top of the screen)
                // flattened instead; both degenerate (no camera): +Z.
                var flat = b.Vector3("flat", [1, 0, 1]);
                var flatForward = b.Op("MultiplyVector3", "flatForward", ("a", new Source(axes, "zAxis")), ("b", flat));
                var flatUp = b.Op("MultiplyVector3", "flatUp", ("a", new Source(axes, "yAxis")), ("b", flat));
                Source Valid(string role, Source vector) => b.Op("Step", role,
                    ("a", b.Op("LengthVector3", role + "Length", ("a", vector))), ("b", b.Float(role + "Epsilon", Epsilon)));
                var heading = b.Op("LerpVector3", "heading", ("a", flatUp), ("b", flatForward), ("c", Valid("forwardValid", flatForward)));
                var safe = b.Op("LerpVector3", "safeHeading", ("a", b.Vector3("fallback", [0, 0, 1])), ("b", heading),
                    ("c", Valid("headingValid", heading)));
                forward = b.Op("NormalizeVector3", "forward", ("a", safe));
                up = b.Vector3("up", [0, 1, 0]);
                right = b.Op("CrossVector3", "right", ("a", up), ("b", forward));
                break;
            }
            default:
                (right, up, forward) = (new Source(axes, "xAxis"), new Source(axes, "yAxis"), new Source(axes, "zAxis"));
                break;
        }
        // Position = camera position + Right * x + Up * y + Forward * z (Offset in the anchor's axes).
        Source Scaled(string role, Source axis, double amount) => b.Op("MultiplyVector3", role,
            ("a", axis), ("b", b.Vector3(role + "Amount", [amount, amount, amount])));
        var position = b.Op("AddVector3", "position", ("a", new Source(axes, "translation")),
            ("b", b.Op("AddVector3", "offset", ("a", Scaled("offsetX", right, offset[0])),
                ("b", b.Op("AddVector3", "offsetYZ", ("a", Scaled("offsetY", up, offset[1])), ("b", Scaled("offsetZ", forward, offset[2])))))));
        // Rows of a column-vector matrix: row r = (Right[r], Up[r], Forward[r], Position[r]).
        var lanes = new[] { ("right", right), ("up", up), ("forward", forward), ("position", position) }
            .Select(item => b.Op("BreakVector3", item.Item1 + "Lanes", ("a", item.Item2))).ToArray();
        var compose = b.Node("MatrixCompose", "matrix");
        for (var row = 0; row < 3; row++)
        {
            var vector = b.Node("ComposeVector4", "row" + row);
            string[] targets = ["r", "g", "b", "a"];
            for (var column = 0; column < 4; column++)
                b.Wire(lanes[column] with { Port = "xyz"[row].ToString() }, vector, targets[column]);
            b.Wire(new(vector, CameraLoweringBuilder.OutputPort("ComposeVector4")), compose, "row" + row);
        }
        CameraLoweringBuilder.Redirect(node, new Dictionary<string, Source>(StringComparer.Ordinal)
            { ["matrix"] = new(compose, "value") }, edges);
    }
}
