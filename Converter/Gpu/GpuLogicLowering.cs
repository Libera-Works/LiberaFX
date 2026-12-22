namespace LiberaFx.Converter.Gpu;

/// <summary>
/// #359 And, Or, Xor and Not of a kernel (docs/design/value-logic.md) become Selects over Bool, so the interpreters and
/// the engines need no new instruction: And = select(a, b, false), Or = select(a, true, b), Not = select(a, false, true),
/// Xor = select(a, not b, b). The CPU nodes of the same names compute with 0 and 1 (Converter/Cpu/ValueLogicLowering.cs);
/// a test compares all combinations.
/// </summary>
internal sealed class GpuLogicLowering : IGpuLoweringHandler
{
    public void Lower(GpuKernelBuilder kernel, IReadOnlyList<GpuNode> nodes)
    {
        string? yes = null, no = null;
        string True() => yes ??= kernel.Constant(GpuType.Bool, 1);
        string False() => no ??= kernel.Constant(GpuType.Bool, 0);
        foreach (var node in nodes)
        {
            string Select(string condition, string whenTrue, string whenFalse, bool last) => kernel.Add(new GpuNode
            {
                Id = last ? node.Id : kernel.Id(), Op = GpuOp.Select, Type = GpuType.Bool,
                Inputs = [condition, whenTrue, whenFalse], SourceSpan = last ? node.SourceSpan : null
            });
            var left = node.Inputs[0];
            if (node.Op == GpuOp.Not) Select(left, False(), True(), true);
            for (var index = 1; index < node.Inputs.Count; index++)
            {
                var right = node.Inputs[index];
                var last = index == node.Inputs.Count - 1;
                left = node.Op switch
                {
                    GpuOp.And => Select(left, right, False(), last),
                    GpuOp.Or => Select(left, True(), right, last),
                    _ => Select(left, Select(right, False(), True(), false), right, last)
                };
            }
        }
    }
}
