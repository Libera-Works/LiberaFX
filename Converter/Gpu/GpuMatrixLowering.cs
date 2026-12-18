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
    public static bool UsesMatrix(KernelGraph kernel) =>
        kernel.Nodes.Any(node => node.Type == GpuType.Matrix || node.Op is GpuOp.TransformPoint or GpuOp.TransformDirection ||
            node.Op == GpuOp.DecomposeTransform && node.Inputs.Count == 1);

    public static GpuProgram Lower(GpuProgram program)
    {
        if (!program.Kernels.Any(UsesMatrix)) return program;
        return program with { Kernels = program.Kernels.Select(LowerKernel).ToList() };
    }

    public static KernelGraph LowerKernel(KernelGraph kernel)
    {
        if (!UsesMatrix(kernel)) return kernel;
        kernel = GpuCompiler.MaterializeUnconnectedDefaults(kernel);
        var used = kernel.Nodes.Select(node => node.Id).Concat(kernel.Writes.Select(write => write.Id)).ToHashSet(StringComparer.Ordinal);
        var next = 0;
        string NewId()
        {
            string value;
            do value = $"__gpuMatrix_{next++}";
            while (!used.Add(value));
            return value;
        }
        var byId = kernel.Nodes.ToDictionary(node => node.Id, StringComparer.Ordinal);
        var nodes = new List<GpuNode>();
        var rows = new Dictionary<string, string[]>(StringComparer.Ordinal);
        string Add(GpuNode node)
        {
            nodes.Add(node);
            return node.Id;
        }
        string[] Rows(string id)
        {
            if (rows.TryGetValue(id, out var known)) return known;
            if (!byId.TryGetValue(id, out var node) || node.Type != GpuType.Matrix)
                throw new GpuValidationException([new("MatrixInput", "A Matrix input reads a value that is not a Matrix.", kernel.Id, id)]);
            string[] result = node.Op switch
            {
                GpuOp.ReadUniform when node.Uniform is { } uniform && ParticleAbi.MatrixRows.TryGetValue(uniform, out var names) =>
                    names.Select(name => Add(new GpuNode { Id = NewId(), Op = GpuOp.ReadUniform, Type = GpuType.Float4, Uniform = name,
                        SourceSpan = node.SourceSpan })).ToArray(),
                GpuOp.Constant when node.Value.Count == 16 => Enumerable.Range(0, 4).Select(row => Add(new GpuNode
                {
                    Id = NewId(), Op = GpuOp.Constant, Type = GpuType.Float4, Value = node.Value.Skip(row * 4).Take(4).ToList(),
                    SourceSpan = node.SourceSpan
                })).ToArray(),
                GpuOp.Reroute when node.Inputs.Count == 1 => Rows(node.Inputs[0]),
                _ => throw new GpuValidationException([new("MatrixInput",
                    "A GPU Matrix comes from an emitter matrix input, a reroute or an unconnected (identity) input.", kernel.Id, id)])
            };
            return rows[id] = result;
        }

        foreach (var node in kernel.Nodes)
        {
            if (node.Type == GpuType.Matrix) continue;
            switch (node.Op)
            {
                case GpuOp.DecomposeTransform when node.Inputs.Count == 1:
                    nodes.Add(node with { Inputs = Rows(node.Inputs[0]).ToList() });
                    break;
                case GpuOp.TransformPoint or GpuOp.TransformDirection:
                {
                    var matrix = Rows(node.Inputs[0]);
                    var vector = node.Inputs[1];
                    var lanes = Enumerable.Range(0, 3).Select(lane => Add(new GpuNode
                    {
                        Id = NewId(), Op = GpuOp.Component, Type = GpuType.Float, Inputs = [vector], ComponentIndex = lane,
                        SourceSpan = node.SourceSpan
                    })).ToList();
                    lanes.Add(Add(new GpuNode
                    {
                        Id = NewId(), Op = GpuOp.Constant, Type = GpuType.Float, Value = [node.Op == GpuOp.TransformPoint ? 1 : 0],
                        SourceSpan = node.SourceSpan
                    }));
                    var homogeneous = Add(new GpuNode { Id = NewId(), Op = GpuOp.Compose, Type = GpuType.Float4, Inputs = lanes, SourceSpan = node.SourceSpan });
                    var products = matrix.Take(3).Select(row => Add(new GpuNode
                    {
                        Id = NewId(), Op = GpuOp.Dot, Type = GpuType.Float, Inputs = [row, homogeneous], SourceSpan = node.SourceSpan
                    })).ToList();
                    nodes.Add(new GpuNode { Id = node.Id, Op = GpuOp.Compose, Type = GpuType.Float3, Inputs = products, SourceSpan = node.SourceSpan });
                    break;
                }
                default:
                    nodes.Add(node);
                    break;
            }
        }
        // Nodes are SSA by id; the order of the list does not matter to the compiler (it sorts topologically).
        var lowered = kernel with { Nodes = nodes };
        if (nodes.Any(node => node.Inputs.Any(input => byId.TryGetValue(input, out var source) && source.Type == GpuType.Matrix)))
            throw new GpuValidationException([new("MatrixInput", "A Matrix value is read by an operation that does not take one.", kernel.Id)]);
        return lowered;
    }
}
