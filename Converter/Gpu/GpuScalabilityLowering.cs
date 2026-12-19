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
    internal const string StageMessage = "Scalability and Quality Tier are read in Spawn and Update kernels, not in render kernels.";
    /// <summary>The tier a host without quality information reads (High), as on the CPU.</summary>
    public const int DefaultTier = 2;
    public static IReadOnlyList<string> TierNames { get; } = ["Low", "Medium", "High", "Ultra", "Cinematic"];

    /// <summary>The value the lowered graph produces for a tier (0..4; anything else clamps).</summary>
    public static double Select(IReadOnlyList<double> values, double tier) =>
        values[tier < 0.5 ? 0 : tier < 1.5 ? 1 : tier < 2.5 ? 2 : tier < 3.5 ? 3 : 4];

    /// <summary>Lowers every Scalability node; GpuCompiler.Lower runs it last.</summary>
    public static GpuProgram Lower(GpuProgram program) => GpuLowering.Run(program, GpuOp.Scalability);

    /// <summary>
    /// Lowers the Scalability nodes of one kernel. GPU Render Graphs (GpuRenderKernel.Compile) call it directly:
    /// their render kernel reads the same <c>qualityTier</c> uniform (render slot 22). Most have no Scalability node (every sprite has a render kernel) and do not build the handlers.
    /// </summary>
    public static KernelGraph LowerKernel(KernelGraph kernel) =>
        kernel.Nodes.Any(node => node.Op == GpuOp.Scalability) ? GpuLowering.Run(kernel, GpuOp.Scalability) : kernel;

    internal sealed class Handler : IGpuLoweringHandler, IGpuOperatorChecks
    {
        public void Lower(GpuKernelBuilder kernel, IReadOnlyList<GpuNode> nodes)
        {
            // An authored Quality Tier read is shared, so the kernel reads the uniform once.
            var tier = kernel.FindUniform(TierUniform);
            foreach (var scalability in nodes)
            {
                var values = scalability.Value;
                if (values.All(value => value == values[0]))
                {
                    kernel.Constant(values[0], scalability.Id);
                    continue;
                }
                tier ??= kernel.Uniform(TierUniform, GpuType.Float);
                // select(tier < 0.5, Low, select(tier < 1.5, Medium, select(tier < 2.5, High, select(tier < 3.5, Ultra, Cinematic)))).
                var result = kernel.Constant(values[TierCount - 1]);
                for (var index = TierCount - 2; index >= 0; index--)
                {
                    // The generated ids count in this order: the comparison, its constant, the Select, the tier's value.
                    var belowId = kernel.Id();
                    var below = kernel.Add(GpuOp.LessThan, GpuType.Bool, [tier, kernel.Constant(index + 0.5)], belowId);
                    var id = index == 0 ? scalability.Id : kernel.Id();
                    result = kernel.Add(new GpuNode
                    {
                        Id = id, Op = GpuOp.Select, Type = GpuType.Float,
                        Inputs = [below, kernel.Constant(values[index]), result], SourceSpan = index == 0 ? scalability.SourceSpan : null
                    });
                }
            }
        }

        public GpuNodePayload Payload(GpuOp op) => new(Values: -1);

        public void Validate(GpuNode n, GpuNodeCheck check)
        {
            // #109: Low, Medium, High, Ultra, Cinematic; the result follows the live quality tier.
            if (n.Value.Count != TierCount || n.Value.Any(v => !double.IsFinite(v) || Math.Abs(v) > float.MaxValue))
                check.Error(n, "ScalabilityValues", "Scalability needs five finite values (Low, Medium, High, Ultra, Cinematic).", "value");
            if (check.Stage == KernelStage.Render)
                check.Error(n, "ScalabilityStage", StageMessage);
        }
    }
}
