using System.Text.Json;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;

namespace LiberaFx.Services.Samples;

// New Render Graphs of samples, as plain nodes. They only build: an author's graph never comes here.
public static partial class ParticleSamples
{
    /// <summary>A sprite that lies along its velocity; with <paramref name="stretch"/>, Size × (1, 1 + Speed × stretch).</summary>
    internal static GraphSnapshot AlongVelocity(GraphNodeKind sprite, double? stretch = null)
    {
        var graph = RenderGraphSchema.CreateDefault(sprite);
        var output = graph.Nodes.Single(node => node.Kind.Value == RenderGraphSchema.OutputKind);
        var particle = graph.Nodes.Single(node => node.Kind.Value == RenderGraphSchema.ParticleKind);
        var nodes = new List<GraphNodeSnapshot> { particle, output };
        var edges = graph.Connections.Where(edge => edge.SourceNodeId == particle.Id && edge.TargetNodeId == output.Id && (stretch is null || edge.TargetPortId != "size")).ToList();
        GraphNodeSnapshot Add(string kind, double x, double y, params (string Id, object Value)[] values)
        {
            nodes.Add(RenderNode(output, kind, x, y, values));
            return nodes[^1];
        }
        void Wire(GraphNodeSnapshot source, string? port, GraphNodeSnapshot target, string pin) => edges.Add(new(source.Id, target.Id, pin, port));
        static string? Out(GraphNodeSnapshot node) => GraphNodeDefinition.Find(node.Kind)?.OutputPorts?.FirstOrDefault()?.Id;
        var facing = Add(RenderGraphOrientationLowering.FacingKind, -380, 0, ("mode", RenderGraphOrientationLowering.Velocity));
        var roll = Add(RenderGraphOrientationLowering.RollAxesKind, 0, 0);
        Wire(facing, "right", roll, "right");
        Wire(facing, "up", roll, "up");
        Wire(particle, "rotation", roll, "angle");
        Wire(roll, "right", output, "right");
        Wire(roll, "up", output, "up");
        if (stretch is { } perSpeed)
        {
            var speed = Add("LengthVector3", -380, 240);
            Wire(particle, "velocity", speed, "a");
            var longer = Add("Multiply", -180, 240, ("b", perSpeed));
            Wire(speed, Out(speed), longer, "a");
            var length = Add("Add", 0, 240, ("b", 1d));
            Wire(longer, Out(longer), length, "a");
            var scale = Add("ComposeVector4", 160, 240, ("r", 1d), ("b", 1d), ("a", 1d));
            Wire(length, Out(length), scale, "g");
            var scale2 = Add("Vector4ToVector2", 320, 240);
            Wire(scale, Out(scale), scale2, "a");
            var size = Add("MultiplyVector2", 480, 240);
            Wire(particle, "size", size, "a");
            Wire(scale2, Out(scale2), size, "b");
            Wire(size, Out(size), output, "size");
        }
        return graph with { Nodes = nodes.ToArray(), Connections = edges.ToArray() };
    }

    /// <summary>A ribbon's Render Graph with Ribbon Facing before its Normal.</summary>
    internal static GraphSnapshot WithRibbonFacing(GraphSnapshot graph, params (string Id, object Value)[] values)
    {
        var output = graph.Nodes.Single(node => node.Kind.Value == RenderGraphSchema.OutputKind);
        var facing = RenderNode(output, RenderGraphOrientationLowering.RibbonFacingKind, 0, 0, values);
        return graph with { Nodes = [.. graph.Nodes, facing], Connections = [.. graph.Connections, new(facing.Id, output.Id, "normal", "normal")] };
    }

    private static GraphNodeSnapshot RenderNode(GraphNodeSnapshot output, string kind, double x, double y, (string Id, object Value)[] values)
    {
        var definition = GraphNodeDefinition.Find(new GraphNodeKind(kind)) ?? GraphNodeDefinition.All.Single(item => item.Namespace == "LiberaFx" && item.TypeName == kind);
        return new(Guid.NewGuid(), definition.Kind, definition.Name, output.X - 320 + x, output.Y - 240 + y, definition.PortType, definition.PortCategory,
            Parameters: values.Length == 0 ? null : values.Select(item => new NodeParameterSnapshot(item.Id, definition.Parameters.Single(parameter => parameter.Id == item.Id).Type,
                JsonSerializer.SerializeToElement(item.Value))).ToArray());
    }
}
