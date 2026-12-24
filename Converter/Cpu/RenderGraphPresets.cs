using System.Text.Json;
using LiberaFx.Models.Graph;

namespace LiberaFx.Converter.Cpu;

/// <summary>An orientation preset of a renderer's Render Graph (#128): a name and the label key the editor shows.</summary>
public sealed record RenderGraphPreset(string Id, string Name, string DisplayNameKey);

/// <summary>
/// Orientation presets for Render Graphs (#128, docs/site/render-graph.md "Orientation presets"). A preset builds
/// ordinary nodes (Facing, Roll Axes, Orient Axes, Ribbon Facing and vector math) and wires them to the renderer's
/// orientation pins of Render Output: Right and Up of a sprite, X / Y / Z Axis of a model, Normal of a ribbon. The
/// other pins and nodes stay as they are; nodes that fed only the replaced pins are removed. Nothing is hidden: the
/// result is an ordinary graph the user edits like any other.
/// </summary>
public static class RenderGraphPresets
{
    public const string CameraBillboard = "cameraBillboard";
    public const string ParticleFacing = "particleFacing";
    public const string TargetLookAt = "targetLookAt";
    public const string DrawMatrixOrientation = "drawMatrixOrientation";
    public const string FaceCamera = "faceCamera";
    public const string FaceTarget = "faceTarget";
    public const string AlongGround = "alongGround";
    public const string DrawFacing = "drawFacing";
    public const string StretchBySpeed = "stretchBySpeed";

    /// <summary>Stretch by Speed (#170): the sprite grows along its velocity by this many metres per m/s.</summary>
    public const double DefaultStretchPerSpeed = .05;

    /// <summary>The orientation pins a renderer contract has: sprite, model or ribbon (null: none).</summary>
    public enum Shape { Sprite, Model, Ribbon }

    private static readonly RenderGraphPreset[] Sprite =
    [
        new(CameraBillboard, "Camera Billboard", "RenderGraph.Preset.CameraBillboard"),
        new(ParticleFacing, "Particle Facing", "RenderGraph.Preset.ParticleFacing"),
        new(StretchBySpeed, "Stretch by Speed", "RenderGraph.Preset.StretchBySpeed"),
        new(TargetLookAt, "Target LookAt", "RenderGraph.Preset.TargetLookAt")
    ];
    private static readonly RenderGraphPreset[] Model =
    [
        new(DrawMatrixOrientation, "Draw Matrix x Orientation", "RenderGraph.Preset.DrawMatrixOrientation"),
        new(TargetLookAt, "Target LookAt", "RenderGraph.Preset.TargetLookAt")
    ];
    private static readonly RenderGraphPreset[] Ribbon =
    [
        new(FaceCamera, "Face Camera", "RenderGraph.Preset.FaceCamera"),
        new(FaceTarget, "Face Target", "RenderGraph.Preset.FaceTarget"),
        new(AlongGround, "Along Ground", "RenderGraph.Preset.AlongGround"),
        new(DrawFacing, "Renderer facing", "RenderGraph.Preset.DrawFacing")
    ];

    /// <summary>Default target of Target presets: 1 m above the effect origin.</summary>
    public static readonly double[] DefaultTarget = [0, 1, 0];

    public static Shape? ShapeOf(GraphNodeKind rendererKind)
    {
        var definition = GraphNodeDefinition.Find(rendererKind);
        if (definition?.RenderGraph is not { } contract) return null;
        if (contract.Find("right") is { PortType: "FloatX3" } && contract.Find("up") is { PortType: "FloatX3" }) return Shape.Sprite;
        if (contract.Find("xAxis") is not null && contract.Find("yAxis") is not null && contract.Find("zAxis") is not null) return Shape.Model;
        if (contract.Strip && contract.Find("normal") is { PortType: "FloatX3" }) return Shape.Ribbon;
        return null;
    }

    /// <summary>The orientation pins of Render Output for a shape.</summary>
    public static IReadOnlyList<string> Slots(Shape shape) => shape switch
    {
        Shape.Sprite => ["right", "up"],
        Shape.Model => ["xAxis", "yAxis", "zAxis"],
        _ => ["normal", "widthDirection"] // a wired Width Direction would win over the preset's Normal (#494)
    };

    /// <summary>The presets a renderer offers (empty when its contract has no orientation pins).</summary>
    public static IReadOnlyList<RenderGraphPreset> For(GraphNodeKind rendererKind) => ShapeOf(rendererKind) switch
    {
        Shape.Sprite => Sprite,
        Shape.Model => Model,
        Shape.Ribbon => Ribbon,
        _ => []
    };

