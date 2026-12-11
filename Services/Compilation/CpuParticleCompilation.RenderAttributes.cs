using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using LiberaFx.Models.Graph;

namespace LiberaFx.Services.Compilation;

// Rotation and Orientation (#127, docs/design/camera-views.md "Facing and orientation"). Rotation (Float, the roll in
// radians) and Orientation (FloatX4, a quaternion x, y, z, w) are particle attributes that take storage only when a
// stage reads or writes them: custom channels placed after the Particle Goal channels and before the Constraint
// Solver's, exactly like the goals. The package names the channels per system so Render Graphs can read them
// (RenderParticle rotation / orientation); a new particle's Orientation is the identity (the runtime sets w = 1).
public static partial class CpuParticleCompilation
{
    internal const int RenderRotation = 0, RenderOrientation = 1;
    private static readonly string[] RenderAttributePorts = ["rotation", "orientation"];
    private static readonly int[] RenderAttributeWidths = [1, 4];
    // Compile-time placeholders (no node definition); AssignRenderAttributeSlots replaces them before the VM compiles.
    internal const string RenderAttributeReadKind = "CpuParticleRenderAttributeRead";
    internal const string RenderAttributeWriteKind = "CpuParticleRenderAttributeWrite";
    /// <summary>The package value of an unused render attribute channel.</summary>
    internal const uint NoRenderChannel = uint.MaxValue;

    internal static int RenderAttributeIndex(string? port) => port is null ? -1 : Array.IndexOf(RenderAttributePorts, port);

    private static Guid RenderAttributeId(Guid node, string role) =>
        new(SHA256.HashData(Encoding.UTF8.GetBytes($"LiberaFx.Cpu.RenderAttribute.v1:{node:D}:{role}")).AsSpan(0, 16), true);

    internal static GraphNodeSnapshot RenderAttributePlaceholder(bool write, Guid id, GraphNodeSnapshot near, int attribute) =>
        new(id, new GraphNodeKind(write ? RenderAttributeWriteKind : RenderAttributeReadKind),
            write ? "Render attribute write" : "Render attribute read", near.X, near.Y,
            write ? "Signal" : attribute == RenderRotation ? "Float" : "FloatX4",
            write ? GraphPortCategory.Signal : GraphPortCategory.Parameter,
            Parameters: [new NodeParameterSnapshot("attribute", "int", JsonSerializer.SerializeToElement(attribute))]);

    private static bool IsRenderAttributePlaceholder(GraphNodeSnapshot node) =>
        node.Kind.Value is RenderAttributeReadKind or RenderAttributeWriteKind;

    private static int RenderAttributeOf(GraphNodeSnapshot node) =>
        node.Parameters!.Single(parameter => parameter.Id == "attribute").Value.GetInt32();

    /// <summary>
    /// Places the render attributes both stages use after <paramref name="customCount"/> (Rotation 1, Orientation 4
    /// channels, in that order, only those used), expands the placeholders into custom reads and writes and returns
    /// each attribute's first channel (<see cref="NoRenderChannel"/> when unused).
    /// </summary>
    private static GraphSnapshot[] AssignRenderAttributeSlots(GraphSnapshot[] stages, ref int customCount, out uint[] channels)
    {
        channels = [NoRenderChannel, NoRenderChannel];
        var used = stages.SelectMany(stage => stage.Nodes).Where(IsRenderAttributePlaceholder).Select(RenderAttributeOf).ToHashSet();
        if (used.Count == 0) return stages;
        var slots = new int[RenderAttributePorts.Length];
        for (var attribute = 0; attribute < RenderAttributePorts.Length; attribute++)
        {
            if (!used.Contains(attribute)) continue;
            slots[attribute] = customCount;
            channels[attribute] = (uint)customCount;
            customCount += RenderAttributeWidths[attribute];
        }
        return stages.Select(stage => ExpandRenderAttributes(stage, slots)).ToArray();
    }

