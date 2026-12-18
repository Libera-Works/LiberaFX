using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Gpu;
using Source = LiberaFx.Converter.Cpu.CameraLoweringBuilder.Source;

namespace LiberaFx.Converter.Cpu;

/// <summary>
/// Owner Discontinuity on GPU particles (#128, docs/design/camera-views.md "Owner discontinuity"). A GPU Particle has
/// five discontinuity inputs (Happened, Kind, Distance, Offset, Delta Matrix); its Spawn / Update programs read them
/// as the uniforms <c>discontinuity</c>, <c>discontinuityKind</c>, <c>discontinuityDistance</c>,
/// <c>discontinuityOffset</c> and <c>discontinuityDeltaRow0..3</c>. They travel like the Emitter Matrix: Effect Graph
/// values the engine reads every frame (render configuration <c>gpuDiscontinuity</c>) and uploads to the GPU
/// Particle's FieldMappings buffer at rows 16-21, after the 4 x 4 texture-slot rows (row 0 = Happened, Kind, Distance, 0; row 1 = Offset, 0; rows 2-5 = Delta rows).
/// <para>
/// <see cref="WirePorts"/> (before compilation): when the program reads any of them, an unconnected input takes the
/// effect's Owner Discontinuity output of the same name, so the default needs no wiring; a connected input wins (a
/// gated jump, another delta). <see cref="ComposeRows"/> (after Matrix lowering) packs the inputs into the six Float4
/// rows the engines read.
/// </para>
/// </summary>
public static class GpuDiscontinuityLowering
{
    public const string HappenedPort = "discontinuityHappened", KindPort = "discontinuityKind",
        DistancePort = "discontinuityDistance", OffsetPort = "discontinuityOffset", DeltaPort = "discontinuityDelta";
    /// <summary>The hidden ports of the composed rows (row 0, row 1); Matrix lowering makes discontinuityDeltaRow0..3.</summary>
    public const string Row0Port = "discontinuityRow0", Row1Port = "discontinuityRow1";
    public const int RowCount = 6;

    private static readonly (string Port, string Output)[] Inputs =
        [(HappenedPort, "active"), (KindPort, "kind"), (DistancePort, "distance"), (OffsetPort, "offset"), (DeltaPort, "delta")];

    public static bool IsPort(string? port) => port is HappenedPort or KindPort or DistancePort or OffsetPort or DeltaPort;

    /// <summary>True when the GPU Particle's Spawn or Update reads a discontinuity uniform.</summary>
    public static bool Reads(GraphNodeSnapshot node)
    {
        if (node.Kind != GpuParticleEditorService.Kind) return false;
        var state = GpuParticleEditorService.ReadState(node);
        return !state.IsFluid && state.Program.Kernels.Any(kernel => kernel.Stage != KernelStage.Render &&
            kernel.Nodes.Any(item => item.Op == GpuOp.ReadUniform && ParticleAbi.IsDiscontinuityUniform(item.Uniform)));
    }

    /// <summary>#290: true when the GPU Particle's Spawn or Update reads the effect's Finish State.</summary>
    public static bool ReadsFinishState(GraphNodeSnapshot node)
    {
        if (node.Kind != GpuParticleEditorService.Kind) return false;
        var state = GpuParticleEditorService.ReadState(node);
        return !state.IsFluid && state.Program.Kernels.Any(kernel => kernel.Stage != KernelStage.Render &&
            kernel.Nodes.Any(item => item.Op == GpuOp.ReadUniform && GpuFinishUniforms.Is(item.Uniform)));
    }

    /// <summary>
    /// Unconnected discontinuity inputs of GPU Particles that read them take the effect's Owner Discontinuity (one
    /// added per GPU Particle, lowered right after this by <see cref="OwnerDiscontinuityLowering"/>).
    /// </summary>
    public static GraphSnapshot WirePorts(GraphSnapshot graph)
    {
        var readers = graph.Nodes.Where(Reads).ToArray();
        if (readers.Length == 0) return graph;
        var nodes = graph.Nodes.ToList();
        var edges = graph.Connections.ToList();
        foreach (var gpu in readers)
        {
            var b = new CameraLoweringBuilder("GpuDiscontinuity", gpu, nodes, edges);
            foreach (var (port, output) in Inputs)
            {
                if (edges.Any(edge => edge.TargetNodeId == gpu.Id && edge.TargetPortId == port)) continue;
                var source = b.Named(OwnerDiscontinuityLowering.Kind, "source", $"{gpu.Name}: Owner Discontinuity");
                edges.Add(new(source, gpu.Id, port, output));
            }
        }
        return graph with { Nodes = nodes.ToArray(), Connections = edges.ToArray() };
    }