    /// <summary>
    /// Rewires the orientation pins of <paramref name="graph"/> (null: the renderer's default graph) to the preset.
    /// <paramref name="target"/> sets the Target position of Target presets (default <see cref="DefaultTarget"/>).
    /// </summary>
    public static GraphSnapshot Apply(GraphNodeKind rendererKind, GraphSnapshot? graph, string presetId, double[]? target = null)
    {
        var shape = ShapeOf(rendererKind) ?? throw new InvalidDataException("This renderer has no orientation pins to preset.");
        if (!For(rendererKind).Any(preset => preset.Id == presetId))
            throw new ArgumentException($"Unknown orientation preset '{presetId}'. Presets: {string.Join(", ", For(rendererKind).Select(preset => preset.Id))}.");
        if (target is not null && (target.Length != 3 || target.Any(value => !double.IsFinite(value))))
            throw new ArgumentException("A preset target is three finite numbers.");
        graph ??= RenderGraphSchema.CreateDefault(rendererKind);
        var output = graph.Nodes.SingleOrDefault(node => node.Kind.Value == RenderGraphSchema.OutputKind)
            ?? throw new InvalidDataException("The Render Graph has no Render Output.");
        var slots = Slots(shape);
        var nodes = graph.Nodes.ToList();
        var edges = graph.Connections.ToList();
        // Stretch by Speed also drives Size, so its old source is replaced as well.
        IReadOnlyList<string> replaced = presetId == StretchBySpeed ? [.. slots, "size"] : slots;
        var removed = edges.Where(edge => edge.TargetNodeId == output.Id && replaced.Contains(edge.TargetPortId)).ToList();
        edges.RemoveAll(removed.Contains);
        RemoveOrphans(nodes, edges, removed.Select(edge => edge.SourceNodeId), output.Id);

        var x = output.X - 320;
        var y = output.Y - 240;
        GraphNodeSnapshot Add(string kind, double dx, double dy, params (string Id, object Value)[] values)
        {
            var node = Create(kind, x + dx, y + dy, values);
            nodes.Add(node);
            return node;
        }
        GraphNodeSnapshot Particle() => nodes.FirstOrDefault(node => node.Kind.Value == RenderGraphSchema.ParticleKind)
            ?? Add(RenderGraphSchema.ParticleKind, -300, 200);
        void Wire(GraphNodeSnapshot source, string? port, GraphNodeSnapshot targetNode, string targetPort) =>
            edges.Add(new(source.Id, targetNode.Id, targetPort, port));
        var point = target ?? DefaultTarget;
        // The single output of a math node, as the definition declares it (null for polymorphic math nodes).
        static string? Out(GraphNodeSnapshot node) => GraphNodeDefinition.Find(node.Kind)?.OutputPorts?.FirstOrDefault()?.Id;
        switch (presetId)
        {
            case CameraBillboard or ParticleFacing or StretchBySpeed or TargetLookAt when shape == Shape.Sprite:
            {
                var mode = presetId switch
                {
                    CameraBillboard => RenderGraphOrientationLowering.Camera,
                    ParticleFacing or StretchBySpeed => RenderGraphOrientationLowering.Velocity,
                    _ => RenderGraphOrientationLowering.Target
                };
                var facing = presetId == TargetLookAt
                    ? Add(RenderGraphOrientationLowering.FacingKind, -380, 0, ("mode", mode), ("target", point))
                    : Add(RenderGraphOrientationLowering.FacingKind, -380, 0, ("mode", mode));
                var roll = Add(RenderGraphOrientationLowering.RollAxesKind, 0, 0);
                Wire(facing, "right", roll, "right");
                Wire(facing, "up", roll, "up");
                Wire(Particle(), "rotation", roll, "angle");
                Wire(roll, "right", output, "right");
                Wire(roll, "up", output, "up");
                if (presetId == StretchBySpeed)
                {
                    // Size × (1, 1 + Speed × stretch): Up follows the velocity, so the sprite grows along it.
                    var speed = Add("LengthVector3", -380, 240);
                    Wire(Particle(), "velocity", speed, "a");
                    var stretch = Add("Multiply", -180, 240, ("b", DefaultStretchPerSpeed));
                    Wire(speed, Out(speed), stretch, "a");
                    var length = Add("Add", 0, 240, ("b", 1d));
                    Wire(stretch, Out(stretch), length, "a");
                    var scale = Add("ComposeVector4", 160, 240, ("r", 1d), ("b", 1d), ("a", 1d));
                    Wire(length, Out(length), scale, "g");
                    var scale2 = Add("Vector4ToVector2", 320, 240);
                    Wire(scale, Out(scale), scale2, "a");
                    var size = Add("MultiplyVector2", 480, 240);
                    Wire(Particle(), "size", size, "a");
                    Wire(scale2, Out(scale2), size, "b");
                    Wire(size, Out(size), output, "size");
                }
                break;
            }
            case DrawMatrixOrientation:
            {
                var context = nodes.FirstOrDefault(node => node.Kind.Value == RenderGraphSchema.ContextKind) ?? Add(RenderGraphSchema.ContextKind, -360, 160);
                var orient = Add(RenderGraphOrientationLowering.OrientAxesKind, 0, 0);
                Wire(context, "drawMatrix", orient, "matrix");
                Wire(Particle(), "orientation", orient, "orientation");
                foreach (var axis in slots) Wire(orient, axis, output, axis);
                break;
            }
            case TargetLookAt:
            {
                // A model looks at the target: Z toward it, Y up. Facing (Target) gives the Right and Up of a view
                // from the target, so X = -Right, Y = Up and Z = X x Y.
                var facing = Add(RenderGraphOrientationLowering.FacingKind, -380, 0,
                    ("mode", RenderGraphOrientationLowering.Target), ("target", point));
                var negate = Add("MultiplyVector3", 0, -80, ("b", new double[] { -1, -1, -1 }));
                var z = Add("CrossVector3", 0, 80);
                Wire(facing, "right", negate, "a");
                Wire(negate, Out(negate), output, "xAxis");
                Wire(facing, "up", output, "yAxis");
                Wire(negate, Out(negate), z, "a");
                Wire(facing, "up", z, "b");
                Wire(z, Out(z), output, "zAxis");
                break;
            }
            case FaceCamera or FaceTarget or AlongGround:
            {
                var facing = presetId switch
                {
                    FaceCamera => Add(RenderGraphOrientationLowering.RibbonFacingKind, 0, 0, ("mode", RenderGraphOrientationLowering.RibbonCamera)),
                    FaceTarget => Add(RenderGraphOrientationLowering.RibbonFacingKind, 0, 0,
                        ("mode", RenderGraphOrientationLowering.RibbonTarget), ("target", point)),
                    _ => Add(RenderGraphOrientationLowering.RibbonFacingKind, 0, 0,
                        ("mode", RenderGraphOrientationLowering.RibbonAxis), ("axis", new double[] { 0, 1, 0 }))
                };
                Wire(facing, "normal", output, "normal");
                break;
            }
            case DrawFacing:
                break; // Normal unconnected: every point uses the Ribbon renderer's Camera facing / Fixed up.
        }
        return graph with { Nodes = nodes.ToArray(), Connections = edges.ToArray() };
    }

