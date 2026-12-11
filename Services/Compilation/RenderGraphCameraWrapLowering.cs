using LiberaFx.Models.Graph;
using Source = LiberaFx.Services.Compilation.CameraLoweringBuilder.Source;

namespace LiberaFx.Services.Compilation;

/// <summary>
/// Camera Wrap (#128, docs/design/camera-views.md "Rain and snow"): a Render Graph node that draws a particle inside a
/// box travelling with the drawing view. It lowers into vector math before the Render Graph compiles, so the CPU VM
/// and the GPU register compiler draw it alike and engines need nothing new:
/// <code>
/// anchor = view position + centre          (world axes; the view's rotation is never used)
/// d      = position - anchor
/// w      = (fract(d / size + 0.5) - 0.5) * size      per axis, in [-size/2, size/2)
/// out    = anchor + w
/// fade   = saturate(min over axes of (size/2 - |w|) / edge fade)     (1 when edge fade is 0)
/// </code>
/// Only the drawn position changes; the simulation never sees the wrap. Unconnected Position reads the particle.
/// </summary>
public static class RenderGraphCameraWrapLowering
{
    public const string Kind = "RenderCameraWrap";

    public static bool IsNode(GraphNodeKind kind) => kind.Value == Kind;

    /// <summary>Whether a renderer's Render Graph (or a group inside it) uses Camera Wrap.</summary>
    public static bool Contains(GraphSnapshot? graph) =>
        graph?.Nodes.Any(node => IsNode(node.Kind) || Contains(node.ChildGraph)) == true;

    /// <summary>The node's validated settings: size (every axis above 0), centre, edge fade (0 or more), metres.</summary>
    public static (double[] Size, double[] Center, double Fade) Settings(GraphNodeSnapshot node)
    {
        var size = CameraLoweringBuilder.Vector(node, "size", [20, 20, 20]);
        var center = CameraLoweringBuilder.Vector(node, "center", [0, 0, 0]);
        var fade = CameraLoweringBuilder.Number(node, "fade");
        if (size.Any(value => value <= 0))
            throw new InvalidDataException($"Camera Wrap '{node.Name}' needs a box size above 0 on every axis (metres).");
        if (fade < 0) throw new InvalidDataException($"Camera Wrap '{node.Name}' needs an edge fade of 0 or more (metres).");
        return (size, center, fade);
    }

    public static GraphSnapshot Lower(GraphSnapshot graph)
    {
        var lowered = graph.Nodes.Where(node => IsNode(node.Kind)).ToArray();
        if (lowered.Length == 0) return graph;
        var nodes = graph.Nodes.Where(node => !IsNode(node.Kind)).ToList();
        var edges = graph.Connections.ToList();
        foreach (var node in lowered)
        {
            var b = new CameraLoweringBuilder("Render.CameraWrap", node, nodes, edges);
            var incoming = edges.FirstOrDefault(edge => edge.TargetNodeId == node.Id && edge.TargetPortId == "position");
            var (size, center, fade) = Settings(node);
            var position = incoming is not null
                ? new Source(incoming.SourceNodeId, incoming.SourcePortId)
                : new Source(b.Node(RenderGraphSchema.ParticleKind, "particle"), "position");
            var view = b.Node(RenderGraphSchema.ViewKind, "view");
            var axes = b.Node("MatrixAxes", "viewAxes");
            b.Wire(new(view, "matrix"), axes, "matrix");
            var anchor = b.Op("AddVector3", "anchor", ("a", new Source(axes, "translation")), ("b", b.Vector3("center", center)));
            var sizeValue = b.Vector3("size", size);
            var scaled = b.Op("AddVector3", "shifted", ("a", b.Op("DivideVector3", "cells",
                    ("a", b.Op("SubtractVector3", "offset", ("a", position), ("b", anchor))), ("b", sizeValue))),
                ("b", b.Vector3("half", [0.5, 0.5, 0.5])));
            var lanes = b.Op("BreakVector3", "lanes", ("a", scaled));
            var fraction = b.Node("ComposeVector4", "fraction", ("a", "float", 0d));
            foreach (var lane in new[] { "x", "y", "z" })
                b.Wire(b.Op("Fraction", "fraction" + lane, ("a", lanes with { Port = lane })), fraction,
                    lane switch { "x" => "r", "y" => "g", _ => "b" });
            var fraction3 = b.Op("Vector4ToVector3", "fraction3",
                ("a", new Source(fraction, CameraLoweringBuilder.OutputPort("ComposeVector4"))));
            var centred = b.Op("SubtractVector3", "centred", ("a", fraction3), ("b", b.Vector3("halfAgain", [0.5, 0.5, 0.5])));
            var wrapped = b.Op("MultiplyVector3", "wrapped", ("a", centred), ("b", sizeValue));
            var output = b.Op("AddVector3", "position", ("a", anchor), ("b", wrapped));
            Source edge;
            if (fade <= 0) edge = b.Float("noFade", 1);
            else
            {
                var margin = b.Op("SubtractVector3", "margin", ("a", b.Vector3("halfSize", size.Select(value => value / 2).ToArray())),
                    ("b", b.Op("AbsVector3", "distance", ("a", wrapped))));
                var parts = b.Op("BreakVector3", "marginLanes", ("a", margin));
                var nearest = b.Op("Min", "nearest", ("a", b.Op("Min", "nearestXY", ("a", parts with { Port = "x" }),
                    ("b", parts with { Port = "y" }))), ("b", parts with { Port = "z" }));
                edge = b.Op("Saturate", "fade", ("a", b.Op("Divide", "fadeRatio", ("a", nearest), ("b", b.Float("fadeDistance", fade)))));
            }
            CameraLoweringBuilder.Redirect(node, new Dictionary<string, Source>(StringComparer.Ordinal)
                { ["position"] = output, ["fade"] = edge }, edges);
        }
        return graph with { Nodes = nodes.ToArray(), Connections = edges.ToArray() };
    }
}
