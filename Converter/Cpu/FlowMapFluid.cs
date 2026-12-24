using System.Text.Json;
using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Gpu;

namespace LiberaFx.Converter.Cpu;

/// <summary>
/// A Flow Map Field as a Field (#455, docs/design/fluid-fields.md). For the engines it is a Fluid 2D that stands still: its grid
/// is filled once from the texture, and everything that reads a fluid reads it too. <see cref="LocalFieldLowering"/> puts that
/// fluid in the place of the node, with the same id, and a matrix that lays it into the plane of the two axes.
/// </summary>
public static class FlowMapFluid
{
    /// <summary>The key of the texture in the fluid's asset paths.</summary>
    public const string Texture = "flowMap";
    public const int DefaultCells = 128;

    public static bool Is(GpuEditorState state) => state.Fluid2D is { Model: Fluid2DModel.FlowMap };

    internal static GraphSnapshot Lower(GraphSnapshot local)
    {
        var maps = local.Nodes.Where(node => FlowMapFieldSchema.Is(node.Kind)).ToArray();
        if (maps.Length == 0) return local;
        return local with
        {
            Nodes = [.. local.Nodes.Select(node => FlowMapFieldSchema.Is(node.Kind) ? Fluid(node) : node), .. maps.Select(Plane)],
            Connections = [.. local.Connections, .. maps.Select(node => new GraphConnectionSnapshot(PlaneId(node), node.Id, "drawMatrix", "value"))]
        };
    }

    /// <summary>A Flow Map that nobody reads has no tag: it is not made, and it needs no texture.</summary>
    internal static GraphSnapshot RemoveUnread(GraphSnapshot graph)
    {
        var unread = graph.Nodes.Where(node => GpuParticleEditorService.IsFluid(node.Kind) && GpuFieldReadback.Tags(node).Count == 0 &&
            Is(GpuParticleEditorService.ReadState(node))).ToArray();
        var gone = unread.SelectMany(node => new[] { node.Id, PlaneId(node) }).ToHashSet();
        var changed = gone.Count != 0;
        var nodes = graph.Nodes.Where(node => !gone.Contains(node.Id)).Select(node =>
        {
            if (node.ChildGraph is not { } child || node.Kind != GraphNodeKind.SpawnableGroup && node.Kind != GraphNodeKind.GraphGroup) return node;
            var rest = RemoveUnread(child);
            if (ReferenceEquals(rest, child)) return node;
            changed = true;
            return node with { ChildGraph = rest };
        }).ToArray();
        return !changed ? graph : graph with
        {
            Nodes = nodes,
            Connections = graph.Connections.Where(edge => !gone.Contains(edge.SourceNodeId) && !gone.Contains(edge.TargetNodeId)).ToArray()
        };
    }

    private static GraphNodeSnapshot Fluid(GraphNodeSnapshot node)
    {
        var map = FlowMapFieldSchema.Settings(node);
        var scale = FlowMapFieldSchema.Scale(node);
        return new GraphNodeSnapshot(node.Id, GpuParticleEditorService.FluidKind, node.Name, node.X, node.Y, node.PortType, node.PortCategory,
            Parameters: [new(GpuParticleEditorService.ParameterId, "gpuState", JsonSerializer.SerializeToElement(new GpuEditorState
            {
                Fluid2D = new Fluid2DSettings
                {
                    Model = Fluid2DModel.FlowMap, Width = (uint)map.Cells, Height = (uint)map.Cells,
                    DomainWidth = (float)map.Width, DomainHeight = (float)map.Height,
                    SourceDensity = 1, SourceVelocityX = (float)scale, SourceVelocityY = (float)scale, Buoyancy = 0
                },
                FluidAutomaticPlane = false,
                ResourceAssetPaths = { [Texture] = FlowMapFieldSchema.AssetPath(node) }
            }, GpuParticleEditorService.Json))]);
    }

    // The columns are the U axis, the V axis and the axis across them; the translation is the middle of the rectangle.
    private static GraphNodeSnapshot Plane(GraphNodeSnapshot node)
    {
        var map = FlowMapFieldSchema.Settings(node);
        var rows = new double[3][];
        for (var row = 0; row < 3; row++) rows[row] = [0, 0, 0, 0];
        var across = 3 - map.AxisU - map.AxisV;
        rows[map.AxisU][0] = rows[map.AxisV][1] = 1;
        rows[across][2] = (map.AxisV - map.AxisU + 3) % 3 == 1 ? 1 : -1;
        rows[map.AxisU][3] = map.CentreU;
        rows[map.AxisV][3] = map.CentreV;
        return new GraphNodeSnapshot(PlaneId(node), new("MatrixCompose"), node.Name, node.X, node.Y, "Matrix", node.PortCategory,
            Parameters: [.. rows.Select((row, index) => new NodeParameterSnapshot("row" + index, "vector4", JsonSerializer.SerializeToElement(row)))]);
    }

    private static Guid PlaneId(GraphNodeSnapshot node)
    {
        var bytes = node.Id.ToByteArray();
        bytes[0] ^= 0x5a;
        return new(bytes);
    }
}