    // Nodes that fed only the replaced pins (directly or through other such nodes) are removed with their inputs.
    private static void RemoveOrphans(List<GraphNodeSnapshot> nodes, List<GraphConnectionSnapshot> edges, IEnumerable<Guid> candidates, Guid output)
    {
        var queue = new Queue<Guid>(candidates);
        while (queue.Count > 0)
        {
            var id = queue.Dequeue();
            if (id == output || edges.Any(edge => edge.SourceNodeId == id) || nodes.FindIndex(node => node.Id == id) is var index && index < 0)
                continue;
            foreach (var edge in edges.Where(edge => edge.TargetNodeId == id).ToArray())
            {
                edges.Remove(edge);
                queue.Enqueue(edge.SourceNodeId);
            }
            nodes.RemoveAt(index);
        }
    }

    private static GraphNodeSnapshot Create(string kind, double x, double y, (string Id, object Value)[] values)
    {
        var definition = GraphNodeDefinition.Find(new GraphNodeKind(kind))
            ?? GraphNodeDefinition.All.Single(item => item.Namespace == "LiberaFx" && item.TypeName == kind);
        return new GraphNodeSnapshot(Guid.NewGuid(), definition.Kind, definition.Name, x, y, definition.PortType, definition.PortCategory,
            Parameters: values.Length == 0 ? null : values.Select(item =>
            {
                var parameter = definition.Parameters.Single(candidate => candidate.Id == item.Id);
                return new NodeParameterSnapshot(parameter.Id, parameter.Type, JsonSerializer.SerializeToElement(item.Value));
            }).ToArray());
    }
}
