namespace LiberaFx.Converter.Gpu;

/// <summary>
/// Scalability (#109, docs/design/scalability.md). The authoring op carries the five tier values (Low, Medium,
/// High, Ultra, Cinematic); the compiled snapshot replaces it with a read of the <c>qualityTier</c> uniform and a
/// chain of Selects, so the shared interpreter and the engines need no new opcode. Engines supply the live tier
/// every frame; a host that provides none reads as High, as the CPU Scalability node does.
/// </summary>
public static class GpuScalabilityLowering
{
    public const string TierUniform = "qualityTier";
    public const int TierCount = 5;
    /// <summary>The tier a host without quality information reads (High), as on the CPU.</summary>
    public const int DefaultTier = 2;
    public static IReadOnlyList<string> TierNames { get; } = ["Low", "Medium", "High", "Ultra", "Cinematic"];

    /// <summary>The value the lowered graph produces for a tier (0..4; anything else clamps).</summary>
    public static double Select(IReadOnlyList<double> values, double tier) =>
        values[tier < 0.5 ? 0 : tier < 1.5 ? 1 : tier < 2.5 ? 2 : tier < 3.5 ? 3 : 4];

    /// <summary>Lowers every Scalability node; GpuCompiler.Compile calls it after the goal ops.</summary>
    public static GpuProgram Lower(GpuProgram program)
    {
        if (!program.Kernels.Any(kernel => kernel.Nodes.Any(node => node.Op == GpuOp.Scalability))) return program;
        return program with { Kernels = program.Kernels.Select(LowerKernel).ToList() };
    }

    /// <summary>
    /// Lowers the Scalability nodes of one kernel. GPU Render Graphs (GpuRenderKernel.Compile) call it directly:
    /// their render kernel reads the same <c>qualityTier</c> uniform (render slot 22).
    /// </summary>
    public static KernelGraph LowerKernel(KernelGraph kernel)
    {
        if (!kernel.Nodes.Any(node => node.Op == GpuOp.Scalability)) return kernel;
        var used = kernel.Nodes.Select(node => node.Id).Concat(kernel.Writes.Select(write => write.Id))
            .ToHashSet(StringComparer.Ordinal);
        var next = 0;
        string Id()
        {
            string value;
            do value = $"__gpuScalability_{next++}";
            while (!used.Add(value));
            return value;
        }
        var nodes = kernel.Nodes.Where(node => node.Op != GpuOp.Scalability).ToList();
        // An authored Quality Tier read is shared, so the kernel reads the uniform once.
        var tier = nodes.FirstOrDefault(node => node.Op == GpuOp.ReadUniform && node.Uniform == TierUniform)?.Id;
        string Add(GpuNode node) { nodes.Add(node); return node.Id; }
        string Constant(double value, string? id = null) =>
            Add(new GpuNode { Id = id ?? Id(), Op = GpuOp.Constant, Type = GpuType.Float, Value = [value] });
        foreach (var scalability in kernel.Nodes.Where(node => node.Op == GpuOp.Scalability))
        {
            var values = scalability.Value;
            // The last generated node keeps the authored ID, so consumers, writes and diagnostics need no rewiring.
            if (values.All(value => value == values[0]))
            {
                Constant(values[0], scalability.Id);
                continue;
            }
            tier ??= Add(new GpuNode { Id = Id(), Op = GpuOp.ReadUniform, Type = GpuType.Float, Uniform = TierUniform });
            // select(tier < 0.5, Low, select(tier < 1.5, Medium, select(tier < 2.5, High, select(tier < 3.5, Ultra, Cinematic)))).
            var result = Constant(values[TierCount - 1]);
            for (var index = TierCount - 2; index >= 0; index--)
            {
                var below = Add(new GpuNode { Id = Id(), Op = GpuOp.LessThan, Type = GpuType.Bool, Inputs = [tier, Constant(index + 0.5)] });
                result = Add(new GpuNode
                {
                    Id = index == 0 ? scalability.Id : Id(), Op = GpuOp.Select, Type = GpuType.Float,
                    Inputs = [below, Constant(values[index]), result], SourceSpan = index == 0 ? scalability.SourceSpan : null
                });
            }
        }
        return kernel with { Nodes = nodes };
    }
}
