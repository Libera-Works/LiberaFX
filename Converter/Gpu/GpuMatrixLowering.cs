using LiberaFx.Converter.Ir;

namespace LiberaFx.Converter.Gpu;

/// <summary>
/// #182: Matrix values in GPU kernels. Designers wire Emitter Matrix, Emitter Delta Matrix and the Owner Discontinuity
/// Delta Matrix as one Matrix value into Decompose Transform, Transform Point and Transform Direction (and reroutes);
/// nobody handles matrix rows. Before packets every Matrix becomes its four Float4 rows (row-major, column vectors,
/// translation in w, as the CPU matrices):
/// <list type="bullet">
/// <item>a Matrix uniform reads its row uniforms (<see cref="ParticleAbi.MatrixRows"/>);</item>
/// <item>a Matrix constant (an unconnected Matrix input, identity by default) becomes four Float4 constants;</item>
/// <item>a Matrix reroute passes its source's rows on;</item>
/// <item>Decompose Transform keeps its id and reads the rows as its four inputs (packet opcode 66);</item>
/// <item>Transform Point / Direction become Dot(row, (v, 1 or 0)) per lane, composed into the Float3 under their id.</item>
/// </list>
/// No Matrix remains afterwards, so the packet format, the registers and the engines never see one.
/// </summary>
public static class GpuMatrixLowering
{
    /// <summary>
    /// After the handlers, which have taken the rows they need (<see cref="GpuKernelBuilder.MatrixRows"/>): no Matrix is left, and nothing
    /// else may read one.
    /// </summary>
    internal static GpuProgram RemoveMatrices(GpuProgram program) =>
        program.Kernels.Any(kernel => kernel.Nodes.Any(node => node.Type == GpuType.Matrix))
            ? program with { Kernels = program.Kernels.Select(RemoveMatrices).ToList() }
            : program;

    private static KernelGraph RemoveMatrices(KernelGraph kernel)
    {
        var matrices = kernel.Nodes.Where(node => node.Type == GpuType.Matrix).Select(node => node.Id).ToHashSet(StringComparer.Ordinal);
        if (matrices.Count == 0) return kernel;
        var nodes = kernel.Nodes.Where(node => node.Type != GpuType.Matrix).ToList();
        if (nodes.Any(node => node.Inputs.Any(matrices.Contains)))
            throw new GpuValidationException([new("MatrixInput", "A Matrix value is read by an operation that does not take one.", kernel.Id)]);
        // One whose rows are read has their instructions; any other one nobody reads. A reroute passed its source's rows on.
        foreach (var matrix in kernel.Nodes.Where(node => node.Type == GpuType.Matrix))
            if (matrix.Owner is { } owner) owner.Lowered ??= matrix.Op == GpuOp.Reroute ? IrNodeState.Place : IrNodeState.Unread;
        return kernel with { Nodes = nodes };
    }

    internal sealed class Handler : IGpuLoweringHandler
    {
        public void Lower(GpuKernelBuilder kernel, IReadOnlyList<GpuNode> nodes)
        {
            foreach (var node in nodes)
                if (node.Op != GpuOp.DecomposeTransform) Transform(kernel, node);
                // Decompose Transform stays an instruction; it reads the rows. With four inputs it has them already.
                else kernel.Add(node.Inputs.Count == 1 ? node with { Inputs = kernel.MatrixRows(node.Inputs[0]).ToList() } : node);
        }

        private static void Transform(GpuKernelBuilder kernel, GpuNode node)
        {
            string Add(GpuOp op, GpuType type, List<string> inputs, int? component = null, List<double>? value = null) => kernel.Add(new GpuNode
            {
                Id = kernel.Id(), Op = op, Type = type, Inputs = inputs, ComponentIndex = component, Value = value ?? [], SourceSpan = node.SourceSpan
            });
            var matrix = kernel.MatrixRows(node.Inputs[0]);
            var lanes = new List<string>();
            for (var lane = 0; lane < 3; lane++) lanes.Add(Add(GpuOp.Component, GpuType.Float, [node.Inputs[1]], lane));
            lanes.Add(Add(GpuOp.Constant, GpuType.Float, [], value: [node.Op == GpuOp.TransformPoint ? 1 : 0]));
            var homogeneous = Add(GpuOp.Compose, GpuType.Float4, lanes);
            var products = new List<string>();
            for (var row = 0; row < 3; row++) products.Add(Add(GpuOp.Dot, GpuType.Float, [matrix[row], homogeneous]));
            kernel.Add(new GpuNode { Id = node.Id, Op = GpuOp.Compose, Type = GpuType.Float3, Inputs = products, SourceSpan = node.SourceSpan });
        }
    }
}