    private static GraphSnapshot ExpandRenderAttributes(GraphSnapshot graph, int[] slots)
    {
        var placeholders = graph.Nodes.Where(IsRenderAttributePlaceholder).ToArray();
        if (placeholders.Length == 0) return graph;
        var nodes = graph.Nodes.Where(node => !IsRenderAttributePlaceholder(node)).ToList();
        var edges = graph.Connections.ToList();
        foreach (var placeholder in placeholders)
        {
            var attribute = RenderAttributeOf(placeholder);
            var width = RenderAttributeWidths[attribute];
            Guid Node(string kind, string role, params (string Id, string Type, object Value)[] parameters)
            {
                var definition = GraphNodeDefinition.Find(new GraphNodeKind(kind))
                    ?? throw new InvalidOperationException($"Missing node definition {kind}.");
                var id = RenderAttributeId(placeholder.Id, role);
                nodes.Add(new GraphNodeSnapshot(id, definition.Kind, definition.Name, placeholder.X, placeholder.Y,
                    definition.PortType, definition.PortCategory,
                    Parameters: parameters.Length == 0 ? null : parameters.Select(parameter =>
                        new NodeParameterSnapshot(parameter.Id, parameter.Type, JsonSerializer.SerializeToElement(parameter.Value))).ToArray()));
                return id;
            }
            string? OutputPort(string kind) => GraphNodeDefinition.Find(new GraphNodeKind(kind))?.OutputPorts?.FirstOrDefault()?.Id;
            if (placeholder.Kind.Value == RenderAttributeReadKind)
            {
                Guid result;
                string? port;
                if (width == 1)
                {
                    result = Node("CpuParticleCustomRead", "read0", ("slot", "int", slots[attribute]));
                    port = OutputPort("CpuParticleCustomRead");
                }
                else
                {
                    result = Node("ComposeVector4", "compose");
                    for (var lane = 0; lane < width; lane++)
                    {
                        var read = Node("CpuParticleCustomRead", "read" + lane, ("slot", "int", slots[attribute] + lane));
                        edges.Add(new(read, result, "rgba"[lane].ToString(), OutputPort("CpuParticleCustomRead")));
                    }
                    port = OutputPort("ComposeVector4");
                }
                for (var index = 0; index < edges.Count; index++)
                    if (edges[index].SourceNodeId == placeholder.Id)
                        edges[index] = edges[index] with { SourceNodeId = result, SourcePortId = port };
                continue;
            }
            var valueEdge = edges.Single(edge => edge.TargetNodeId == placeholder.Id && edge.TargetPortId == "value");
            edges.Remove(valueEdge);
            var writes = new Guid[width];
            Guid? split = width == 1 ? null : Node("BreakVector4", "split");
            if (split is { } splitId) edges.Add(valueEdge with { TargetNodeId = splitId, TargetPortId = "a" });
            for (var lane = 0; lane < width; lane++)
            {
                writes[lane] = Node("CpuParticleCustomWrite", "write" + lane, ("slot", "int", slots[attribute] + lane));
                edges.Add(split is { } source
                    ? new GraphConnectionSnapshot(source, writes[lane], "value", "xyzw"[lane].ToString())
                    : valueEdge with { TargetNodeId = writes[lane], TargetPortId = "value" });
                if (lane > 0) edges.Add(new(writes[lane - 1], writes[lane], "signal", "then"));
            }
            for (var index = 0; index < edges.Count; index++)
            {
                var edge = edges[index];
                if (edge.TargetNodeId == placeholder.Id && edge.TargetPortId == "signal")
                    edges[index] = edge with { TargetNodeId = writes[0] };
                else if (edge.SourceNodeId == placeholder.Id && edge.SourcePortId == "then")
                    edges[index] = edge with { SourceNodeId = writes[^1] };
            }
        }
        return graph with { Nodes = nodes.ToArray(), Connections = edges.ToArray() };
    }
}
