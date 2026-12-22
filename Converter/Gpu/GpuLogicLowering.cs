namespace LiberaFx.Converter.Gpu;

/// <summary>
/// #359 And, Or, Xor and Not of a kernel (docs/design/value-logic.md) become Selects over Bool, so the interpreters and
/// the engines need no new instruction: And = select(a, b, false), Or = select(a, true, b), Not = select(a, false, true),
/// Xor = select(a, not b, b). The CPU nodes of the same names compute with 0 and 1 (Converter/Cpu/ValueLogicLowering.cs);
/// a test compares all combinations. Choose, the node Select, becomes one Select per input after the first, as the CPU node
/// does (SelectLowering.cs).
/// </summary>
internal sealed class GpuLogicLowering : IGpuLoweringHandler, IGpuOperatorChecks
{
    public GpuNodePayload Payload(GpuOp op) => new(Component: op == GpuOp.Choose);

    public void Validate(GpuNode node, GpuNodeCheck check)
    {
        if (node.Op == GpuOp.Choose && node.ComponentIndex is not (null or 0 or 1))
            check.Error(node, "ChooseRange", "Select stops at the end (0) or wraps around (1).");
    }

    private static void Choose(GpuKernelBuilder kernel, GpuNode node, bool byBool)
    {
        string Select(string condition, string whenTrue, string whenFalse, bool last) => kernel.Add(new GpuNode
        {
            Id = last ? node.Id : kernel.Id(), Op = GpuOp.Select, Type = node.Type,
            Inputs = [condition, whenTrue, whenFalse], SourceSpan = last ? node.SourceSpan : null
        });
        var index = node.Inputs[0];
        if (byBool)
        {
            Select(index, node.Inputs[2], node.Inputs[1], true);
            return;
        }
        if (node.ComponentIndex == 1)
        {
            var count = kernel.Constant(node.Inputs.Count - 1);
            var turns = kernel.Float(GpuOp.Floor, kernel.Float(GpuOp.Div, index, count));
            index = kernel.Float(GpuOp.Sub, index, kernel.Float(GpuOp.Mul, turns, count));
        }
        var value = node.Inputs[1];
        for (var input = 2; input < node.Inputs.Count; input++)
            value = Select(kernel.Less(index, kernel.Constant(input - 1)), value, node.Inputs[input], input == node.Inputs.Count - 1);
    }

    public void Lower(GpuKernelBuilder kernel, IReadOnlyList<GpuNode> nodes)
    {
        string? yes = null, no = null;
        string True() => yes ??= kernel.Constant(GpuType.Bool, 1);
        string False() => no ??= kernel.Constant(GpuType.Bool, 0);
        foreach (var node in nodes)
        {
            if (node.Op == GpuOp.Choose)
            {
                Choose(kernel, node, kernel.Type(node.Inputs[0]) == GpuType.Bool);
                continue;
            }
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