    /// <summary>
    /// After Matrix lowering: Happened, Kind and Distance become row 0 (w = 0) and Offset row 1 (w = 0), each a FloatX4
    /// value the engine reads, like the Emitter Matrix rows. A GPU Particle with an unwired input gets zeros there.
    /// #290: a program that reads the Finish State gets its progress in row 0's w and, in row 1's w, its time + 1 while
    /// finishing, else 0 (GpuFinishUniforms).
    /// </summary>
    public static GraphSnapshot ComposeRows(GraphSnapshot graph)
    {
        var nodes = graph.Nodes.Select(node => node.ChildGraph is { } child && !GpuParticleEditorService.IsGpu(node.Kind)
            ? node with { ChildGraph = ComposeRows(child) } : node).ToList();
        var gpus = nodes.Where(node => node.Kind == GpuParticleEditorService.Kind &&
            (graph.Connections.Any(edge => edge.TargetNodeId == node.Id && IsPort(edge.TargetPortId)) || ReadsFinishState(node))).ToArray();
        if (gpus.Length == 0) return nodes.SequenceEqual(graph.Nodes) ? graph : graph with { Nodes = nodes.ToArray() };
        var edges = graph.Connections.ToList();
        foreach (var gpu in gpus)
        {
            var b = new CameraLoweringBuilder("GpuDiscontinuityRows", gpu, nodes, edges);
            Source? Take(string port)
            {
                var edge = edges.SingleOrDefault(item => item.TargetNodeId == gpu.Id && item.TargetPortId == port);
                if (edge is null) return null;
                edges.Remove(edge);
                return new(edge.SourceNodeId, edge.SourcePortId);
            }
            // Unwired lanes keep the Compose parameters (0).
            var compose = b.Node("ComposeVector4", "row0", ("r", "float", 0d), ("g", "float", 0d), ("b", "float", 0d), ("a", "float", 0d));
            foreach (var (port, lane) in new[] { (HappenedPort, "r"), (KindPort, "g"), (DistancePort, "b") })
                if (Take(port) is { } source) b.Wire(source, compose, lane);
            var finish = ReadsFinishState(gpu);
            if (finish) b.Wire(new(b.Node("FinishStateProgress", "finishProgress"), "value"), compose, "a");
            var row0 = b.Named("FloatX4", "row0Value", $"{gpu.Name}: discontinuity row 0", ("value", "vector4", new double[4]));
            b.Wire(new(compose, CameraLoweringBuilder.OutputPort("ComposeVector4")), row0, null);
            edges.Add(new(row0, gpu.Id, Row0Port));
            var row1 = b.Named("FloatX4", "row1Value", $"{gpu.Name}: discontinuity row 1", ("value", "vector4", new double[4]));
            var offsetEdge = Take(OffsetPort);
            if (finish)
            {
                var time = b.Op("Add", "finishTime", ("a", new Source(b.Node("FinishStateTime", "finishTimeSince"), "value")),
                    ("b", new Source(b.Node("FinishStateActive", "finishing"), "value")));
                var packed = b.Node("ComposeVector4", "offsetAndFinish", ("r", "float", 0d), ("g", "float", 0d), ("b", "float", 0d), ("a", "float", 0d));
                b.Wire(time, packed, "a");
                if (offsetEdge is { } wired)
                {
                    var lanes = b.Node("BreakVector3", "offsetLanes");
                    b.Wire(wired, lanes, "a");
                    foreach (var (from, to) in new[] { ("x", "r"), ("y", "g"), ("z", "b") }) b.Wire(new(lanes, from), packed, to);
                }
                b.Wire(new(packed, CameraLoweringBuilder.OutputPort("ComposeVector4")), row1, null);
            }
            else if (offsetEdge is { } offsetSource)
            {
                var offset = b.Node("Vector3ToVector4", "offset", ("fill", "float", 0d));
                b.Wire(offsetSource, offset, "a");
                b.Wire(new(offset, CameraLoweringBuilder.OutputPort("Vector3ToVector4")), row1, null);
            }
            edges.Add(new(row1, gpu.Id, Row1Port));
            // An unwired Delta Matrix is the identity.
            if (!edges.Any(edge => edge.TargetNodeId == gpu.Id && edge.TargetPortId == "discontinuityDeltaRow0"))
                for (var row = 0; row < 4; row++)
                {
                    var identity = new double[4];
                    identity[row] = 1;
                    edges.Add(new(b.Named("FloatX4", "delta" + row, $"{gpu.Name}: discontinuity delta row {row}",
                        ("value", "vector4", identity)), gpu.Id, "discontinuityDeltaRow" + row));
                }
        }
        return graph with { Nodes = nodes.ToArray(), Connections = edges.ToArray() };
    }
}
